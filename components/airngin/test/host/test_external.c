/*
 * EXTERNAL network mode, end to end on a host.
 *
 * One translation unit holds the REAL external runtime, MQTT transport and clock; airngin.c (lifecycle,
 * config, status, publish), airngin_runtime.c (dispatcher), airngin_cloud.c and the protocol are linked
 * real. Only the platform is faked: FreeRTOS, ESP-MQTT, time, and every network API that EXTERNAL mode
 * is forbidden to touch - each of those is a counter that must stay 0 (release-blocking).
 * The owner task body is driven by calling ex_step() directly.
 */
#include "airngin.h"
#include "airngin_internal.h"
#include "airngin_runtime_ops.h"
#include "airngin_database.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_netif_sntp.h"
#include "mqtt_client.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* PEM symbols normally produced by EMBED_TXTFILES */
__asm__(".data\n.globl _binary_airngin_root_ca_pem_start\n_binary_airngin_root_ca_pem_start:\n.asciz \"PEM\"\n"
        ".globl _binary_airngin_root_ca_pem_end\n_binary_airngin_root_ca_pem_end:\n.byte 0\n");

/* ---- APIs EXTERNAL mode must never call: counters --------------------------------------------- */
static struct {
    int esp_wifi_init, esp_wifi_start, esp_wifi_stop, esp_wifi_deinit;
    int create_default_wifi_sta, create_default_wifi_ap, destroy_default_wifi;
    int sntp_init, sntp_deinit, httpd_start, httpd_stop;
    int nvs_flash_init, esp_netif_init, event_loop_create_default;
} forbidden;
int esp_wifi_init(const void *c) { (void)c; forbidden.esp_wifi_init++; return 0; }
int esp_wifi_start(void) { forbidden.esp_wifi_start++; return 0; }
int esp_wifi_stop(void) { forbidden.esp_wifi_stop++; return 0; }
int esp_wifi_deinit(void) { forbidden.esp_wifi_deinit++; return 0; }
void *esp_netif_create_default_wifi_sta(void) { forbidden.create_default_wifi_sta++; return 0; }
void *esp_netif_create_default_wifi_ap(void) { forbidden.create_default_wifi_ap++; return 0; }
void esp_netif_destroy_default_wifi(void *n) { (void)n; forbidden.destroy_default_wifi++; }
esp_err_t esp_netif_sntp_init(const esp_sntp_config_t *c) { (void)c; forbidden.sntp_init++; return ESP_OK; }
void esp_netif_sntp_deinit(void) { forbidden.sntp_deinit++; }
int httpd_start(void *h, const void *c) { (void)h; (void)c; forbidden.httpd_start++; return 0; }
int httpd_stop(void *h) { (void)h; forbidden.httpd_stop++; return 0; }
int nvs_flash_init(void) { forbidden.nvs_flash_init++; return 0; }
int esp_netif_init(void) { forbidden.esp_netif_init++; return 0; }
int esp_event_loop_create_default(void) { forbidden.event_loop_create_default++; return 0; }

static int forbidden_total(void)
{
    const int *p = (const int *)&forbidden;
    int sum = 0;
    for (size_t i = 0; i < sizeof(forbidden) / sizeof(int); i++) sum += p[i];
    return sum;
}

/* ---- managed runtime stubs: EXTERNAL mode must never be routed here ------------------------------ */
static int managed_calls;
esp_err_t airngin_managed_start(void) { managed_calls++; return ESP_OK; }
void airngin_managed_release_owner(void) { managed_calls++; }
esp_err_t airngin_managed_stop(void) { managed_calls++; return ESP_OK; }
bool airngin_managed_in_owner_task(void) { return false; }   /* a pure query, not counted */
void airngin_managed_get_status(airngin_runtime_status_t *o) { memset(o, 0, sizeof(*o)); }
esp_err_t airngin_managed_publish(const char *k, size_t kl, const char *v, size_t vl) { (void)k; (void)kl; (void)v; (void)vl; managed_calls++; return ESP_OK; }
esp_err_t airngin_managed_request_provisioning(void) { managed_calls++; return ESP_OK; }
esp_err_t airngin_managed_cancel_provisioning(void) { managed_calls++; return ESP_OK; }
esp_err_t airngin_managed_notify(bool u, int c, const char *s, size_t n) { (void)u; (void)c; (void)s; (void)n; managed_calls++; return ESP_OK; }

/* ---- time ------------------------------------------------------------------------------------------- */
static int64_t now_us = 1000000;
static time_t host_epoch;
int64_t esp_timer_get_time(void) { return now_us; }
time_t host_time(time_t *t) { if (t) *t = host_epoch; return host_epoch; }
unsigned host_warn_count;

