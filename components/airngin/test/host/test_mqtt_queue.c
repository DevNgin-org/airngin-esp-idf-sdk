/* Compiles the REAL airngin_mqtt.c against host stubs of FreeRTOS queue / ESP-MQTT and drives
 * its event callback: queue overflow accounting, fragmentation, stop/destroy idempotence. */
#include "airngin_transport.h"
#include "airngin_protocol.h"
#include "airngin_internal.h"
#include "airngin_clock.h"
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
esp_err_t esp_mqtt_client_start(esp_mqtt_client_handle_t c) { (void)c; return start_result; }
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
bool airngin_clock_trusted(void) { return true; }
esp_err_t airngin_protocol_process(const char *p, size_t n, char *r, size_t cap, size_t *rl)
{ (void)p; (void)n; (void)cap; processed++; if (reply_len) memset(r, 'r', reply_len); *rl = reply_len; return ESP_OK; }

#include "../../airngin_mqtt.c"

#define TOPIC "proj/ServerToDevice/VTRA0000000001"
static esp_mqtt_client_handle_t cli(void) { return mt_client; }
static void ev(int id, esp_mqtt_event_t *e) { e->event_id = id; cli()->handler(NULL, "mqtt", id, e); }

static void data(const char *payload, int total, int off, int len, bool with_topic)
{
    esp_mqtt_event_t e = {0};
    e.data = (char *)payload + off; e.data_len = len; e.total_data_len = total; e.current_data_offset = off;
    if (with_topic) { e.topic = (char *)TOPIC; e.topic_len = (int)strlen(TOPIC); }
    ev(MQTT_EVENT_DATA, &e);
}

static void bring_online(void)
{
    airngin_profile p = {0};
    strcpy(p.projectCode, "proj"); strcpy(p.mqttBroker, "broker.example.com");
    strcpy(p.mqttUser, "u"); strcpy(p.mqttPass, "p"); strcpy(p.clientId, "c");
    assert(airngin_transport_init(&p) == ESP_OK);
    now_us += 100000000; assert(airngin_transport_tick(true, now_us) == 0);   /* start */
    esp_mqtt_event_t e = {0}; ev(MQTT_EVENT_CONNECTED, &e);
    e.msg_id = 7; ev(MQTT_EVENT_SUBSCRIBED, &e);
    assert(mt_ready);
}

static void managed_policy_tests(void)
{
    /* MANAGED mode: the 60 s Wi-Fi restoration delay is unchanged (EXTERNAL mode uses hold_until instead) */
    const int64_t t = 5000000;
    airngin_transport_wifi_recovered(t);
    assert(mt_next == t + 60000000LL);
    airngin_transport_hold_until(t + 3000000LL);          /* the external helper is a plain override */
    assert(mt_next == t + 3000000LL);
}

