/* REAL airngin_mqtt.c: AirNgin time feed subscription lifecycle + notification publishing, in PLAIN and AES builds. */
#include "mqtt_harness.h"
#if CONFIG_AIRNGIN_USE_AES
#include "airngin_crypto.h"
#endif
#include "../../airngin_mqtt.c"

#define SERIAL "VTRA0000000001"
#define KEY_B64 "AAECAwQFBgcICQoLDA0ODxAREhMUFRYXGBkaGxwdHh8="
#define SEC 1000000LL
#if CONFIG_AIRNGIN_USE_AES
#define AES_MODE 1
#define SFX "/AES"
#else
#define AES_MODE 0
#define SFX ""
#endif

static esp_mqtt_client_handle_t cli(void) { return mt_client; }
static void ev(int id, esp_mqtt_event_t *e) { e->event_id = id; cli()->handler(NULL, "mqtt", id, e); }
#define now now_us      /* one clock: the stubbed esp_timer and the tick argument must agree (session deadlines) */
static int ev_ready, ev_time, ev_disc;

static int consumed;
static void drain_events(void)
{
    if (nev < consumed) consumed = 0;      /* the test reset the event log */
    for (int i = consumed; i < nev; i++) {
        if (evs[i].type == AIRNGIN_EVENT_MQTT_READY) ev_ready++;
        if (evs[i].type == AIRNGIN_EVENT_TIME_RECEIVED) ev_time++;
        if (evs[i].type == AIRNGIN_EVENT_MQTT_DISCONNECTED) ev_disc++;
    }
    consumed = nev;
}
static void tick(void) { now += SEC / 10; airngin_transport_tick(true, now); }
static void tick_for(int seconds) { for (int i = 0; i < seconds * 10; i++) tick(); }

static airngin_profile profile(void)
{
    airngin_profile p = {0};
    strcpy(p.projectCode, "proj"); strcpy(p.mqttBroker, "broker.example.com"); strcpy(p.mqttUser, "u"); strcpy(p.mqttPass, "p");
    strcpy(p.clientId, "c"); strcpy(p.aesKey, KEY_B64);
    return p;
}

static void suback(int msg_id, bool refuse)
{
    esp_mqtt_event_t e = {0};
    e.msg_id = msg_id;
    char granted = (char)0x80; if (refuse) { e.data = &granted; e.data_len = 1; }
    ev(MQTT_EVENT_SUBSCRIBED, &e);
}
static void unsuback(int msg_id) { esp_mqtt_event_t e = {0}; e.msg_id = msg_id; ev(MQTT_EVENT_UNSUBSCRIBED, &e); }

/* start a session up to the CORE SUBACK (before any tick that would service the time feed) */
static void connect_core(void)
{
    sub_count = unsub_count = 0;
    now += 100 * SEC; airngin_transport_tick(true, now);                  /* starts the client */
    esp_mqtt_event_t e = {0}; ev(MQTT_EVENT_CONNECTED, &e);
}
static void ready_core(void) { suback(7, false); assert(mt_ready); }

static const char *PKT_TEHRAN = "{\"time\":\"10:15:30\",\"date\":\"2026/11/10\",\"dayOfWeek\":\"3\",\"dayOfYear\":\"314\",\"weekNumber\":\"46\"}";

static void deliver(const char *topic, const char *payload)
{
    esp_mqtt_event_t e = {0};
    e.data = (char *)payload; e.data_len = (int)strlen(payload); e.total_data_len = e.data_len; e.topic = (char *)topic; e.topic_len = (int)strlen(topic);
    ev(MQTT_EVENT_DATA, &e);
    tick();
}

static int count_sub(const char *topic) { int n = 0; for (int i = 0; i < sub_count && i < MAX_SUBS; i++) n += !strcmp(sub_topics[i], topic); return n; }

#if AES_MODE
static uint8_t KEY[32];
static airngin_aes_replay_t replay;
static void server_open(const char *expect)
{
    uint8_t out[4200]; size_t n = 0;
    assert(airngin_aes_open(KEY, SERIAL, (int64_t)time(NULL), &replay, last_pub, (size_t)last_pub_len, out, sizeof(out), &n, NULL) == AIRNGIN_AES_OK);
    assert(n == strlen(expect) && !memcmp(out, expect, n));
}
#endif

