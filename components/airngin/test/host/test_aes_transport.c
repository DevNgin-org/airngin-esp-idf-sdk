/* The REAL airngin_mqtt.c + airngin_protocol.c (+ crypto in AES builds) against host stubs of ESP-MQTT / FreeRTOS queues.
 * Compiled twice - PLAIN (CONFIG_AIRNGIN_USE_AES=0) and AES (=1) - so each protocol mode is proven end to end:
 * topics, inbound command path, command response, public report, rejection of bad input, key wiping. */
#include "mqtt_harness.h"
#if CONFIG_AIRNGIN_USE_AES
#include "airngin_crypto.h"
#endif

#include "../../airngin_mqtt.c"

#define SERIAL "VTRA0000000001"
#define KEY_B64 "AAECAwQFBgcICQoLDA0ODxAREhMUFRYXGBkaGxwdHh8="
#define KEY2_B64 "AQECAwQFBgcICQoLDA0ODxAREhMUFRYXGBkaGxwdHh8="
#define COMMAND "{\"data\":\"{\\\"key\\\":\\\"output\\\",\\\"value\\\":\\\"on\\\"}\",\"deviceSerial\":\"" SERIAL "\"}"
#define RESPONSE "[{\"key\":\"output\",\"value\":\"on\"}]"          /* the logical message, identical in both modes */
#if CONFIG_AIRNGIN_USE_AES
#define AES_MODE 1
#else
#define AES_MODE 0
#endif

#if AES_MODE
#define EXPECT_PUB "proj/DeviceToServer/AES"
#define EXPECT_SUB "proj/ServerToDevice/" SERIAL "/AES"
#else
#define EXPECT_PUB "proj/DeviceToServer"
#define EXPECT_SUB "proj/ServerToDevice/" SERIAL
#endif

static esp_mqtt_client_handle_t cli(void) { return mt_client; }
static void ev(int id, esp_mqtt_event_t *e) { e->event_id = id; cli()->handler(NULL, "mqtt", id, e); }

static airngin_profile profile(const char *key)
{
    airngin_profile p = {0};
    strcpy(p.projectCode, "proj"); strcpy(p.mqttBroker, "broker.example.com");
    strcpy(p.mqttUser, "u"); strcpy(p.mqttPass, "p"); strcpy(p.clientId, "c");
    strncpy(p.aesKey, key, sizeof(p.aesKey) - 1);
    return p;
}

static void bring_online(const char *key)
{
    airngin_profile p = profile(key);
    assert(airngin_transport_init(&p) == ESP_OK);
    now_us += 100000000; assert(airngin_transport_tick(true, now_us) == 0);
    esp_mqtt_event_t e = {0}; ev(MQTT_EVENT_CONNECTED, &e);
    e.msg_id = 7; ev(MQTT_EVENT_SUBSCRIBED, &e);
    assert(mt_ready);
    now_us += 100; airngin_transport_tick(true, now_us);
}

/* deliver `payload` on the subscribed topic and let the owner tick dispatch it */
static void deliver(const char *payload, size_t n)
{
    esp_mqtt_event_t e = {0};
    e.data = (char *)payload; e.data_len = (int)n; e.total_data_len = (int)n; e.current_data_offset = 0;
    e.topic = mt_in; e.topic_len = (int)strlen(mt_in);
    ev(MQTT_EVENT_DATA, &e);
    now_us += 100; airngin_transport_tick(true, now_us);
}

#if AES_MODE
static uint8_t KEY[32];
static char sealed[8192];
/* what the SERVER does: seal a logical message with the device key */
static size_t server_seal(const char *key_b64, const char *logical, int64_t ts)
{
    uint8_t k[32], nonce[12]; size_t n = 0;
    assert(airngin_aes_key_decode(key_b64, k));
    for (int i = 0; i < 12; i++) nonce[i] = (uint8_t)(rand() >> 5);
    assert(airngin_aes_seal(k, SERIAL, ts, nonce, (const uint8_t *)logical, strlen(logical), sealed, sizeof(sealed), &n) == AIRNGIN_AES_OK);
    return n;
}
/* what the SERVER does: open the device's last publish */
static void server_open_last(const char *expect_plain)
{
    airngin_aes_replay_t r; airngin_aes_replay_reset(&r);
    uint8_t out[4200]; size_t n = 0;
    assert(airngin_aes_open(KEY, SERIAL, (int64_t)time(NULL), &r, last_pub, (size_t)last_pub_len, out, sizeof(out), &n, NULL) == AIRNGIN_AES_OK);
    assert(n == strlen(expect_plain) && !memcmp(out, expect_plain, n));
}
#endif

