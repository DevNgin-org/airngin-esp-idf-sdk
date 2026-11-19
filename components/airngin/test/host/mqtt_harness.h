#pragma once
/* Shared host harness: the REAL airngin_mqtt.c is #included after this header (see test_aes_transport.c). */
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
#include <time.h>
__asm__(".data\n.globl _binary_airngin_root_ca_pem_start\n_binary_airngin_root_ca_pem_start:\n.asciz \"PEM\"\n"
        ".globl _binary_airngin_root_ca_pem_end\n_binary_airngin_root_ca_pem_end:\n.byte 0\n");

unsigned host_warn_count;
static int64_t now_us = 1000000;
int64_t esp_timer_get_time(void) { return now_us; }
static bool clock_ok = true;
bool airngin_clock_trusted(void) { return clock_ok; }
void esp_fill_random(void *buf, size_t len) { unsigned char *b = buf; for (size_t i = 0; i < len; ++i) b[i] = (unsigned char)(rand() >> 7); }

struct HostQueue { unsigned depth, size, head, count; unsigned char *buf; };
static int live_queues, live_clients;
QueueHandle_t xQueueCreate(unsigned d, unsigned s) { struct HostQueue *q = calloc(1, sizeof(*q)); q->depth = d; q->size = s; q->buf = malloc((size_t)d * s); live_queues++; return q; }
BaseType_t xQueueSend(QueueHandle_t q, const void *it, unsigned t) { (void)t; if (q->count == q->depth) return pdFAIL; memcpy(q->buf + ((q->head + q->count) % q->depth) * q->size, it, q->size); q->count++; return pdPASS; }
BaseType_t xQueueReceive(QueueHandle_t q, void *it, unsigned t) { (void)t; if (!q->count) return pdFALSE; memcpy(it, q->buf + q->head * q->size, q->size); q->head = (q->head + 1) % q->depth; q->count--; return pdTRUE; }
BaseType_t xQueueReset(QueueHandle_t q) { q->head = q->count = 0; return pdPASS; }
void vQueueDelete(QueueHandle_t q) { free(q->buf); free(q); live_queues--; }
void vTaskDelay(unsigned t) { (void)t; }

#define MAX_SUBS 16
static char sub_topics[MAX_SUBS][128]; static int sub_qos[MAX_SUBS], sub_ids[MAX_SUBS], sub_count;
static char unsub_topics[MAX_SUBS][128]; static int unsub_ids[MAX_SUBS], unsub_count;
static int next_msg_id = 7;
struct esp_mqtt_client { host_mqtt_handler_t handler; };
static int publishes, subscribes;
static char last_pub_topic[128], last_sub_topic[128];
static char last_pub[8192]; static int last_pub_len; static int last_pub_qos, pub_ret = 1;
static char mqtt_cfg_host[128], mqtt_cfg_user[32], mqtt_cfg_pass[32], mqtt_cfg_client_id[64];
esp_mqtt_client_handle_t esp_mqtt_client_init(const esp_mqtt_client_config_t *c)
{
    snprintf(mqtt_cfg_host, sizeof(mqtt_cfg_host), "%s", c->broker.address.hostname);
    snprintf(mqtt_cfg_user, sizeof(mqtt_cfg_user), "%s", c->credentials.username);
    snprintf(mqtt_cfg_pass, sizeof(mqtt_cfg_pass), "%s", c->credentials.authentication.password);
    snprintf(mqtt_cfg_client_id, sizeof(mqtt_cfg_client_id), "%s", c->credentials.client_id);
    live_clients++;
    return calloc(1, sizeof(struct esp_mqtt_client));
}
esp_err_t esp_mqtt_client_register_event(esp_mqtt_client_handle_t c, int id, host_mqtt_handler_t h, void *a) { (void)id; (void)a; c->handler = h; return ESP_OK; }
esp_err_t esp_mqtt_client_start(esp_mqtt_client_handle_t c) { (void)c; return ESP_OK; }
esp_err_t esp_mqtt_client_stop(esp_mqtt_client_handle_t c) { (void)c; return ESP_OK; }
esp_err_t esp_mqtt_client_destroy(esp_mqtt_client_handle_t c) { free(c); live_clients--; return ESP_OK; }
int esp_mqtt_client_subscribe(esp_mqtt_client_handle_t c, const char *t, int q)
{
    (void)c; subscribes++; snprintf(last_sub_topic, sizeof(last_sub_topic), "%s", t);
    snprintf(sub_topics[sub_count % MAX_SUBS], 128, "%s", t); sub_qos[sub_count % MAX_SUBS] = q;
    const int id = (sub_count == 0 || !strstr(t, "/Time")) ? 7 : ++next_msg_id;   /* core keeps the historic id 7 */
    sub_ids[sub_count % MAX_SUBS] = id; sub_count++;
    return id;
}
int esp_mqtt_client_publish(esp_mqtt_client_handle_t c, const char *t, const char *d, int l, int q, int r)
{ (void)c; (void)r; last_pub_qos = q; publishes++; snprintf(last_pub_topic, sizeof(last_pub_topic), "%s", t); memcpy(last_pub, d, (size_t)l); last_pub[l] = 0; last_pub_len = l; return pub_ret; }

const char *airngin_internal_serial(void) { return "VTRA0000000001"; }
static airngin_event_data_t evs[16]; static int nev;
void airngin_internal_emit(const airngin_event_data_t *e) { if (nev < 16) evs[nev++] = *e; }
void airngin_internal_emit_event(airngin_event_t e) { airngin_event_data_t d = { .type = e }; airngin_internal_emit(&d); }

/* the host application: counts calls, answers "on" for key=output */
static int handler_calls; static char handler_key[80], handler_value[600]; static bool handler_replies = true;
esp_err_t airngin_internal_dispatch(const airngin_command_t *c, airngin_command_result_t *r)
{
    handler_calls++; snprintf(handler_key, sizeof(handler_key), "%s", c->key); snprintf(handler_value, sizeof(handler_value), "%s", c->value);
    if (handler_replies) { r->has_value = true; snprintf(r->value, sizeof(r->value), "on"); }
    return ESP_OK;
}


/* ---- 1.5.0 additions: unsubscribe / time-feed wish / recorded subscriptions ------------------------------------------ */
static bool time_wish; static airngin_time_source_t time_wish_source;
static airngin_time_info_t time_stored; static int time_store_calls;
bool airngin_internal_time_wanted(airngin_time_source_t *s) { if (s) *s = time_wish_source; return time_wish; }
void airngin_internal_time_store(const airngin_time_info_t *i) { time_stored = *i; time_store_calls++; }
int esp_mqtt_client_unsubscribe(esp_mqtt_client_handle_t c, const char *t)
{ (void)c; snprintf(unsub_topics[unsub_count % MAX_SUBS], 128, "%s", t); unsub_ids[unsub_count % MAX_SUBS] = ++next_msg_id; return unsub_ids[unsub_count++ % MAX_SUBS]; }