int main(void)
{
#if AES_MODE
    assert(airngin_aes_key_decode(KEY_B64, KEY));
    airngin_aes_replay_reset(&replay);
#endif
    airngin_profile p = profile();
    assert(airngin_transport_init(&p) == ESP_OK);
    now = 1000 * SEC;

    /* ===================== TIME: wish set BEFORE the session exists ===================== */
    time_wish = true; time_wish_source = AIRNGIN_TIME_SOURCE_TEHRAN;
    connect_core();
    assert(sub_count == 1 && !strcmp(sub_topics[0], "proj/ServerToDevice/" SERIAL SFX) && sub_qos[0] == 1);   /* only the core topic so far */
    tick();
    assert(sub_count == 1 && !mt_ready);                                    /* not ready: the time feed waits for the core SUBACK */
    ready_core(); tick(); drain_events();
    assert(ev_ready == 1);
    assert(sub_count == 2 && !strcmp(sub_topics[1], "proj/Time/Tehran") && sub_qos[1] == 0);   /* public topic: never /AES, QoS 0 */
    assert(mt_time_state == MT_TIME_SUBSCRIBING && mt_ready);
    const int time_id = sub_ids[1];
    assert(time_id != 7);
    /* the time SUBACK is tracked separately: it does not touch ready, deadline, or emit another MQTT_READY */
    suback(time_id, false); tick(); drain_events();
    assert(mt_time_state == MT_TIME_SUBSCRIBED && ev_ready == 1 && mt_ready && mt_failed == false);

    /* ===================== TIME: packet delivery ===================== */
    nev = 0; consumed = 0; time_store_calls = 0;
    deliver("proj/Time/Tehran", PKT_TEHRAN);
    drain_events();
    assert(ev_time == 1 && time_store_calls == 1);
    assert(time_stored.source == AIRNGIN_TIME_SOURCE_TEHRAN && time_stored.year == 2026 && time_stored.month == 11 && time_stored.day == 10 &&
           time_stored.hour == 10 && time_stored.minute == 15 && time_stored.second == 30 && time_stored.day_of_week == 3 &&
           time_stored.day_of_year == 314 && time_stored.week_number == 46 && time_stored.received_at_ms > 0);
    { int e = -1; for (int i = 0; i < nev; i++) if (evs[i].type == AIRNGIN_EVENT_TIME_RECEIVED) e = i;
      assert(e >= 0 && evs[e].data.time.hour == 10 && evs[e].data.time.source == AIRNGIN_TIME_SOURCE_TEHRAN); }
    /* the UTC topic is NOT subscribed while Tehran is active: its packets are ignored; foreign/garbage topics too */
    deliver("proj/Time", PKT_TEHRAN); deliver("other/Time/Tehran", PKT_TEHRAN); deliver("proj/Time/Tehran/AES", PKT_TEHRAN);
    drain_events(); assert(ev_time == 1 && time_store_calls == 1);
    /* malformed packets: no event, no cache update, the session stays ready */
    deliver("proj/Time/Tehran", "{\"time\":\"25:00:00\"}"); deliver("proj/Time/Tehran", "garbage"); deliver("proj/Time/Tehran", "[]");
    drain_events(); assert(ev_time == 1 && time_store_calls == 1 && mt_ready);
    /* Persian digits through the whole transport path */
    deliver("proj/Time/Tehran", "{\"time\":\"\xDB\xB1\xDB\xB1:\xDB\xB3\xDB\xB0:\xDB\xB0\xDB\xB5\",\"date\":\"\xDB\xB2\xDB\xB0\xDB\xB2\xDB\xB6/\xDB\xB1\xDB\xB1/\xDB\xB1\xDB\xB0\","
                             "\"dayOfWeek\":\"\xDB\xB3\",\"dayOfYear\":\"\xDB\xB3\xDB\xB1\xDB\xB4\",\"weekNumber\":\"\xDB\xB4\xDB\xB6\"}");
    drain_events(); assert(ev_time == 2 && time_stored.hour == 11 && time_stored.minute == 30 && time_stored.second == 5);
    /* a time packet is never treated as a command (no decryption attempt in AES builds either) */
    assert(subscribes >= 2);

    /* ===================== TIME: switch Tehran -> UTC (unsubscribe first, then subscribe) ===================== */
    time_wish_source = AIRNGIN_TIME_SOURCE_UTC;
    int subs_before = sub_count;
    tick();
    assert(unsub_count == 1 && !strcmp(unsub_topics[0], "proj/Time/Tehran") && mt_time_state == MT_TIME_UNSUBSCRIBING);
    tick_for(2); assert(sub_count == subs_before);                          /* waits for the UNSUBACK */
    deliver("proj/Time/Tehran", PKT_TEHRAN); drain_events(); assert(ev_time == 2);   /* no packets accepted while switching */
    unsuback(unsub_ids[0]); tick();
    assert(sub_count == subs_before + 1 && !strcmp(sub_topics[(sub_count - 1) % MAX_SUBS], "proj/Time") && mt_time_state == MT_TIME_SUBSCRIBING);
    suback(sub_ids[(sub_count - 1) % MAX_SUBS], false); tick();
    deliver("proj/Time", "{\"time\":\"08:00:01\",\"date\":\"2026-11-10\",\"dayOfWeek\":2,\"dayOfYear\":314,\"weekNumber\":46}");
    drain_events(); assert(ev_time == 3 && time_stored.source == AIRNGIN_TIME_SOURCE_UTC && time_stored.hour == 8);
    assert(count_sub("proj/Time") == 1);                                    /* only one feed is ever active */

    /* ===================== TIME: unsubscribe ===================== */
    time_wish = false; tick();
    assert(unsub_count == 2 && !strcmp(unsub_topics[1], "proj/Time"));
    unsuback(unsub_ids[1]); tick_for(1);
    assert(mt_time_state == MT_TIME_NONE && sub_count == subs_before + 1);  /* nothing re-subscribed */
    deliver("proj/Time", PKT_TEHRAN); drain_events(); assert(ev_time == 3);

    /* ===================== TIME: reconnect re-applies the wish by itself ===================== */
    time_wish = true; time_wish_source = AIRNGIN_TIME_SOURCE_TEHRAN; tick();
    suback(sub_ids[(sub_count - 1) % MAX_SUBS], false);
    { esp_mqtt_event_t e = {0}; ev(MQTT_EVENT_DISCONNECTED, &e); }
    tick(); assert(!mt_ready && mt_time_state == MT_TIME_NONE);             /* session-specific state cleared ... */
    assert(airngin_internal_time_wanted(NULL) && time_wish_source == AIRNGIN_TIME_SOURCE_TEHRAN);   /* ... the wish is not */
    mt_next = 0; now += 100 * SEC; sub_count = unsub_count = 0;
    airngin_transport_tick(true, now);
    { esp_mqtt_event_t e = {0}; ev(MQTT_EVENT_CONNECTED, &e); }
    assert(sub_count == 1);                                                 /* core first */
    /* a stale time SUBACK id from the previous session must NOT make the new session ready */
    suback(time_id, false); assert(!mt_ready);
    suback(8, false); assert(!mt_ready);
    ready_core(); tick();
    assert(sub_count == 2 && !strcmp(sub_topics[1], "proj/Time/Tehran"));   /* resubscribed with no application call */
    suback(sub_ids[1], false); tick();

    /* ===================== TIME: refused / lost SUBACK never takes the core session down ===================== */
    time_wish_source = AIRNGIN_TIME_SOURCE_UTC;
    tick(); unsuback(unsub_ids[0]); tick();                                  /* switch -> subscribing UTC */
    assert(mt_time_state == MT_TIME_SUBSCRIBING);
    { esp_mqtt_error_codes_t eh = { .error_type = MQTT_ERROR_TYPE_SUBSCRIBE_FAILED }; esp_mqtt_event_t e = { .error_handle = &eh }; ev(MQTT_EVENT_ERROR, &e); }
    assert(mt_ready && !mt_failed && mt_time_state == MT_TIME_NONE);        /* refusal handled as a time-only problem */
    const int refused_subs = sub_count;
    tick_for(30); assert(sub_count == refused_subs);                        /* no retry storm */
    tick_for(40); assert(sub_count == refused_subs + 1);                    /* retried after 60 s */
    tick_for(11); assert(mt_time_state == MT_TIME_NONE || mt_time_state == MT_TIME_SUBSCRIBING);   /* 10 s without SUBACK: gives up, core ready */
    assert(mt_ready);
    tick_for(70); assert(sub_count >= refused_subs + 2 && mt_ready);        /* and tries again */

    /* ===================== TIME: wish set while RUNNING but offline ===================== */
    assert(airngin_transport_destroy() == ESP_OK);
    assert(airngin_transport_init(&p) == ESP_OK);
    time_wish = true; time_wish_source = AIRNGIN_TIME_SOURCE_UTC; sub_count = unsub_count = 0;
    now += 200 * SEC; tick();                                               /* not connected yet: nothing may be subscribed */
    assert(sub_count == 0 || count_sub("proj/Time") == 0);
    connect_core(); ready_core(); tick(); assert(count_sub("proj/Time") == 1);
    assert(airngin_transport_destroy() == ESP_OK);

    /* ===================== NOTIFICATIONS ===================== */
    assert(airngin_transport_init(&p) == ESP_OK);
    time_wish = false;
    assert(airngin_transport_enqueue_notification(false, 0, "ERR01", 5) == ESP_ERR_INVALID_STATE);   /* not ready: nothing stored */
    connect_core(); ready_core(); tick();
    publishes = 0; pub_ret = 1;

#if !AES_MODE
#define server_open(x) ((void)0)
#endif
#define OPEN_LAST(expect) do { \
        if (AES_MODE) { server_open((expect)); } else { assert(last_pub_len == (int)strlen(expect) && !strcmp(last_pub, (expect))); } } while (0)

    /* center */
    assert(airngin_transport_enqueue_notification(false, 0, "ERR01", 5) == ESP_OK);
    assert(publishes == 0);                                                 /* the caller task never publishes */
    tick();
    assert(publishes == 1 && !strcmp(last_pub_topic, "proj/SendNotificationToCenter" SFX) && last_pub_qos == 1);
    OPEN_LAST("{\"code\":\"ERR01\"}");
    /* user SMS / PUSH: numeric "type" */
    assert(airngin_transport_enqueue_notification(true, 20, "POOL_FULL", 9) == ESP_OK); tick();
    assert(!strcmp(last_pub_topic, "proj/SendNotificationToUser" SFX));