/* Cloud Database fake: captures the exact encoded authorization fields while exercising the real asynchronous core. */
static void (*db_pending_fn)(void *); static void *db_pending_arg;
static char db_last_body[512];
static esp_err_t db_submit(void (*fn)(void *), void *arg) { db_pending_fn = fn; db_pending_arg = arg; return ESP_OK; }
static esp_err_t db_perform(const airngin_db_http_request_t *request, uint32_t timeout_ms, size_t response_cap,
                            char **response, size_t *response_len, int *http_status)
{
    (void)timeout_ms; (void)response_cap;
    snprintf(db_last_body, sizeof(db_last_body), "%s", request->body ? request->body : request->query);
    static const char reply[] = "{\"isSuccess\":true,\"message\":\"Done\",\"data\":null}";
    *response = malloc(sizeof(reply)); memcpy(*response, reply, sizeof(reply));
    *response_len = sizeof(reply) - 1U; *http_status = 200;
    return ESP_OK;
}
static void db_cancel(void) {}
static const airngin_db_ops_t DB_OPS = { db_submit, db_perform, db_cancel };
const airngin_db_ops_t *airngin_database_platform_ops(void) { return &DB_OPS; }
static void run_db_worker(void) { void (*fn)(void *) = db_pending_fn; db_pending_fn = NULL; assert(fn); fn(db_pending_arg); }

/* ---- FreeRTOS fakes ------------------------------------------------------------------------------------ */
struct HostQueue { unsigned depth, size, head, count; unsigned char *buf; };
static int live_blocks, live_queues, live_clients;
QueueHandle_t xQueueCreate(unsigned d, unsigned s) { struct HostQueue *q = calloc(1, sizeof(*q)); q->depth = d; q->size = s; q->buf = malloc((size_t)d * s); live_queues++; return q; }
BaseType_t xQueueSend(QueueHandle_t q, const void *it, unsigned t) { (void)t; if (q->count == q->depth) return pdFAIL; memcpy(q->buf + ((q->head + q->count) % q->depth) * q->size, it, q->size); q->count++; return pdPASS; }
BaseType_t xQueueReceive(QueueHandle_t q, void *it, unsigned t) { (void)t; if (!q->count) return pdFALSE; memcpy(it, q->buf + q->head * q->size, q->size); q->head = (q->head + 1) % q->depth; q->count--; return pdTRUE; }
BaseType_t xQueueReset(QueueHandle_t q) { q->head = q->count = 0; return pdPASS; }
void vQueueDelete(QueueHandle_t q) { free(q->buf); free(q); live_queues--; }
void vTaskDelay(unsigned t) { (void)t; }

struct HostEventGroup { unsigned bits; };
static bool host_auto_park;                      /* the fake owner reaches its safe point when asked to stop */
static int live_groups, tasks_created, tasks_deleted;
static TaskHandle_t host_current_task;
static char fake_task_object;
EventGroupHandle_t xEventGroupCreate(void) { live_groups++; return calloc(1, sizeof(struct HostEventGroup)); }
void vEventGroupDelete(EventGroupHandle_t g) { free(g); live_groups--; }
EventBits_t xEventGroupSetBits(EventGroupHandle_t g, EventBits_t b) { g->bits |= b; if ((b & BIT0) && host_auto_park) g->bits |= BIT1; return g->bits; }
EventBits_t xEventGroupGetBits(EventGroupHandle_t g) { return g->bits; }
EventBits_t xEventGroupWaitBits(EventGroupHandle_t g, EventBits_t b, BaseType_t c, BaseType_t a, unsigned t) { (void)b; (void)c; (void)a; (void)t; return g->bits; }
BaseType_t xTaskCreate(TaskFunction_t fn, const char *n, uint32_t st, void *arg, unsigned pr, TaskHandle_t *out) { (void)fn; (void)n; (void)st; (void)arg; (void)pr; tasks_created++; *out = &fake_task_object; return pdPASS; }
void vTaskDelete(TaskHandle_t t) { (void)t; tasks_deleted++; }
void vTaskSuspend(TaskHandle_t t) { (void)t; }
TaskHandle_t xTaskGetCurrentTaskHandle(void) { return host_current_task; }

/* ---- ESP-MQTT fake ---------------------------------------------------------------------------------------- */
struct esp_mqtt_client { host_mqtt_handler_t handler; };
static int client_start_calls, client_stop_calls, publishes, client_inits;
static char last_pub[700], last_pub_topic[128], last_sub_topic[128];
static char cfg_host[128], cfg_user[32], cfg_pass[32], cfg_cid[64];   /* what the LAST client was created with */
esp_mqtt_client_handle_t esp_mqtt_client_init(const esp_mqtt_client_config_t *c)
{
    live_clients++; client_inits++;
    snprintf(cfg_host, sizeof(cfg_host), "%s", c->broker.address.hostname);
    snprintf(cfg_user, sizeof(cfg_user), "%s", c->credentials.username);
    snprintf(cfg_pass, sizeof(cfg_pass), "%s", c->credentials.authentication.password);
    snprintf(cfg_cid, sizeof(cfg_cid), "%s", c->credentials.client_id);
    return calloc(1, sizeof(struct esp_mqtt_client));
}
esp_err_t esp_mqtt_client_register_event(esp_mqtt_client_handle_t c, int id, host_mqtt_handler_t h, void *a) { (void)id; (void)a; c->handler = h; return ESP_OK; }
esp_err_t esp_mqtt_client_start(esp_mqtt_client_handle_t c) { (void)c; client_start_calls++; return ESP_OK; }
esp_err_t esp_mqtt_client_stop(esp_mqtt_client_handle_t c) { (void)c; client_stop_calls++; return ESP_OK; }
esp_err_t esp_mqtt_client_destroy(esp_mqtt_client_handle_t c) { free(c); live_clients--; return ESP_OK; }
int esp_mqtt_client_unsubscribe(esp_mqtt_client_handle_t c, const char *t) { (void)c; (void)t; return 9; }
int esp_mqtt_client_subscribe(esp_mqtt_client_handle_t c, const char *t, int q) { (void)c; (void)q; snprintf(last_sub_topic, sizeof(last_sub_topic), "%s", t); return 7; }
int esp_mqtt_client_publish(esp_mqtt_client_handle_t c, const char *t, const char *d, int l, int q, int r) { (void)c; (void)q; (void)r; publishes++; snprintf(last_pub_topic, sizeof(last_pub_topic), "%s", t); snprintf(last_pub, sizeof(last_pub), "%.*s", l, d); return 1; }

