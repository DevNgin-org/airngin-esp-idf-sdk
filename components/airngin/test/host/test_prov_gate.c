/* Compiles the REAL airngin_mqtt.c against host stubs of FreeRTOS queue / ESP-MQTT and drives
 * its event callback: queue overflow accounting, fragmentation, stop/destroy idempotence. */
#include "airngin_transport.h"
#include "airngin_protocol.h"
#include "airngin_internal.h"
#include "airngin_clock.h"
#include "airngin_prov_fsm.h"
#include "airngin_prov_mqtt_gate.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "mqtt_client.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* PEM symbols the component normally gets from EMBED_TXTFILES (literal symbol names). */
__asm__(".data\n.globl _binary_airngin_root_ca_pem_start\n_binary_airngin_root_ca_pem_start:\n.asciz \"PEM\"\n"
        ".globl _binary_airngin_root_ca_pem_end\n_binary_airngin_root_ca_pem_end:\n.byte 0\n");

unsigned host_warn_count;
static int64_t now_us = 1000000;
int64_t esp_timer_get_time(void) { return now_us; }

/* --- bounded copy queue; live allocation counter proves no leak ---------- */
struct HostQueue { unsigned depth, size, head, count; unsigned char *buf; };
static int live_queues, live_clients;
QueueHandle_t xQueueCreate(unsigned d, unsigned s) { struct HostQueue *q = calloc(1, sizeof(*q)); q->depth = d; q->size = s; q->buf = malloc((size_t)d * s); live_queues++; return q; }
BaseType_t xQueueSend(QueueHandle_t q, const void *it, unsigned t) { (void)t; if (q->count == q->depth) return pdFAIL; memcpy(q->buf + ((q->head + q->count) % q->depth) * q->size, it, q->size); q->count++; return pdPASS; }
BaseType_t xQueueReceive(QueueHandle_t q, void *it, unsigned t) { (void)t; if (!q->count) return pdFALSE; memcpy(it, q->buf + q->head * q->size, q->size); q->head = (q->head + 1) % q->depth; q->count--; return pdTRUE; }
BaseType_t xQueueReset(QueueHandle_t q) { q->head = q->count = 0; return pdPASS; }
void vQueueDelete(QueueHandle_t q) { free(q->buf); free(q); live_queues--; }

/* --- scriptable MQTT client ---------------------------------------------- */
struct esp_mqtt_client { host_mqtt_handler_t handler; };
static esp_err_t stop_result = ESP_OK, start_result = ESP_OK;
static int publish_result = 1, publishes, stop_calls, destroy_calls;
static char last_pub[700];
esp_mqtt_client_handle_t esp_mqtt_client_init(const esp_mqtt_client_config_t *c) { (void)c; live_clients++; return calloc(1, sizeof(struct esp_mqtt_client)); }
esp_err_t esp_mqtt_client_register_event(esp_mqtt_client_handle_t c, int id, host_mqtt_handler_t h, void *a) { (void)id; (void)a; c->handler = h; return ESP_OK; }
static int client_start_calls;
esp_err_t esp_mqtt_client_start(esp_mqtt_client_handle_t c) { (void)c; client_start_calls++; return start_result; }
esp_err_t esp_mqtt_client_stop(esp_mqtt_client_handle_t c) { (void)c; stop_calls++; return stop_result; }
esp_err_t esp_mqtt_client_destroy(esp_mqtt_client_handle_t c) { destroy_calls++; free(c); live_clients--; return ESP_OK; }
int esp_mqtt_client_unsubscribe(esp_mqtt_client_handle_t c, const char *t) { (void)c; (void)t; return 9; }
bool airngin_internal_time_wanted(airngin_time_source_t *s) { if (s) *s = AIRNGIN_TIME_SOURCE_UTC; return false; }
void airngin_internal_time_store(const airngin_time_info_t *i) { (void)i; }
int esp_mqtt_client_subscribe(esp_mqtt_client_handle_t c, const char *t, int q) { (void)c; (void)t; (void)q; return 7; }
int esp_mqtt_client_publish(esp_mqtt_client_handle_t c, const char *t, const char *d, int l, int q, int r) { (void)c; (void)t; (void)q; (void)r; publishes++; snprintf(last_pub, sizeof(last_pub), "%.*s", l, d); return publish_result; }