static void tx_tests(void)
{
    uint32_t rx, rej, fail;
    const int depth = CONFIG_AIRNGIN_TX_QUEUE_DEPTH;
    nev = 0; live_blocks = 0; publish_result = 1; publishes = 0; start_result = ESP_OK; stop_result = ESP_OK;

    /* initialized but transport not ready: refused, not counted as a queue rejection */
    airngin_profile p = {0}; strcpy(p.projectCode, "proj"); strcpy(p.mqttBroker, "b.example.com");
    assert(airngin_transport_enqueue_publish("k", 1, "v", 1) == ESP_ERR_INVALID_STATE);   /* no transport yet */
    assert(airngin_transport_init(&p) == ESP_OK);
    assert(airngin_transport_enqueue_publish("k", 1, "v", 1) == ESP_ERR_INVALID_STATE);   /* not connected */
    airngin_transport_counters(&rx, &rej, &fail); assert(rej == 0 && fail == 0);
    assert(airngin_transport_destroy() == ESP_OK);

    /* successful queue + transmit through the owner tick */
    bring_online();
    now_us += 100; airngin_transport_tick(true, now_us);                 /* emits MQTT_READY */
    assert(nev == 1 && evs[0].type == AIRNGIN_EVENT_MQTT_READY);
    assert(airngin_transport_ready() && airngin_transport_connected());
    assert(airngin_transport_enqueue_publish("output", 6, "on", 2) == ESP_OK && live_blocks == 1);
    assert(publishes == 0);                                                /* nothing sent from the caller task */
    now_us += 100; airngin_transport_tick(true, now_us);
    assert(publishes == 1 && !strcmp(last_pub, "[output=on]") && live_blocks == 0);

    /* queue full: refused with ESP_ERR_NO_MEM, counted, nothing leaked, nothing silently dropped */
    for (int i = 0; i < depth; i++) assert(airngin_transport_enqueue_publish("k", 1, "v", 1) == ESP_OK);
    assert(airngin_transport_enqueue_publish("k", 1, "v", 1) == ESP_ERR_NO_MEM);
    assert(live_blocks == depth);
    airngin_transport_counters(&rx, &rej, &fail); assert(rej == 1);
    publishes = 0; now_us += 100; airngin_transport_tick(true, now_us);
    assert(publishes == depth && live_blocks == 0);

    /* MQTT publish failure: counted, block freed, no crash */
    publish_result = -1;
    assert(airngin_transport_enqueue_publish("k", 1, "v", 1) == ESP_OK);
    now_us += 100; airngin_transport_tick(true, now_us);
    airngin_transport_counters(&rx, &rej, &fail); assert(fail == 1 && live_blocks == 0);
    publish_result = 1;

    /* session ended before the owner sent it: the stale block is discarded, never sent later */
    assert(airngin_transport_enqueue_publish("k", 1, "v", 1) == ESP_OK);
    mt_epoch++;                                                            /* a racing producer from an older session */
    publishes = 0; now_us += 100; airngin_transport_tick(true, now_us);
    assert(publishes == 0 && live_blocks == 0);

    /* disconnect before send: queued items are dropped, reported, and new ones refused */
    nev = 0;
    for (int i = 0; i < 3; i++) assert(airngin_transport_enqueue_publish("k", 1, "v", 1) == ESP_OK);
    esp_mqtt_event_t e = {0}; ev(MQTT_EVENT_DISCONNECTED, &e);
    assert(airngin_transport_enqueue_publish("k", 1, "v", 1) == ESP_ERR_INVALID_STATE);
    publishes = 0; now_us += 100; airngin_transport_tick(true, now_us);
    assert(publishes == 0 && live_blocks == 0 && !airngin_transport_ready());
    int found = -1; for (int i = 0; i < nev; i++) if (evs[i].type == AIRNGIN_EVENT_MQTT_DISCONNECTED) found = i;
    /* 3 queued here + 1 stale block discarded earlier in the same session */
    assert(found >= 0 && evs[found].data.mqtt.tx_discarded == 4);

    /* cleanup with pending TX frees everything and closes the public path */
    now_us += 100000000; mt_next = 0; airngin_transport_tick(true, now_us);   /* restart session */
    ev(MQTT_EVENT_CONNECTED, &e); e.msg_id = 7; ev(MQTT_EVENT_SUBSCRIBED, &e);
    for (int i = 0; i < 4; i++) assert(airngin_transport_enqueue_publish("k", 1, "v", 1) == ESP_OK);
    assert(live_blocks == 4);
    assert(airngin_transport_destroy() == ESP_OK);
    assert(live_blocks == 0 && live_queues == 0 && live_clients == 0);
    assert(airngin_transport_enqueue_publish("k", 1, "v", 1) == ESP_ERR_INVALID_STATE);
    assert(airngin_transport_destroy() == ESP_OK);

    /* repeated start/stop cycles with pending TX do not leak */
    for (int cycle = 0; cycle < 5; cycle++) {
        bring_online();
        assert(airngin_transport_enqueue_publish("k", 1, "v", 1) == ESP_OK);
        assert(airngin_transport_destroy() == ESP_OK);
        assert(live_blocks == 0 && live_queues == 0 && live_clients == 0);
    }

    /* event ordering + credential rejection data */
    nev = 0; bring_online();
    now_us += 100; airngin_transport_tick(true, now_us);                   /* READY */
    esp_mqtt_error_codes_t eh = {
        .error_type = MQTT_ERROR_TYPE_CONNECTION_REFUSED,
        .connect_return_code = 5,
    };
    esp_mqtt_event_t err_ev = { .error_handle = &eh }; ev(MQTT_EVENT_ERROR, &err_ev);
    now_us += 100; assert(airngin_transport_tick(true, now_us) == 2);
    assert(nev >= 3 && evs[0].type == AIRNGIN_EVENT_MQTT_READY);
    assert(evs[1].type == AIRNGIN_EVENT_MQTT_DISCONNECTED);                  /* disconnect first ... */
    assert(evs[2].type == AIRNGIN_EVENT_CREDENTIALS_REJECTED && evs[2].data.mqtt.reason == 5);   /* ... then rejected */
    assert(airngin_transport_destroy() == ESP_OK && live_blocks == 0);
}