/* count the outbound heap blocks mqtt.c allocates */
static void *host_malloc(size_t n) { live_blocks++; return malloc(n); }
static void host_free(void *p) { if (p) { live_blocks--; free(p); } }

/* ---- code under test: real clock, MQTT transport and external runtime in one TU --------------------------- */
#define time(x) host_time(x)
#include "../../airngin_clock.c"
#define malloc(n) host_malloc(n)
#define free(p) host_free(p)
#include "../../airngin_mqtt.c"
#undef malloc
#undef free
#include "../../airngin_external.c"

/* ---- test helpers ----------------------------------------------------------------------------------------------- */
static airngin_event_data_t evs[256];
static int nev;
static void on_event(const airngin_event_data_t *e, void *ctx) { (void)ctx; if (nev < 256) evs[nev++] = *e; }
static int count(airngin_event_t t) { int n = 0; for (int i = 0; i < nev; i++) n += evs[i].type == t; return n; }
static int index_of(airngin_event_t t, int from) { for (int i = from; i < nev; i++) if (evs[i].type == t) return i; return -1; }

static airngin_cloud_credentials_t CRED = { "proj", "broker.example.com", "user", "pass", "client", NULL };
static ex_state_t st;
static esp_mqtt_client_handle_t cli(void) { return mt_client; }
#define SEC 1000000LL
#define MS  1000LL

static void init_ext_delay(uint32_t delay_ms)
{
    airngin_config_t c = AIRNGIN_CONFIG_DEFAULT();
    c.network_mode = AIRNGIN_NETWORK_EXTERNAL;
    c.cloud_credentials = &CRED;
    c.event_handler = on_event;
    c.external_reconnect_delay_ms = delay_ms;
    assert(airngin_init(&c) == ESP_OK);
}
static void init_ext(void) { init_ext_delay(3000); }
static void start_ext(void) { memset(&st, 0, sizeof(st)); host_auto_park = true; assert(airngin_start() == ESP_OK); }
static void stop_ext(void) { host_auto_park = true; assert(airngin_stop() == ESP_OK); }
static int step(int64_t dt_us) { now_us += dt_us; return ex_step(&st, now_us); }
static airngin_status_t status(void) { airngin_status_t s = AIRNGIN_STATUS_INIT; assert(airngin_get_status(&s) == ESP_OK); return s; }
static void ev(int id, esp_mqtt_event_t *e) { e->event_id = id; cli()->handler(NULL, "mqtt", id, e); }
static void mqtt_online(void) { esp_mqtt_event_t e = {0}; ev(MQTT_EVENT_CONNECTED, &e); e.msg_id = 7; ev(MQTT_EVENT_SUBSCRIBED, &e); }
/* step in 100 ms slices until a new MQTT start happens; returns the elapsed time in us (or -1) */
static int64_t wait_for_start(int64_t limit_us)
{
    const int before = client_start_calls;
    int64_t elapsed = 0;
    while (elapsed <= limit_us) {
        step(100 * MS); elapsed += 100 * MS;
        if (client_start_calls > before) return elapsed;
    }
    return -1;
}
static airngin_cloud_credentials_t mk(const char *p, const char *h, const char *u, const char *w, const char *c)
{ airngin_cloud_credentials_t x = { p, h, u, w, c, NULL }; return x; }