/* --- collaborators --------------------------------------------------------- */
static int processed; static size_t reply_len;
const char *airngin_internal_serial(void) { return "VTRA0000000001"; }
static airngin_event_data_t evs[64]; static int nev;
void airngin_internal_emit(const airngin_event_data_t *e) { if (nev < 64) evs[nev++] = *e; }
void airngin_internal_emit_event(airngin_event_t e) { airngin_event_data_t d = { .type = e }; airngin_internal_emit(&d); }
esp_err_t airngin_protocol_build_report(const char *k, const char *v, char *o, size_t cap, size_t *l)
{ int n = snprintf(o, cap, "[%s=%s]", k, v); *l = (size_t)n; return ESP_OK; }
void vTaskDelay(unsigned t) { (void)t; }
/* count the outbound blocks mqtt.c allocates so leaks are detectable */
static int live_blocks;
static void *host_malloc(size_t n) { live_blocks++; return malloc(n); }
static void host_free(void *p) { if (p) { live_blocks--; free(p); } }
#define malloc(n) host_malloc(n)
#define free(p) host_free(p)
static bool host_trusted = true;
bool airngin_clock_trusted(void) { return host_trusted; }
esp_err_t airngin_protocol_process(const char *p, size_t n, char *r, size_t cap, size_t *rl)
{ (void)p; (void)n; (void)cap; processed++; if (reply_len) memset(r, 'r', reply_len); *rl = reply_len; return ESP_OK; }

#include "../../airngin_mqtt.c"


/* ===========================================================================================================
 * Managed-mode provisioning gate: MQTT must never start/reconnect while provisioning is active, requested,
 * opening, closing or while station mode is being restored. The model below executes the owner loop in the
 * SAME order as pv_task(): (snapshot `ip`) -> airngin_prov_step() -> apply request-clear ->
 * airngin_prov_transport_tick() [the shared helper pv_task calls]. `ip` is deliberately passed as the
 * top-of-iteration snapshot, which is stale in the iteration where the step stops the STA.
 * =========================================================================================================== */
#define SEC 1000000LL
static esp_mqtt_client_handle_t cli(void) { return mt_client; }
static void ev(int id, esp_mqtt_event_t *e) { e->event_id = id; cli()->handler(NULL, "mqtt", id, e); }

static airngin_prov_fsm_t fsm;
static bool panel_open, manual_request, expired, provisioned_bit, restart_pending, marking;
static bool resume_ok = true, cancel_request, has_profile = true, close_ok = true;
static int resume_calls, open_calls, close_calls;
static char order[32];

static esp_err_t f_stop(void *c) { (void)c; strcat(order, "S"); return airngin_transport_stop(); }
static esp_err_t f_open(void *c) { (void)c; strcat(order, "O"); open_calls++; panel_open = true; return ESP_OK; }
static esp_err_t f_close(void *c) { (void)c; close_calls++; if (!close_ok) return ESP_FAIL; panel_open = false; return ESP_OK; }
static esp_err_t f_resume(void *c, int64_t n) { (void)c; (void)n; resume_calls++; return resume_ok ? ESP_OK : ESP_FAIL; }
static void f_emit(void *c, airngin_event_t e, esp_err_t err) { (void)c; (void)e; (void)err; }
static const airngin_prov_ops_t OPS = { f_stop, f_open, f_close, f_resume, f_emit };

static void model_reset(void)
{
    memset(&fsm, 0, sizeof(fsm));
    panel_open = manual_request = expired = provisioned_bit = restart_pending = marking = false;
    cancel_request = false; has_profile = true; close_ok = true;
    resume_ok = true; resume_calls = open_calls = close_calls = 0; order[0] = 0;
}

/* one owner-loop iteration; `ip` is the snapshot taken at the TOP of the iteration */
static int iteration(int64_t now, bool ip)
{
    now_us = now;
    const airngin_prov_in_t in = {
        .now_us = now, .panel_open = panel_open, .session_expired = expired, .provisioned_bit = provisioned_bit,
        .restart_pending = restart_pending, .marking = marking, .recovery = false, .has_profile = has_profile,
        .manual_request = manual_request, .cancel_request = cancel_request, .session_claimed = provisioned_bit,
    };
    airngin_prov_out_t out;
    airngin_prov_step(&fsm, &in, &out, &OPS, NULL);
    if (out.clear_manual_request) manual_request = false;
    if (out.clear_cancel_request) cancel_request = false;
    return airngin_prov_transport_tick(&fsm, &in, panel_open, manual_request, ip, now);
}

static airngin_profile profile(void)
{
    airngin_profile p = {0};
    strcpy(p.projectCode, "proj"); strcpy(p.mqttBroker, "broker.example.com");
    strcpy(p.mqttUser, "u"); strcpy(p.mqttPass, "p"); strcpy(p.clientId, "c");
    return p;
}