int main(void)
{
    const int depth = CONFIG_AIRNGIN_COMMAND_QUEUE_DEPTH;
    bring_online();
    assert(mt_running && mt_started);

    /* more complete commands than queue capacity: oldest kept, extra dropped, counted, logged */
    const int total = depth + 5; unsigned warn_before = host_warn_count;
    for (int i = 0; i < total; i++) data("{}", 2, 0, 2, true);
    assert(airngin_transport_dropped_count() == 5U);
    assert(host_warn_count == warn_before + 1U);          /* rate limited: one line within 1 s */
    now_us += 2000000; data("{}", 2, 0, 2, true);        /* still full -> new drop, new (rate-limited) log */
    assert(airngin_transport_dropped_count() == 6U && host_warn_count == warn_before + 2U);
    processed = 0; reply_len = 0;
    now_us += 100; assert(airngin_transport_tick(true, now_us) == 0);
    assert(processed == depth);                           /* exactly the queued ones were executed */
    assert(mt_queue->count == 0);

    /* reply publish: failure is logged and survived */
    reply_len = 10; publish_result = -1; publishes = 0; warn_before = host_warn_count;
    data("{}", 2, 0, 2, true); now_us += 100; airngin_transport_tick(true, now_us);
    assert(publishes == 1 && host_warn_count == warn_before + 1U);
    publish_result = 1; reply_len = 0;

    /* fragmentation: 3 fragments reassemble; bad continuation resets without queueing */
    const char msg[] = "0123456789"; processed = 0;
    data(msg, 10, 0, 4, true); data(msg, 10, 4, 4, false); data(msg, 10, 8, 2, false);
    now_us += 100; airngin_transport_tick(true, now_us); assert(processed == 1);
    data(msg, 10, 0, 4, true); data(msg, 10, 5, 4, false);          /* offset gap */
    data(msg, 10, 4, 6, false);                                      /* assembly already reset */
    now_us += 100; airngin_transport_tick(true, now_us); assert(processed == 1);
    esp_mqtt_event_t big = {0}; big.total_data_len = 4097; big.data_len = 4; big.data = (char *)msg; big.topic = (char *)TOPIC; big.topic_len = (int)strlen(TOPIC);
    ev(MQTT_EVENT_DATA, &big); assert(!mt_assembling);               /* over max payload */
    esp_mqtt_event_t wrong = {0}; wrong.total_data_len = 2; wrong.data_len = 2; wrong.data = "{}"; wrong.topic = "other/topic"; wrong.topic_len = 11;
    ev(MQTT_EVENT_DATA, &wrong); assert(!mt_assembling);             /* wrong topic */

    /* stop failure keeps state (not pretended-stopped); destroy is still authoritative */
    stop_result = ESP_FAIL; stop_calls = 0;
    assert(airngin_transport_stop() == ESP_FAIL);
    assert(mt_started && mt_running && mt_failed);
    stop_result = ESP_OK;
    assert(airngin_transport_stop() == ESP_OK && !mt_started && !mt_running);
    /* restart then fail stop, destroy anyway */
    now_us += 100000000; mt_next = 0; airngin_transport_tick(true, now_us); assert(mt_running);
    stop_result = ESP_FAIL;
    assert(airngin_transport_destroy() == ESP_OK);
    assert(live_clients == 0 && live_queues == 0 && mt_client == NULL);
    /* idempotent destroy / stop */
    assert(airngin_transport_destroy() == ESP_OK && airngin_transport_destroy() == ESP_OK);
    assert(airngin_transport_stop() == ESP_OK);
    assert(live_clients == 0 && live_queues == 0 && destroy_calls == 1);

    /* a client whose start() failed was never running: nothing to stop */
    stop_result = ESP_OK; start_result = ESP_FAIL; stop_calls = 0;
    airngin_profile p = {0}; strcpy(p.projectCode, "proj"); strcpy(p.mqttBroker, "b.example.com");
    assert(airngin_transport_init(&p) == ESP_OK);
    now_us += 100000000; airngin_transport_tick(true, now_us);
    assert(!mt_started && !mt_running && stop_calls == 0);
    assert(airngin_transport_destroy() == ESP_OK && live_clients == 0 && live_queues == 0);

    managed_policy_tests();
    tx_tests();
    puts("mqtt queue/transport tests passed");
    return 0;
}