int main(void)
{
    /* ===== 1. configuration ===================================================================== */
    airngin_config_t c = AIRNGIN_CONFIG_DEFAULT();
    assert(c.external_reconnect_delay_ms == 3000);                                    /* Kconfig default, not 60 s */
    c.network_mode = AIRNGIN_NETWORK_EXTERNAL;
    assert(airngin_init(&c) == ESP_ERR_INVALID_ARG);                                 /* missing credentials */
    c.cloud_credentials = &CRED; c.network_mode = (airngin_network_mode_t)9;
    assert(airngin_init(&c) == ESP_ERR_INVALID_ARG);                                 /* unknown mode */
    c.network_mode = AIRNGIN_NETWORK_EXTERNAL; c.external_reconnect_delay_ms = AIRNGIN_EXTERNAL_RECONNECT_DELAY_MAX_MS + 1;
    assert(airngin_init(&c) == ESP_ERR_INVALID_ARG);                                 /* absurd delay */
    init_ext();
    airngin_status_t s0 = status();
    assert(s0.network_mode == AIRNGIN_NETWORK_EXTERNAL && s0.credentials_available && !s0.network_connected && !s0.ready && !s0.credentials_rejected);
    assert(airngin_request_provisioning() == ESP_ERR_NOT_SUPPORTED);
    assert(airngin_cancel_provisioning() == ESP_ERR_NOT_SUPPORTED);
    assert(airngin_deinit() == ESP_OK);

    /* ===== 2. network already up before start; untrusted clock keeps MQTT down ================== */
    init_ext(); nev = 0; host_epoch = 0;
    assert(airngin_external_network_set_connected(true) == ESP_OK);                  /* before airngin_start() */
    assert(status().network_connected && !status().ready);
    start_ext();
    assert(managed_calls == 0 && tasks_created == 1);
    step(100 * MS);
    assert(nev >= 2 && evs[0].type == AIRNGIN_EVENT_STARTED);                         /* STARTED precedes every runtime event */
    int nc = index_of(AIRNGIN_EVENT_NETWORK_CONNECTED, 0);
    assert(nc == 1 && evs[nc].data.network.source == AIRNGIN_NETWORK_SOURCE_EXTERNAL && evs[nc].data.network.reason == 0);
    for (int i = 0; i < 4; i++) step(10 * SEC);                                       /* far beyond the 3 s delay */
    airngin_status_t s = status();
    assert(s.network_connected && !s.clock_trusted && !s.mqtt_connected && !s.mqtt_ready && !s.ready);
    assert(client_start_calls == 0);                                                  /* delay expired but clock untrusted: no TLS */
    assert(airngin_publish("k", "v") == ESP_ERR_INVALID_STATE);
    host_epoch = 1800000000;                                                           /* the HOST established the time */
    step(100 * MS);
    assert(client_start_calls == 1 && status().clock_trusted && !status().ready);    /* starts at once: no second delay */
    mqtt_online(); step(100 * MS);
    assert(count(AIRNGIN_EVENT_MQTT_READY) == 1 && status().ready && airngin_is_ready());
    assert(forbidden.sntp_init == 0 && forbidden.sntp_deinit == 0);                   /* AirNgin never touched SNTP */
    host_epoch = 0; step(100 * MS);                                                    /* host clock became untrusted again */
    assert(!status().clock_trusted && !status().ready && client_stop_calls >= 1);

    /* ===== 3. EXTERNAL reconnect policy: ~3 s after "up", not 60 s ================================ */
    host_epoch = 1800000000;
    assert(wait_for_start(70 * SEC) >= 0); mqtt_online(); step(100 * MS); assert(status().ready);   /* (60 s MQTT back-off after the clock loss) */
    nev = 0;
    for (int i = 0; i < 3; i++) assert(airngin_external_network_set_connected(true) == ESP_OK);    /* duplicate up */
    step(100 * MS); step(100 * MS);
    assert(nev == 0 && status().ready);                                               /* idempotent: no events, no teardown */

    assert(airngin_publish("output", "on") == ESP_OK && live_blocks == 1);            /* queued, unsent */
    int pubs = publishes;
    assert(airngin_external_network_set_connected(false) == ESP_OK);
    s = status();
    assert(!s.network_connected && !s.ready && !airngin_is_ready());                   /* reacts immediately, before the owner runs */
    assert(airngin_publish("k", "v") == ESP_ERR_INVALID_STATE);                        /* publish while down */
    for (int i = 0; i < 3; i++) assert(airngin_external_network_set_connected(false) == ESP_OK);  /* duplicate down */
    step(100 * MS);
    assert(count(AIRNGIN_EVENT_NETWORK_DISCONNECTED) == 1 && count(AIRNGIN_EVENT_NETWORK_CONNECTED) == 0);
    int md = index_of(AIRNGIN_EVENT_MQTT_DISCONNECTED, 0);
    assert(md >= 0 && evs[md].data.mqtt.tx_discarded == 1);                            /* queued publish discarded, counted */
    assert(live_blocks == 0 && publishes == pubs && !airngin_transport_ready());
    step(100 * MS); assert(count(AIRNGIN_EVENT_NETWORK_DISCONNECTED) == 1);            /* no duplicate event */
    for (int i = 0; i < 5; i++) step(30 * SEC);                                        /* a long outage: nothing runs while down */
    int starts = client_start_calls;
    assert(starts >= 0 && !mt_started);

    nev = 0; assert(airngin_external_network_set_connected(true) == ESP_OK);
    step(100 * MS);
    assert(count(AIRNGIN_EVENT_NETWORK_CONNECTED) == 1 && !status().ready);
    int64_t waited = wait_for_start(30 * SEC);
    assert(waited >= 2800 * MS && waited <= 3300 * MS);                                /* the EXTERNAL delay (3 s), not 60 s */
    mqtt_online(); step(100 * MS);
    assert(status().ready && airngin_publish("output", "off") == ESP_OK);
    step(100 * MS);
    assert(publishes == pubs + 1 && !strcmp(last_pub, "[{\"key\":\"output\",\"value\":\"off\"}]"));   /* real serializer */

    /* configurable delay: another value is honoured (checked in section 8) */

    /* ===== 4. broker failure is not network loss: keeps the 60 s MQTT back-off, host untouched ====== */
    { bool hc; uint32_t g1, g2; airngin_internal_external_network(&hc, &g1);
      nev = 0; esp_mqtt_event_t gone = {0}; ev(MQTT_EVENT_DISCONNECTED, &gone);
      step(100 * MS); step(100 * MS);
      assert(!status().ready && status().network_connected);                           /* host still says "up" */
      assert(count(AIRNGIN_EVENT_MQTT_DISCONNECTED) == 1 && count(AIRNGIN_EVENT_NETWORK_DISCONNECTED) == 0);
      starts = client_start_calls;
      for (int i = 0; i < 5; i++) step(5 * SEC);                                       /* 25 s */
      assert(client_start_calls == starts);
      waited = wait_for_start(40 * SEC);
      assert(waited > 0 && waited <= 40 * SEC);                                        /* back-off ends ~60 s after the failure */
      airngin_internal_external_network(&hc, &g2); assert(g1 == g2);                   /* the host never had to toggle */
      mqtt_online(); step(100 * MS); assert(status().ready); }

    /* ===== 5. rapid up/down/up: stale session and stale reconnect timers ======================== */
    nev = 0; starts = client_start_calls; int stops = client_stop_calls;
    assert(airngin_external_network_set_connected(false) == ESP_OK);
    assert(airngin_external_network_set_connected(true) == ESP_OK);                    /* owner only sees "up" */
    step(100 * MS);
    int d = index_of(AIRNGIN_EVENT_NETWORK_DISCONNECTED, 0), u = index_of(AIRNGIN_EVENT_NETWORK_CONNECTED, 0);
    assert(d >= 0 && u > d);                                                           /* disconnected, THEN connected */
    assert(client_stop_calls == stops + 1 && !airngin_transport_ready() && !status().ready);
    esp_mqtt_event_t stale = { .msg_id = 7 }; ev(MQTT_EVENT_SUBSCRIBED, &stale);       /* late event of the dead session */
    assert(!airngin_transport_ready() && !status().ready);                            /* never becomes READY */
    step(1 * SEC); assert(client_start_calls == starts);                               /* still inside the delay */
    assert(wait_for_start(10 * SEC) >= 0);
    /* stale reconnect: UP(hold T1) ... DOWN ... UP(hold T2): nothing may start at T1 */
    mqtt_online(); step(100 * MS);
    assert(airngin_external_network_set_connected(false) == ESP_OK); step(100 * MS);
    assert(airngin_external_network_set_connected(true) == ESP_OK); step(100 * MS);   /* T1 = now + 3 s */
    starts = client_start_calls;
    step(1 * SEC);
    assert(airngin_external_network_set_connected(false) == ESP_OK); step(100 * MS);   /* cancels the first reconnect */
    assert(airngin_external_network_set_connected(true) == ESP_OK); step(100 * MS);   /* T2 = now + 3 s */
    step(2 * SEC);                                                                     /* ~3.3 s after the first "up" */
    assert(client_start_calls == starts);                                              /* the stale reconnect did not fire */
    assert(wait_for_start(5 * SEC) >= 0);                                              /* only the latest one does */

    /* ===== 6. network down while MQTT is still connecting ============================================ */
    assert(mt_started && !airngin_transport_ready());
    stops = client_stop_calls;
    assert(airngin_external_network_set_connected(false) == ESP_OK);
    step(100 * MS);
    assert(client_stop_calls == stops + 1 && !mt_started && !status().ready);
    esp_mqtt_event_t late = { .msg_id = 7 }; ev(MQTT_EVENT_SUBSCRIBED, &late);
    assert(!airngin_transport_ready());

    /* ===== 7. credentials rejected: suspended, then RECOVERED with new credentials ================== */
    assert(airngin_external_network_set_connected(true) == ESP_OK); step(100 * MS);
    assert(wait_for_start(10 * SEC) >= 0);
    nev = 0;
    esp_mqtt_error_codes_t eh = {
        .error_type = MQTT_ERROR_TYPE_CONNECTION_REFUSED,
        .connect_return_code = 5,
    };
    esp_mqtt_event_t refused = { .error_handle = &eh }; ev(MQTT_EVENT_ERROR, &refused);
    assert(step(100 * MS) == 2);
    int cr = index_of(AIRNGIN_EVENT_CREDENTIALS_REJECTED, 0);
    assert(cr >= 0 && evs[cr].data.mqtt.reason == 5 && status().credentials_rejected);
    starts = client_start_calls; for (int i = 0; i < 12; i++) step(11 * SEC);
    assert(client_start_calls == starts);                                              /* no retry storm */
    assert(count(AIRNGIN_EVENT_CREDENTIALS_REJECTED) == 1);
    assert(count(AIRNGIN_EVENT_PROVISIONING_STARTED) + count(AIRNGIN_EVENT_PROVISIONING_FAILED) == 0);
    int inits = client_inits;
    airngin_cloud_credentials_t fixed = mk("proj", "broker.example.com", "user", "newpass", "client");
    uint32_t gen_before = airngin_internal_cloud_generation();
    assert(airngin_external_set_cloud_credentials(&fixed) == ESP_OK);
    assert(airngin_internal_cloud_generation() == gen_before + 1 && !status().credentials_rejected);
    step(100 * MS);
    assert(client_inits == inits + 1 && !strcmp(cfg_pass, "newpass"));                 /* new client, new password */
    waited = wait_for_start(10 * SEC); assert(waited >= 2800 * MS && waited <= 3300 * MS);   /* normal external delay, no 60 s */
    mqtt_online(); step(100 * MS);
    assert(status().ready && !status().credentials_rejected && count(AIRNGIN_EVENT_MQTT_READY) >= 1);
    assert(count(AIRNGIN_EVENT_CREDENTIALS_REJECTED) == 1);

    /* ===== 8. update while READY: identity, project, broker, client; TX discarded; counters kept ===== */
    for (int i = 0; i < CONFIG_AIRNGIN_TX_QUEUE_DEPTH; i++) assert(airngin_publish("k", "v") == ESP_OK);
    assert(airngin_publish("k", "v") == ESP_ERR_NO_MEM);                               /* tx_rejected = 1 */
    assert(live_blocks == CONFIG_AIRNGIN_TX_QUEUE_DEPTH && status().tx_rejected == 1);
    nev = 0; pubs = publishes; inits = client_inits;
    airngin_cloud_credentials_t moved = mk("proj2", "other.example.com", "user2", "pass2", "client2");
    assert(airngin_external_set_cloud_credentials(&moved) == ESP_OK);
    s = status();
    assert(!s.ready && !s.mqtt_ready && !s.mqtt_connected && s.network_connected);    /* stale session is no longer reported */
    assert(airngin_publish("k", "v") == ESP_ERR_INVALID_STATE);                        /* ... and refuses publishes */
    step(100 * MS);
    assert(client_inits == inits + 1 && !mt_started && !airngin_transport_ready());
    md = index_of(AIRNGIN_EVENT_MQTT_DISCONNECTED, 0);
    assert(md >= 0 && evs[md].data.mqtt.tx_discarded == (uint32_t)CONFIG_AIRNGIN_TX_QUEUE_DEPTH);   /* nothing sent under the old identity */
    assert(live_blocks == 0 && publishes == pubs);
    assert(count(AIRNGIN_EVENT_NETWORK_DISCONNECTED) == 0 && status().network_connected);   /* no fake network edge */
    assert(!strncmp(mt_in, "proj2/ServerToDevice/", 21) && !strcmp(mt_out, "proj2/DeviceToServer"));
    assert(!strcmp(cfg_host, "other.example.com") && !strcmp(mt_broker, "other.example.com"));
    assert(!strcmp(cfg_cid, "client2") && !strcmp(cfg_user, "user2") && !strcmp(cfg_pass, "pass2"));
    assert(status().tx_rejected == 1);                                                 /* diagnostics survive the rotation */
    assert(wait_for_start(10 * SEC) >= 0);
    mqtt_online(); step(100 * MS);
    assert(!strcmp(last_sub_topic, "proj2/ServerToDevice/VTRA0000000001"));
    assert(status().ready && airngin_publish("a", "b") == ESP_OK);
    step(100 * MS); assert(!strcmp(last_pub_topic, "proj2/DeviceToServer"));         /* no cached old topic */

    /* ===== 9. update while the network is down / while the clock is untrusted ========================== */
    assert(airngin_external_network_set_connected(false) == ESP_OK); step(100 * MS);
    inits = client_inits; starts = client_start_calls;
    airngin_cloud_credentials_t offline = mk("proj3", "net-down.example.com", "u3", "p3", "c3");
    assert(airngin_external_set_cloud_credentials(&offline) == ESP_OK);
    step(100 * MS);
    assert(client_inits == inits + 1 && !strcmp(cfg_cid, "c3"));
    for (int i = 0; i < 4; i++) step(10 * SEC);
    assert(client_start_calls == starts && !mt_started);                               /* no connection attempt while down */
    assert(airngin_external_network_set_connected(true) == ESP_OK); step(100 * MS);
    assert(wait_for_start(10 * SEC) >= 0);                                             /* then the NEW credentials are used */
    assert(!strcmp(cfg_host, "net-down.example.com") && !strcmp(mt_out, "proj3/DeviceToServer"));
    mqtt_online(); step(100 * MS); assert(status().ready);

    host_epoch = 0; step(100 * MS);                                                    /* clock untrusted: session stops */
    assert(!status().ready);
    airngin_cloud_credentials_t clk = mk("proj4", "clock.example.com", "u4", "p4", "c4");
    inits = client_inits; starts = client_start_calls;
    assert(airngin_external_set_cloud_credentials(&clk) == ESP_OK); step(100 * MS);
    assert(client_inits == inits + 1);
    for (int i = 0; i < 3; i++) step(30 * SEC);
    assert(client_start_calls == starts);                                              /* waits for a trusted clock */
    host_epoch = 1800000000; step(100 * MS);
    assert(client_start_calls == starts + 1 && !strcmp(cfg_host, "clock.example.com"));   /* starts promptly once trusted */
    mqtt_online(); step(100 * MS); assert(status().ready);

    /* ===== 10. rapid updates, invalid replacement, stale session cannot become READY ================== */
    inits = client_inits; gen_before = airngin_internal_cloud_generation();
    airngin_cloud_credentials_t A = mk("pa", "a.example.com", "ua", "pa", "ca"), B = mk("pb", "b.example.com", "ub", "pb", "cb"),
                                C = mk("pc", "c.example.com", "uc", "pc", "cc");
    assert(airngin_external_set_cloud_credentials(&A) == ESP_OK);
    assert(airngin_external_set_cloud_credentials(&B) == ESP_OK);
    assert(airngin_external_set_cloud_credentials(&C) == ESP_OK);
    airngin_cloud_credentials_t bad = mk("p/x", "d.example.com", "u", "p", "c");
    assert(airngin_external_set_cloud_credentials(&bad) == ESP_ERR_INVALID_ARG);       /* rejected: old ones stay */
    assert(airngin_external_set_cloud_credentials(NULL) == ESP_ERR_INVALID_ARG);
    assert(airngin_internal_cloud_generation() == gen_before + 3);
    step(100 * MS);
    assert(client_inits == inits + 1 && !strcmp(cfg_cid, "cc") && !strcmp(cfg_host, "c.example.com"));   /* only the latest is used */
    assert(wait_for_start(10 * SEC) >= 0);
    esp_mqtt_event_t conn = {0}; ev(MQTT_EVENT_CONNECTED, &conn);                      /* session of generation C is up ... */
    airngin_cloud_credentials_t D = mk("pd", "d.example.com", "ud", "pd", "cd");
    assert(airngin_external_set_cloud_credentials(&D) == ESP_OK);                      /* ... but D arrives before SUBACK */
    conn.msg_id = 7; ev(MQTT_EVENT_SUBSCRIBED, &conn);                                 /* old session reaches "subscribed" */
    s = status();
    assert(!s.ready && !s.mqtt_ready && !airngin_is_ready());                          /* generation C must not be READY */
    step(100 * MS);
    assert(!status().ready && !airngin_transport_ready() && !strcmp(cfg_cid, "cd"));
    ev(MQTT_EVENT_SUBSCRIBED, &conn);                                                  /* late event from the dead session */
    assert(!airngin_transport_ready() && !status().ready);
    assert(wait_for_start(10 * SEC) >= 0); mqtt_online(); step(100 * MS); assert(status().ready);

    /* ===== 11. stress: 100 credential rotations, no growth, no leak ================================== */
    int clients0 = live_clients, queues0 = live_queues, groups0 = live_groups;
    for (int i = 0; i < 100; i++) {
        char project[16], host[48], user[16], pass[16], cid[16];
        snprintf(project, sizeof(project), "p%d", i); snprintf(host, sizeof(host), "h%d.example.com", i);
        snprintf(user, sizeof(user), "u%d", i); snprintf(pass, sizeof(pass), "w%d", i); snprintf(cid, sizeof(cid), "c%d", i);
        airngin_cloud_credentials_t r = mk(project, host, user, pass, cid);
        (void)airngin_publish("k", "v"); (void)airngin_publish("k", "v");              /* pending TX at rotation time */
        assert(airngin_external_set_cloud_credentials(&r) == ESP_OK);
        memset(project, 'Z', sizeof(project)); memset(pass, 'Z', sizeof(pass));       /* caller scribbles over its copies */
        step(100 * MS);
        assert(live_blocks == 0 && !strcmp(cfg_cid, cid) && strncmp(cfg_pass, "ZZ", 2) != 0);
        assert(wait_for_start(10 * SEC) >= 0);
        mqtt_online(); step(100 * MS);
        assert(status().ready);
        assert(live_clients == clients0 && live_queues == queues0 && live_groups == groups0);
    }
    airngin_status_t fin = status();
    assert(fin.tx_rejected == 1);                                                      /* counters survived 100 rotations */

    /* ===== 12. stop with network up; credentials survive stop/start; deinit wipes ===================== */
    int deleted = tasks_deleted;
    stop_ext();
    assert(airngin_get_state() == AIRNGIN_STATE_INITIALIZED && tasks_deleted == deleted + 1);
    assert(live_clients == 0 && live_queues == 0 && live_groups == 0 && live_blocks == 0);
    assert(status().network_connected);                                                /* the host's network is untouched */
    airngin_cloud_credentials_t after_stop = mk("pz", "z.example.com", "uz", "pz", "cz");
    assert(airngin_external_set_cloud_credentials(&after_stop) == ESP_OK);             /* INITIALIZED: accepted */
    start_ext(); nev = 0; starts = client_start_calls;
    step(100 * MS);
    assert(!strcmp(cfg_cid, "cz") && count(AIRNGIN_EVENT_NETWORK_CONNECTED) == 1);     /* restart uses the latest credentials */
    assert(wait_for_start(10 * SEC) >= 0); mqtt_online(); step(100 * MS); assert(status().ready);
    stop_ext();
    assert(airngin_external_set_cloud_credentials(&after_stop) == ESP_OK);             /* INITIALIZED again */
    assert(airngin_deinit() == ESP_OK && !airngin_internal_cloud_profile(&(airngin_profile){0}, NULL));
    assert(airngin_external_set_cloud_credentials(&after_stop) == ESP_ERR_INVALID_STATE);   /* UNINITIALIZED */
    assert(live_clients == 0 && live_queues == 0 && live_groups == 0);

    /* ===== 13. the reconnect delay is configurable ================================================== */
    init_ext_delay(500); nev = 0; host_epoch = 1800000000;
    assert(airngin_external_network_set_connected(true) == ESP_OK); start_ext();
    waited = wait_for_start(10 * SEC); assert(waited >= 400 * MS && waited <= 800 * MS);
    stop_ext(); assert(airngin_deinit() == ESP_OK);
    init_ext_delay(0); start_ext();
    assert(airngin_external_network_set_connected(true) == ESP_OK);
    waited = wait_for_start(10 * SEC); assert(waited >= 0 && waited <= 200 * MS);
    stop_ext(); assert(airngin_deinit() == ESP_OK);

    /* ===== 14. EXTERNAL A/B -> C/D: real replacement path updates both MQTT and Database ============= */
    CRED = mk("7667937654372XNN", "broker.example.com", "A", "B", "client-a");
    init_ext_delay(0); host_epoch = 1800000000; start_ext();
    assert(airngin_external_network_set_connected(true) == ESP_OK);
    assert(wait_for_start(10 * SEC) >= 0);
    assert(!strcmp(cfg_user, "A") && !strcmp(cfg_pass, "B"));
    uint32_t db_id = 0;
    assert(airngin_database_set("rotation1", "value", &db_id) == ESP_OK);
    run_db_worker(); airngin_database_poll();
    assert(strstr(db_last_body, "Username=A&Password=B&") == db_last_body);

    airngin_cloud_credentials_t rotated = mk("7667937654372XNN", "broker.example.com", "C", "D", "client-c");
    assert(airngin_external_set_cloud_credentials(&rotated) == ESP_OK);
    assert(airngin_database_set("rotation1", "value", &db_id) == ESP_ERR_INVALID_STATE); /* replacement not applied yet */
    step(100 * MS);
    assert(!strcmp(cfg_user, "C") && !strcmp(cfg_pass, "D"));
    assert(airngin_database_set("rotation1", "value", &db_id) == ESP_OK);
    run_db_worker(); airngin_database_poll();
    assert(strstr(db_last_body, "Username=C&Password=D&") == db_last_body);
    stop_ext(); assert(airngin_deinit() == ESP_OK);

    /* ===== 15. ownership isolation: nothing network-related was ever touched ======================== */
    assert(managed_calls == 0);
    assert(forbidden.esp_wifi_init == 0 && forbidden.esp_wifi_start == 0 && forbidden.esp_wifi_stop == 0 && forbidden.esp_wifi_deinit == 0);
    assert(forbidden.create_default_wifi_sta == 0 && forbidden.create_default_wifi_ap == 0 && forbidden.destroy_default_wifi == 0);
    assert(forbidden.sntp_init == 0 && forbidden.sntp_deinit == 0 && forbidden.httpd_start == 0 && forbidden.httpd_stop == 0);
    assert(forbidden.nvs_flash_init == 0 && forbidden.esp_netif_init == 0 && forbidden.event_loop_create_default == 0);
    assert(forbidden_total() == 0);
    printf("isolation: wifi_init=%d wifi_start=%d wifi_stop=%d wifi_deinit=%d sta_netif=%d ap_netif=%d destroy_netif=%d "
           "sntp_init=%d sntp_deinit=%d httpd_start=%d httpd_stop=%d nvs_init=%d managed_runtime_calls=%d\n",
           forbidden.esp_wifi_init, forbidden.esp_wifi_start, forbidden.esp_wifi_stop, forbidden.esp_wifi_deinit,
           forbidden.create_default_wifi_sta, forbidden.create_default_wifi_ap, forbidden.destroy_default_wifi,
           forbidden.sntp_init, forbidden.sntp_deinit, forbidden.httpd_start, forbidden.httpd_stop,
           forbidden.nvs_flash_init, managed_calls);
    printf("rotations: 100 done, clients=%d queues=%d event_groups=%d tx_blocks=%d\n", live_clients, live_queues, live_groups, live_blocks);

    /* ===== 15. managed mode is still routed to the managed runtime; credential API refused ========== */
    airngin_config_t m = AIRNGIN_CONFIG_DEFAULT();
    m.event_handler = on_event;
    assert(airngin_init(&m) == ESP_OK && airngin_start() == ESP_OK);
    assert(managed_calls > 0);
    assert(airngin_external_network_set_connected(true) == ESP_ERR_NOT_SUPPORTED);
    assert(airngin_external_set_cloud_credentials(&CRED) == ESP_ERR_NOT_SUPPORTED);   /* the stored profile is never touched */
    assert(airngin_request_provisioning() == ESP_OK);
    assert(airngin_stop() == ESP_OK && airngin_deinit() == ESP_OK);

    puts("external network tests passed");
    return 0;
}