int main(void)
{
    srand(12345);
#if AES_MODE
    assert(airngin_aes_key_decode(KEY_B64, KEY));
#endif
    unsigned live_before;

    /* ---- topics ------------------------------------------------------------------------------------------------- */
    bring_online(KEY_B64);
    assert(!strcmp(mt_out, EXPECT_PUB) && !strcmp(mt_in, EXPECT_SUB));
    assert(subscribes == 1 && !strcmp(last_sub_topic, EXPECT_SUB));                    /* subscribes ONLY the mode's personal topic */

    /* ---- inbound command -> handler -> response -------------------------------------------------------------- */
    handler_calls = 0; publishes = 0;
#if AES_MODE
    size_t n = server_seal(KEY_B64, COMMAND, (int64_t)time(NULL));
    deliver(sealed, n);
#else
    deliver(COMMAND, strlen(COMMAND));
#endif
    assert(handler_calls == 1 && !strcmp(handler_key, "output") && !strcmp(handler_value, "on"));
    assert(publishes == 1 && !strcmp(last_pub_topic, EXPECT_PUB));
#if AES_MODE
    assert(strncmp(last_pub, "{\"nonce\"", 8) == 0 && !strstr(last_pub, "output"));    /* no plaintext leaks into the AES publish */
    server_open_last(RESPONSE);                                                          /* decrypts to the PLAIN message */
    const char first_nonce[17] = { last_pub[10], last_pub[11], last_pub[12], last_pub[13], last_pub[14], last_pub[15], last_pub[16], last_pub[17],
                                   last_pub[18], last_pub[19], last_pub[20], last_pub[21], last_pub[22], last_pub[23], last_pub[24], last_pub[25] };
#else
    assert(last_pub_len == (int)strlen(RESPONSE) && !strcmp(last_pub, RESPONSE));       /* PLAIN: byte for byte the original message */
#endif

    /* ---- public report through the TX queue ------------------------------------------------------------------ */
    publishes = 0;
    assert(airngin_transport_enqueue_publish("output", 6, "on", 2) == ESP_OK);
    now_us += 100; airngin_transport_tick(true, now_us);
    assert(publishes == 1 && !strcmp(last_pub_topic, EXPECT_PUB));
#if AES_MODE
    server_open_last(RESPONSE);
    assert(memcmp(first_nonce, last_pub + 10, 16) != 0);                                  /* a fresh nonce for every message */
#else
    assert(!strcmp(last_pub, RESPONSE));
#endif

    /* ---- handler produces no response: nothing is published ------------------------------------------------- */
    handler_replies = false; publishes = 0; handler_calls = 0;
#if AES_MODE
    n = server_seal(KEY_B64, COMMAND, (int64_t)time(NULL)); deliver(sealed, n);
#else
    deliver(COMMAND, strlen(COMMAND));
#endif
    assert(handler_calls == 1 && publishes == 0);
    handler_replies = true;

#if AES_MODE
    /* ---- AES rejections: handler never runs, nothing is published, the process does not crash -------------------- */
    {
        int64_t now = (int64_t)time(NULL);
        unsigned rej0 = mt_aes_rejected;
        handler_calls = 0; publishes = 0;

        n = server_seal(KEY_B64, COMMAND, now); char good[8192]; memcpy(good, sealed, n + 1);
        char bad[8192];
        memcpy(bad, good, n + 1); char *p = strstr(bad, "\"ciphertext\":\"") + 14; *p = (*p == 'A') ? 'B' : 'A'; deliver(bad, n);     /* tampered ciphertext */
        memcpy(bad, good, n + 1); p = strstr(bad, "\"tag\":\"") + 7; *p = (*p == 'A') ? 'B' : 'A'; deliver(bad, n);                     /* tampered tag */
        memcpy(bad, good, n + 1); p = strstr(bad, "\"nonce\":\"") + 9; *p = (*p == 'A') ? 'B' : 'A'; deliver(bad, n);                   /* tampered nonce */
        n = server_seal(KEY2_B64, COMMAND, now); deliver(sealed, n);                                                                      /* wrong key */
        n = server_seal(KEY_B64, COMMAND, now - 3600); deliver(sealed, n);                                                                /* stale */
        n = server_seal(KEY_B64, COMMAND, now + 3600); deliver(sealed, n);                                                                /* future */
        deliver(COMMAND, strlen(COMMAND));                                                                                                /* PLAINTEXT on the AES topic: no fallback */
        deliver("not json", 8);
        deliver("{\"nonce\":\"x\"}", 13);
        n = server_seal(KEY_B64, "[{\"key\":\"output\"}]", now); deliver(sealed, n);                                                      /* authentic but not an AirNgin command */
        assert(handler_calls == 0 && publishes == 0);
        assert(mt_aes_rejected >= rej0 + 9);
        assert(mt_ready);                                                                                                                 /* link stays up */

        deliver(good, strlen(good));                                                                                                       /* the genuine one still works */
        assert(handler_calls == 1 && publishes == 1);
        deliver(good, strlen(good));                                                                                                       /* REPLAY of the genuine one */
        assert(handler_calls == 1 && publishes == 1);

        /* clock not trusted: no envelope timestamp exists, so nothing is sealed and nothing is opened.
         * (a) the owner ends the session when the clock stops being trusted (existing behaviour) ... */
        clock_ok = false; handler_calls = 0; publishes = 0;
        n = server_seal(KEY_B64, COMMAND, now);
        { esp_mqtt_event_t de = {0}; de.data = sealed; de.data_len = (int)n; de.total_data_len = (int)n; de.topic = mt_in; de.topic_len = (int)strlen(mt_in);
          ev(MQTT_EVENT_DATA, &de); }                                                      /* arrives just before the tick notices */
        now_us += 100; airngin_transport_tick(true, now_us);
        assert(handler_calls == 0 && publishes == 0 && !mt_ready);
        /* (b) ... and even if the clock drops between the ready check and the publish, nothing is sent in plaintext */
        assert(mt_publish_payload(mt_out, RESPONSE, strlen(RESPONSE)) == -1 && publishes == 0);
        clock_ok = true;
        assert(airngin_transport_destroy() == ESP_OK);
        bring_online(KEY_B64);

        /* oversize logical message: refused at seal time (nothing published) */
        /* (responses are limited by AIRNGIN_COMMAND_VALUE_MAX, so the limit is exercised in test_crypto.c) */
    }

    /* ---- credential replacement installs a NEW key and a fresh replay window ---------------------------------------- */
    {
        int64_t now = (int64_t)time(NULL);
        n = server_seal(KEY_B64, COMMAND, now); char old_env[8192]; memcpy(old_env, sealed, n + 1);
        airngin_profile p2 = profile(KEY2_B64);
        assert(airngin_transport_replace_credentials(&p2, now_us) == ESP_OK);
        now_us += 100000000; airngin_transport_tick(true, now_us);
        esp_mqtt_event_t e = {0}; ev(MQTT_EVENT_CONNECTED, &e); e.msg_id = 7; ev(MQTT_EVENT_SUBSCRIBED, &e);
        handler_calls = 0;
        deliver(old_env, strlen(old_env)); assert(handler_calls == 0);                      /* sealed with the old key */
        n = server_seal(KEY2_B64, COMMAND, now); deliver(sealed, n); assert(handler_calls == 1);
        airngin_profile bad = profile("not-a-valid-key");
        assert(airngin_transport_replace_credentials(&bad, now_us) == ESP_ERR_INVALID_ARG); /* AES build: no key, no client */
        uint8_t zero[32] = {0}; assert(!memcmp(mt_aes_key, zero, 32));                      /* and the key slot is wiped */
    }
    /* init with an invalid / missing key: no client, no leak */
    assert(airngin_transport_destroy() == ESP_OK);
    { airngin_profile p = profile(""); assert(airngin_transport_init(&p) == ESP_ERR_INVALID_ARG); assert(live_clients == 0); }
    { airngin_profile p = profile("AAECAwQFBgcICQoLDA0ODxAREhMUFRYXGBkaGxwdHh8"); assert(airngin_transport_init(&p) == ESP_ERR_INVALID_ARG); }
    assert(airngin_transport_destroy() == ESP_OK);
    bring_online(KEY_B64);
    assert(airngin_transport_destroy() == ESP_OK);
    { uint8_t zero[32] = {0}; assert(!memcmp(mt_aes_key, zero, 32)); }                      /* wiped on destroy */
#else
    /* ---- PLAIN: an AES envelope is not a command; the key field is ignored --------------------------------------- */
    handler_calls = 0;
    const char *env = "{\"nonce\":\"oaKjpKWmp6ipqqus\",\"ciphertext\":\"fZSlBJEsHFWsEccEJLe4UU61XE4bMDGl2L1YPkZlOg==\",\"tag\":\"pfsuFCeiKG+XyG0viatnBA==\",\"version\":\"1.0\",\"timestamp\":1800000000}";
    deliver(env, strlen(env));
    assert(handler_calls == 0);
    assert(airngin_transport_destroy() == ESP_OK);
    { airngin_profile p = profile(""); assert(airngin_transport_init(&p) == ESP_OK); }      /* PLAIN needs no key */
    assert(airngin_transport_destroy() == ESP_OK);
#endif
    assert(live_clients == 0 && live_queues == 0);
    (void)live_before;
    puts(AES_MODE ? "transport tests passed (AES build)" : "transport tests passed (PLAIN build)");
    return 0;
}