/* fresh transport, MQTT started and READY under normal conditions (proves the baseline start works) */
static int64_t t;
static void bring_ready(void)
{
    (void)airngin_transport_destroy();
    model_reset(); host_trusted = true; client_start_calls = 0; stop_calls = 0;
    airngin_profile p = profile();
    assert(airngin_transport_init(&p) == ESP_OK);
    t = 1000 * SEC;
    iteration(t, true);
    assert(client_start_calls == 1 && mt_started);                        /* baseline: nothing gates a normal start */
    esp_mqtt_event_t e = {0}; ev(MQTT_EVENT_CONNECTED, &e); e.msg_id = 7; ev(MQTT_EVENT_SUBSCRIBED, &e);
    t += 100000; iteration(t, true);
    assert(airngin_transport_ready());
}

static void run_seconds(int seconds, bool ip)
{
    for (int i = 0; i < seconds; i++) { t += SEC; iteration(t, ip); }
}

int main(void)
{
    /* ---- 1. MQTT READY -> request provisioning: the exact race from the hardware log ------------------- */
    bring_ready();
    stop_calls = 0; int starts = client_start_calls;
    t += SEC; manual_request = true;
    iteration(t, true);                      /* STALE ip == true: the STA is stopped by this very iteration */
    assert(!strcmp(order, "SO") && stop_calls == 1);                      /* MQTT stopped BEFORE the panel opened */
    assert(panel_open && !mt_started && !airngin_transport_ready());
    assert(client_start_calls == starts);                                 /* <- the bug started MQTT right here */
    run_seconds(180, false);                                              /* STA gone, retry timer long due, clock trusted */
    run_seconds(30, true);
    assert(client_start_calls == starts && !mt_started);                  /* never while the panel is open */

    /* ---- 2. retry timer becomes due exactly while provisioning starts ----------------------------------- */
    bring_ready();
    esp_mqtt_event_t drop = {0}; ev(MQTT_EVENT_DISCONNECTED, &drop);      /* a failed session: normal back-off applies */
    t += SEC; iteration(t, true);
    assert(!mt_started);
    starts = client_start_calls;
    int64_t due = t + 5 * SEC;
    airngin_transport_hold_until(due);                                    /* the retry timer */
    run_seconds(4, true); assert(client_start_calls == starts);           /* not due yet */
    t = due - SEC; manual_request = true;                                 /* the request lands one second before it is due */
    fsm.manual_retry_at = due + 2 * SEC;                                  /* the owner defers the request across the due time */
    iteration(t, true);
    t = due; iteration(t, true);                                          /* due EXACTLY now, request still pending */
    assert(manual_request && !panel_open && client_start_calls == starts);/* requested => gated even before the panel opens */
    t = due + 3 * SEC; iteration(t, true);                                /* deferral over: panel opens in this iteration */
    assert(panel_open && client_start_calls == starts);
    run_seconds(120, true); assert(client_start_calls == starts);

    /* ---- 3. clock becomes trusted while provisioning is active -------------------------------------------- */
    bring_ready();
    host_trusted = false; starts = client_start_calls;
    t += SEC; manual_request = true; iteration(t, true);
    assert(panel_open);
    run_seconds(70, true);
    host_trusted = true;                                                  /* SNTP finishes while the AP is up */
    run_seconds(10, true); run_seconds(10, false);
    assert(client_start_calls == starts && !mt_started);

    /* ---- 4. network state changes while provisioning is active --------------------------------------------- */
    bring_ready();
    starts = client_start_calls;
    t += SEC; manual_request = true; iteration(t, true);
    for (int i = 0; i < 40; i++) { t += SEC; iteration(t, (i % 2) == 0); }   /* up/down/up/down ... */
    run_seconds(100, true);
    assert(client_start_calls == starts);

    int64_t got_ip;
    /* ---- 5. timeout -> STA restored: reconnect only through the normal managed recovery path --------------- */
    bring_ready();
    starts = client_start_calls;
    t += SEC; manual_request = true; iteration(t, true);
    assert(panel_open);
    run_seconds(60, false);
    resume_ok = false;                                                    /* station restore fails for a while */
    t += SEC; expired = true; iteration(t, false);                        /* panel closes, resume attempted and fails */
    assert(!panel_open && fsm.resume_pending && resume_calls >= 1);
    run_seconds(8, true);                                                 /* ip true + timer due + trusted: still gated */
    assert(client_start_calls == starts);
    resume_ok = true; expired = false;
    run_seconds(6, false);                                                /* resume succeeds (retry interval 5 s) */
    assert(!fsm.resume_pending);
    assert(client_start_calls == starts);                                 /* STA is up but has no IP yet */
    got_ip = t + SEC;                                             /* pv_task: GOT_IP after a loss => wifi_recovered() */
    t = got_ip; airngin_transport_wifi_recovered(t); iteration(t, true);
    starts = client_start_calls;
    for (int s = 1; s < 60; s++) { t = got_ip + s * SEC; iteration(t, true); }
    assert(client_start_calls == starts && !mt_started);                  /* the 60 s managed restoration delay is intact */
    t = got_ip + 60 * SEC; iteration(t, true);
    assert(client_start_calls == starts + 1 && mt_started);               /* ... and then MQTT resumes by itself */

    /* ---- 6. provisioning success -> restart: no reconnect before the restart ------------------------------- */
    bring_ready();
    starts = client_start_calls;
    t += SEC; manual_request = true; iteration(t, true);
    assert(panel_open);
    provisioned_bit = true; restart_pending = true;                       /* HTTP save done; 3 s grace running */
    for (int i = 0; i < 4; i++) { t += SEC; iteration(t, true); }
    panel_open = false;                                                   /* pv_close_panel() just before esp_restart() */
    for (int i = 0; i < 3; i++) { t += SEC; iteration(t, true); }
    assert(client_start_calls == starts && !mt_started);

    /* ---- 7. the gate is only a gate: it neither stops sessions nor changes any timer ----------------------- */
    bring_ready();
    airngin_transport_set_start_gate(true);
    t += SEC; iteration(t, true);                                         /* helper recomputes the gate (no provisioning) -> open */
    assert(mt_started && airngin_transport_ready());                      /* a running session was never touched */
    airngin_transport_set_start_gate(true);
    int64_t next_before = mt_next;
    (void)airngin_transport_tick(true, t + 500 * SEC);
    assert(mt_next == next_before);                                       /* a gated tick arms no back-off */

    /* ---- 8. manual CANCEL with a stored profile: close -> STA restore -> GOT_IP -> 60 s recovery -> MQTT ----- */
    bring_ready();
    starts = client_start_calls;
    t += SEC; manual_request = true; iteration(t, true);
    assert(panel_open);
    run_seconds(30, false);
    close_ok = false; cancel_request = true;                              /* the close fails for a moment: still gated */
    t += SEC; iteration(t, false);
    assert(panel_open && fsm.cancel_pending && !cancel_request);
    run_seconds(70, true); assert(client_start_calls == starts);          /* a pending cancel keeps MQTT gated, even with ip + due + trusted */
    close_ok = true; t += SEC; iteration(t, false);
    assert(!panel_open && !fsm.cancel_pending && resume_calls >= 1);       /* STA restore attempted as part of the close */
    run_seconds(6, false);
    assert(!fsm.resume_pending && client_start_calls == starts);
    got_ip = t + SEC; t = got_ip; airngin_transport_wifi_recovered(t); iteration(t, true);
    for (int s = 1; s < 60; s++) { t = got_ip + s * SEC; iteration(t, true); }
    assert(client_start_calls == starts && !mt_started);                  /* the normal 60 s managed restoration delay */
    t = got_ip + 60 * SEC; iteration(t, true);
    assert(client_start_calls == starts + 1 && mt_started);

    /* ---- 9. manual CANCEL without a stored profile: closed, idle, no auto reopen, no MQTT, request reopens -- */
    bring_ready();
    (void)airngin_transport_stop();
    has_profile = false; starts = client_start_calls;
    t += SEC; manual_request = true; iteration(t, false);
    assert(panel_open && !fsm.resume_after_panel);
    run_seconds(10, false);
    cancel_request = true; t += SEC; iteration(t, false);
    assert(!panel_open && !fsm.resume_pending && !fsm.cancel_pending);
    open_calls = 0; run_seconds(300, false);
    assert(!panel_open && open_calls == 0 && resume_calls == 0 && client_start_calls == starts);   /* idle, no reopen */
    manual_request = true; t += SEC; iteration(t, false);
    assert(panel_open && open_calls == 1);                                /* a new request reopens it */

    /* ---- 10. cancel racing success: committed profile -> cancel dropped, no rollback, MQTT stays gated ------- */
    bring_ready();
    starts = client_start_calls;
    t += SEC; manual_request = true; iteration(t, true);
    provisioned_bit = true; restart_pending = true; cancel_request = true;
    close_calls = 0; t += SEC; iteration(t, true);
    assert(close_calls == 0 && !cancel_request && !fsm.cancel_pending);
    run_seconds(10, true); assert(client_start_calls == starts);

    puts("provisioning MQTT-gate regression tests passed");
    return 0;
}