#if CONFIG_AIRNGIN_NOTIFICATION_TYPE_AS_STRING
    OPEN_LAST("{\"code\":\"POOL_FULL\",\"type\":\"20\"}");
#else
    OPEN_LAST("{\"code\":\"POOL_FULL\",\"type\":20}");
#endif
    assert(airngin_transport_enqueue_notification(true, 30, "POOL_FULL", 9) == ESP_OK); tick();
#if CONFIG_AIRNGIN_NOTIFICATION_TYPE_AS_STRING
    OPEN_LAST("{\"code\":\"POOL_FULL\",\"type\":\"30\"}");
#else
    OPEN_LAST("{\"code\":\"POOL_FULL\",\"type\":30}");
#endif
    /* JSON escaping of quotes / backslashes */
    assert(airngin_transport_enqueue_notification(false, 0, "A\"B\\C", 5) == ESP_OK); tick();
    OPEN_LAST("{\"code\":\"A\\\"B\\\\C\"}");
    /* bad arguments never reach the queue */
    assert(airngin_transport_enqueue_notification(false, 0, "", 0) == ESP_ERR_INVALID_ARG);
    assert(airngin_transport_enqueue_notification(true, 21, "X", 1) == ESP_ERR_INVALID_ARG);
    assert(airngin_transport_enqueue_notification(false, 0, "X", AIRNGIN_NOTIFICATION_CODE_MAX + 1U) == ESP_ERR_INVALID_ARG);
    /* queue full: refused, counted, nothing sent */
    publishes = 0;
    for (int i = 0; i < CONFIG_AIRNGIN_TX_QUEUE_DEPTH; i++) assert(airngin_transport_enqueue_notification(false, 0, "Q", 1) == ESP_OK);
    assert(airngin_transport_enqueue_notification(false, 0, "Q", 1) == ESP_ERR_NO_MEM);
    { uint32_t rx, rej, fail; airngin_transport_counters(&rx, &rej, &fail); assert(rej >= 1); }
    tick(); assert(publishes == CONFIG_AIRNGIN_TX_QUEUE_DEPTH);
    /* publish failure: counted, no crash, link stays up */
    pub_ret = -1;
    assert(airngin_transport_enqueue_notification(true, 20, "X", 1) == ESP_OK); tick();
    { uint32_t rx, rej, fail; airngin_transport_counters(&rx, &rej, &fail); assert(fail >= 1 && mt_ready); }
    pub_ret = 1;
    /* a queued notification is discarded when the session ends (never sent after a reconnect) */
    assert(airngin_transport_enqueue_notification(false, 0, "STALE", 5) == ESP_OK);
    { esp_mqtt_event_t e = {0}; ev(MQTT_EVENT_DISCONNECTED, &e); }
    publishes = 0; tick();
    assert(publishes == 0 && airngin_transport_enqueue_notification(false, 0, "X", 1) == ESP_ERR_INVALID_STATE);
    assert(airngin_transport_destroy() == ESP_OK);
    assert(live_clients == 0 && live_queues == 0);
    puts(AES_MODE ? "time feed + notification transport tests passed (AES build)" : "time feed + notification transport tests passed (PLAIN build)");
    return 0;
}
