/* Exercises the REAL lifecycle state machine in airngin.c against a scripted runtime mock. */
#include "airngin.h"
#include "mock_runtime.h"
#include "sdkconfig.h"
#include <assert.h>
#include <stdio.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

static int ev_count[32];
static const airngin_cloud_credentials_t *call_in_started;      /* set to exercise airngin_external_set_cloud_credentials() while STARTING */
static esp_err_t result_in_started = ESP_FAIL;
static airngin_event_t ev_last;
static airngin_state_t state_at_started = (airngin_state_t)-1;
static int release_at_started = -1;

static void on_event(const airngin_event_data_t *event, void *ctx)
{
    (void)ctx;
    const airngin_event_t e = event->type;
    ev_count[e]++;
    ev_last = e;
    if (e == AIRNGIN_EVENT_STARTED && call_in_started) {
        result_in_started = airngin_external_set_cloud_credentials(call_in_started);
    }
    if (e == AIRNGIN_EVENT_STARTED) {
        state_at_started = airngin_get_state();
        release_at_started = mock_release_calls;
    }
}

static void fresh(void)
{
    mock_reset();
    memset(ev_count, 0, sizeof(ev_count));
    state_at_started = (airngin_state_t)-1;
    release_at_started = -1;
}

static void init_ok(void)
{
    airngin_config_t c = AIRNGIN_CONFIG_DEFAULT();
    c.event_handler = on_event;
    assert(airngin_init(&c) == ESP_OK);
}

static void to_running(void) { init_ok(); assert(airngin_start() == ESP_OK); assert(airngin_get_state() == AIRNGIN_STATE_RUNNING); }
static void to_uninit(void) { assert(airngin_stop() == ESP_OK); assert(airngin_deinit() == ESP_OK); assert(airngin_get_state() == AIRNGIN_STATE_UNINITIALIZED); }

static int callback_publish_result;
static esp_err_t publish_from_callback(const airngin_command_t *c, airngin_command_result_t *r, void *ctx)
{
    (void)c; (void)r; (void)ctx;
    callback_publish_result = airngin_publish("k", "v");
    return ESP_OK;
}

static int reentrant_stop_result;
static int hook_reenter(void) { reentrant_stop_result = airngin_stop(); return 0; }

int main(void)
{
    /* config versioning */
    fresh();
    airngin_config_t c = AIRNGIN_CONFIG_DEFAULT();
    assert(c.struct_size == sizeof(c) && c.api_version == AIRNGIN_API_VERSION);
    c.struct_size = 8; assert(airngin_init(&c) == ESP_ERR_INVALID_SIZE);
    c = AIRNGIN_CONFIG_DEFAULT(); c.api_version = 0; assert(airngin_init(&c) == ESP_ERR_NOT_SUPPORTED);
    c.api_version = AIRNGIN_API_VERSION + 1; assert(airngin_init(&c) == ESP_ERR_NOT_SUPPORTED);
    c = AIRNGIN_CONFIG_DEFAULT(); c.serial = "ABCD0000000001"; assert(airngin_init(&c) == ESP_ERR_INVALID_ARG);
    assert(airngin_get_state() == AIRNGIN_STATE_UNINITIALIZED);
    assert(airngin_init(NULL) == ESP_OK);            /* Kconfig defaults */
    assert(airngin_init(NULL) == ESP_ERR_INVALID_STATE); /* init twice */
    assert(airngin_deinit() == ESP_OK);

    /* init -> start -> STARTED before owner release, state STARTING inside STARTED */
    fresh(); init_ok();
    assert(airngin_stop() == ESP_ERR_INVALID_STATE);          /* stop before start */
    assert(airngin_start() == ESP_OK);
    assert(state_at_started == AIRNGIN_STATE_STARTING && release_at_started == 0);
    assert(mock_release_calls == 1 && airngin_get_state() == AIRNGIN_STATE_RUNNING);
    assert(airngin_start() == ESP_ERR_INVALID_STATE);         /* start twice */
    assert(airngin_deinit() == ESP_ERR_INVALID_STATE);        /* deinit while running */
    assert(airngin_stop() == ESP_OK && airngin_get_state() == AIRNGIN_STATE_INITIALIZED);
    assert(ev_count[AIRNGIN_EVENT_STOPPED] == 1);
    assert(airngin_stop() == ESP_ERR_INVALID_STATE);          /* stop twice */
    /* start -> stop -> start */
    assert(airngin_start() == ESP_OK && airngin_stop() == ESP_OK);
    assert(ev_count[AIRNGIN_EVENT_STARTED] == 2 && ev_count[AIRNGIN_EVENT_STOPPED] == 2);
    assert(airngin_deinit() == ESP_OK);
    /* start -> stop -> deinit -> init -> start */
    fresh(); to_running(); to_uninit(); init_ok(); assert(airngin_start() == ESP_OK); to_uninit();

    /* start failure -> INITIALIZED, no STARTED, retry works */
    fresh(); init_ok();
    mock_start_result = ESP_ERR_NO_MEM;
    assert(airngin_start() == ESP_ERR_NO_MEM);
    assert(airngin_get_state() == AIRNGIN_STATE_INITIALIZED);
    assert(ev_count[AIRNGIN_EVENT_STARTED] == 0 && mock_release_calls == 0);
    mock_start_result = ESP_OK;
    assert(airngin_start() == ESP_OK); to_uninit();

    /* stop timeout: stays STOPPING, no STOPPED, not bricked; retry finalizes */
    fresh(); to_running();
    mock_stop_results[0] = ESP_ERR_TIMEOUT;
    assert(airngin_stop() == ESP_ERR_TIMEOUT);
    assert(airngin_get_state() == AIRNGIN_STATE_STOPPING);
    assert(ev_count[AIRNGIN_EVENT_STOPPED] == 0);
    assert(airngin_start() == ESP_ERR_INVALID_STATE);         /* start while STOPPING */
    assert(airngin_deinit() == ESP_ERR_INVALID_STATE);        /* deinit while STOPPING */
    assert(airngin_stop() == ESP_OK);                          /* retry */
    assert(airngin_get_state() == AIRNGIN_STATE_INITIALIZED && ev_count[AIRNGIN_EVENT_STOPPED] == 1);
    assert(airngin_start() == ESP_OK); to_uninit();           /* fully usable again */

    /* cleanup failure behaves like a timeout and is retryable repeatedly */
    fresh(); to_running();
    mock_stop_results[0] = ESP_FAIL; mock_stop_results[1] = ESP_FAIL;
    assert(airngin_stop() == ESP_FAIL && airngin_get_state() == AIRNGIN_STATE_STOPPING);
    assert(airngin_stop() == ESP_FAIL && airngin_get_state() == AIRNGIN_STATE_STOPPING);
    assert(ev_count[AIRNGIN_EVENT_STOPPED] == 0);
    assert(airngin_stop() == ESP_OK && airngin_get_state() == AIRNGIN_STATE_INITIALIZED);
    assert(airngin_deinit() == ESP_OK);

    /* stop / deinit from the owner task are rejected without side effects */
    fresh(); to_running();
    mock_in_owner = true;
    assert(airngin_stop() == ESP_ERR_INVALID_STATE);
    assert(airngin_deinit() == ESP_ERR_INVALID_STATE);
    assert(mock_stop_calls == 0 && airngin_get_state() == AIRNGIN_STATE_RUNNING);
    assert(airngin_get_state() == AIRNGIN_STATE_RUNNING);     /* get_state is allowed */
    mock_in_owner = false;
    to_uninit();

    /* a concurrent/re-entrant stop while one is in progress is refused */
    fresh(); to_running();
    mock_stop_hook = hook_reenter; reentrant_stop_result = 0;
    assert(airngin_stop() == ESP_OK);
    assert(reentrant_stop_result == ESP_ERR_INVALID_STATE);
    assert(airngin_deinit() == ESP_OK);

    /* command result helpers */
    airngin_command_result_t r; memset(&r, 0, sizeof(r));
    char big[AIRNGIN_COMMAND_VALUE_MAX + 2]; memset(big, 'x', sizeof(big)); big[sizeof(big) - 1] = 0;
    assert(airngin_command_result_set(&r, "ok") == ESP_OK && r.has_value && !strcmp(r.value, "ok"));
    assert(airngin_command_result_set(&r, big) == ESP_ERR_INVALID_SIZE && !strcmp(r.value, "ok"));
    assert(airngin_command_result_set(NULL, "x") == ESP_ERR_INVALID_ARG);
    assert(airngin_command_result_set_key(&r, "") == ESP_ERR_INVALID_SIZE && !r.has_key);
    assert(airngin_command_result_set_key(&r, "k") == ESP_OK && r.has_key);

    /* ---- publish / report -------------------------------------------------------------- */
    fresh();
    assert(airngin_publish("k", "v") == ESP_ERR_INVALID_STATE);               /* not initialized */
    init_ok();
    assert(airngin_publish("k", "v") == ESP_ERR_INVALID_STATE);               /* initialized, not running */
    assert(mock_publish_calls == 0);
    assert(airngin_start() == ESP_OK);
    assert(airngin_publish(NULL, "v") == ESP_ERR_INVALID_ARG && airngin_publish("k", NULL) == ESP_ERR_INVALID_ARG);
    assert(airngin_publish("", "v") == ESP_ERR_INVALID_SIZE);                  /* empty key */
    char k65[66], v513[AIRNGIN_COMMAND_VALUE_MAX + 2];
    memset(k65, 'k', 65); k65[65] = 0; memset(v513, 'v', 513); v513[513] = 0;
    assert(airngin_publish(k65, "v") == ESP_ERR_INVALID_SIZE);                 /* key > 64 */
    assert(airngin_publish("k", v513) == ESP_ERR_INVALID_SIZE);                /* value > 512 */
    assert(airngin_publish("\xff", "v") == ESP_ERR_INVALID_ARG);               /* invalid UTF-8 key */
    assert(airngin_publish("k", "\xc0\x80") == ESP_ERR_INVALID_ARG);          /* overlong value */
    assert(airngin_publish("k", "\xed\xa0\x80") == ESP_ERR_INVALID_ARG);      /* surrogate */
    assert(mock_publish_calls == 0);                                          /* rejected before any queueing */
    char k64[65], v512[AIRNGIN_COMMAND_VALUE_MAX + 1];
    memset(k64, 'k', 64); k64[64] = 0; memset(v512, 'v', 512); v512[512] = 0;
    assert(airngin_publish(k64, v512) == ESP_OK && mock_publish_calls == 1);   /* exact maxima */
    assert(airngin_publish("k", "") == ESP_OK);                                /* empty value is legal */
    assert(airngin_publish("caf\xc3\xa9", "\xe2\x82\xac") == ESP_OK);          /* valid UTF-8 */
    mock_publish_result = ESP_ERR_INVALID_STATE;                               /* running but MQTT not ready */
    assert(airngin_publish("k", "v") == ESP_ERR_INVALID_STATE);
    mock_publish_result = ESP_ERR_NO_MEM;                                      /* queue full */
    assert(airngin_publish("k", "v") == ESP_ERR_NO_MEM);
    mock_publish_result = ESP_OK; mock_publish_calls = 0;
    assert(airngin_report("output", "on") == ESP_OK && mock_publish_calls == 1);   /* report == publish today */
    assert(!strcmp(mock_last_key, "output") && !strcmp(mock_last_value, "on"));
    mock_stop_results[0] = ESP_ERR_TIMEOUT;
    assert(airngin_stop() == ESP_ERR_TIMEOUT);                                 /* STOPPING */
    mock_publish_calls = 0;
    assert(airngin_publish("k", "v") == ESP_ERR_INVALID_STATE && mock_publish_calls == 0);
    assert(airngin_stop() == ESP_OK && airngin_deinit() == ESP_OK);

    /* publish from inside the command callback (owner task) only enqueues: allowed */
    fresh();
    {
        airngin_config_t pc = AIRNGIN_CONFIG_DEFAULT();
        pc.command_handler = publish_from_callback;
        assert(airngin_init(&pc) == ESP_OK && airngin_start() == ESP_OK);
        mock_in_owner = true;
        airngin_command_t cmd = { .key = "k", .value = "v" };
        airngin_command_result_t res;
        callback_publish_result = -1;
        assert(airngin_internal_dispatch(&cmd, &res) == ESP_OK);
        assert(callback_publish_result == ESP_OK && mock_publish_calls == 1);
        assert(airngin_request_provisioning() == ESP_OK);                      /* also allowed from the owner */
        mock_in_owner = false;
        to_uninit();
    }

    /* ---- status ---------------------------------------------------------------------------- */
    fresh();
    airngin_status_t st = AIRNGIN_STATUS_INIT;
    assert(airngin_get_status(NULL) == ESP_ERR_INVALID_ARG);
    airngin_status_t bad = {0};
    assert(airngin_get_status(&bad) == ESP_ERR_INVALID_SIZE);
    assert(airngin_get_status(&st) == ESP_OK && st.lifecycle == AIRNGIN_STATE_UNINITIALIZED && !st.ready);
    assert(!st.network_connected && !st.mqtt_connected && !st.mqtt_ready && !st.credentials_available && !airngin_is_ready());
    init_ok();
    assert(airngin_get_status(&st) == ESP_OK && st.lifecycle == AIRNGIN_STATE_INITIALIZED && !st.ready);
    assert(airngin_start() == ESP_OK);
    mock_status = (airngin_runtime_status_t){ .network_connected = true, .credentials_available = true, .clock_trusted = true };
    assert(airngin_get_status(&st) == ESP_OK && st.lifecycle == AIRNGIN_STATE_RUNNING);
    assert(st.network_connected && st.credentials_available && st.clock_trusted && !st.mqtt_connected && !st.ready);
    mock_status.mqtt_connected = true;                                         /* connected, SUBACK pending */
    assert(airngin_get_status(&st) == ESP_OK && st.mqtt_connected && !st.mqtt_ready && !st.ready && !airngin_is_ready());
    mock_status.mqtt_ready = true;                                             /* SUBACK received */
    assert(airngin_get_status(&st) == ESP_OK && st.mqtt_ready && st.ready && airngin_is_ready());
    mock_status.clock_trusted = false;                                         /* each ingredient is required */
    assert(!airngin_is_ready()); mock_status.clock_trusted = true;
    mock_status.network_connected = false;
    assert(!airngin_is_ready()); mock_status.network_connected = true;
    mock_status.mqtt_connected = false;                                        /* disconnect clears ready */
    assert(airngin_get_status(&st) == ESP_OK && !st.mqtt_ready && !st.ready);
    mock_status.mqtt_connected = mock_status.mqtt_ready = true;
    mock_status.rx_dropped = 3; mock_status.tx_rejected = 4; mock_status.tx_failed = 5;
    assert(airngin_get_status(&st) == ESP_OK && st.rx_dropped == 3 && st.tx_rejected == 4 && st.tx_failed == 5);
    mock_stop_results[0] = ESP_ERR_TIMEOUT;
    assert(airngin_stop() == ESP_ERR_TIMEOUT);                                 /* during STOPPING */
    assert(airngin_get_status(&st) == ESP_OK && st.lifecycle == AIRNGIN_STATE_STOPPING && !st.ready);
    assert(airngin_stop() == ESP_OK && airngin_deinit() == ESP_OK);

    /* ---- request_provisioning ---------------------------------------------------------------- */
    fresh();
    assert(airngin_request_provisioning() == ESP_ERR_INVALID_STATE);           /* uninitialized */
    init_ok();
    assert(airngin_request_provisioning() == ESP_ERR_INVALID_STATE);           /* initialized, not running */
    assert(airngin_start() == ESP_OK);
    assert(airngin_request_provisioning() == ESP_OK && airngin_request_provisioning() == ESP_OK);
    assert(mock_request_calls == 2);                                           /* coalescing happens in the owner */
    mock_stop_results[0] = ESP_ERR_TIMEOUT;
    assert(airngin_stop() == ESP_ERR_TIMEOUT);
    assert(airngin_request_provisioning() == ESP_ERR_INVALID_STATE);           /* STOPPING */
    assert(airngin_stop() == ESP_OK && airngin_deinit() == ESP_OK);

    /* ---- cancel_provisioning (1.3.0) ------------------------------------------------------------ */
    fresh();
    assert(airngin_cancel_provisioning() == ESP_ERR_INVALID_STATE);            /* uninitialized */
    init_ok();
    assert(airngin_cancel_provisioning() == ESP_ERR_INVALID_STATE && mock_cancel_calls == 0);   /* not running */
    assert(airngin_start() == ESP_OK);
    mock_cancel_result = ESP_ERR_INVALID_STATE;                                /* runtime: nothing active */
    assert(airngin_cancel_provisioning() == ESP_ERR_INVALID_STATE && mock_cancel_calls == 1);
    mock_cancel_result = ESP_OK;                                               /* runtime: active/opening */
    assert(airngin_cancel_provisioning() == ESP_OK && airngin_cancel_provisioning() == ESP_OK);
    assert(mock_cancel_calls == 3 && mock_request_calls == 0);                 /* separate from request; coalesced in owner */
    mock_stop_results[0] = ESP_ERR_TIMEOUT;
    assert(airngin_stop() == ESP_ERR_TIMEOUT);
    assert(airngin_cancel_provisioning() == ESP_ERR_INVALID_STATE && mock_cancel_calls == 3);   /* STOPPING */
    assert(airngin_stop() == ESP_OK && airngin_deinit() == ESP_OK);

    /* ---- network mode / external configuration ------------------------------------------- */
    fresh();
    {
        airngin_cloud_credentials_t good = { "proj", "broker.example.com", "user", "pass", "client", NULL };
        airngin_config_t xc = AIRNGIN_CONFIG_DEFAULT();
        assert(xc.network_mode == AIRNGIN_NETWORK_MANAGED_WIFI && xc.cloud_credentials == NULL);   /* default == 1.1.0 behaviour */
        assert(AIRNGIN_NETWORK_MANAGED == AIRNGIN_NETWORK_MANAGED_WIFI);

        /* external: missing / invalid credentials, unknown mode, contradictory managed config */
        xc.network_mode = AIRNGIN_NETWORK_EXTERNAL;
        assert(airngin_init(&xc) == ESP_ERR_INVALID_ARG);                                  /* missing credentials */
        airngin_cloud_credentials_t bad;
        const char *over = "12345678901234567";                                           /* 17 > password limit */
        struct { const char *f[5]; } cases[] = {
            {{ "", "broker.example.com", "user", "pass", "client" }},                       /* empty project */
            {{ "pro/j", "broker.example.com", "user", "pass", "client" }},                  /* topic separator */
            {{ "pro#", "broker.example.com", "user", "pass", "client" }},                   /* wildcard */
            {{ "proj", "-bad.example.com", "user", "pass", "client" }},                     /* bad host label */
            {{ "proj", "broker.example.com", "user", over, "client" }},                     /* password too long */
            {{ "proj", "broker.example.com", "user", "pass", "\xff" }},                     /* invalid UTF-8 */
            {{ "proj", "broker.example.com", "us\ner", "pass", "client" }},                 /* control character */
            {{ "proj", NULL, "user", "pass", "client" }},                                   /* NULL field */
        };
        for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
            bad = (airngin_cloud_credentials_t){ cases[i].f[0], cases[i].f[1], cases[i].f[2], cases[i].f[3], cases[i].f[4], NULL };
            xc.cloud_credentials = &bad;
            assert(airngin_init(&xc) == ESP_ERR_INVALID_ARG);
        }
        xc.network_mode = (airngin_network_mode_t)7;  xc.cloud_credentials = &good;
        assert(airngin_init(&xc) == ESP_ERR_INVALID_ARG);                                  /* unknown mode */
        airngin_config_t mc = AIRNGIN_CONFIG_DEFAULT(); mc.cloud_credentials = &good;
        assert(airngin_init(&mc) == ESP_ERR_INVALID_ARG);                                  /* managed + external-only field */
        assert(airngin_get_state() == AIRNGIN_STATE_UNINITIALIZED);

        /* external: valid; caller strings are copied (owner may release/modify them afterwards) */
        char *project = strdup("proj"), *broker = strdup("broker.example.com"), *user = strdup("user"),
             *pass = strdup("secretpass"), *cid = strdup("client");
        airngin_cloud_credentials_t heap = { project, broker, user, pass, cid, NULL };
        xc.network_mode = AIRNGIN_NETWORK_EXTERNAL; xc.cloud_credentials = &heap; xc.event_handler = on_event;
        assert(airngin_init(&xc) == ESP_OK);
        memset(project, 'Z', 4); memset(broker, 'Z', 5); memset(pass, 'Z', 10);
        free(project); free(broker); free(user); free(pass); free(cid);
        airngin_profile copy;
        assert(airngin_internal_cloud_profile(&copy, NULL));
        assert(!strcmp(copy.projectCode, "proj") && !strcmp(copy.mqttBroker, "broker.example.com") &&
               !strcmp(copy.mqttPass, "secretpass") && !strcmp(copy.clientId, "client"));
        airngin_secure_zero(&copy, sizeof(copy));

        /* status / gating before start */
        airngin_status_t es = AIRNGIN_STATUS_INIT;
        assert(airngin_get_status(&es) == ESP_OK && es.network_mode == AIRNGIN_NETWORK_EXTERNAL &&
               es.credentials_available == false /* mocked runtime */ && !es.ready);
        assert(airngin_request_provisioning() == ESP_ERR_NOT_SUPPORTED);                    /* external: never */
        assert(airngin_cancel_provisioning() == ESP_ERR_NOT_SUPPORTED && mock_cancel_calls == 0);
        assert(mock_request_calls == 0);
        assert(airngin_external_network_set_connected(true) == ESP_OK);                   /* before start */
        bool c; uint32_t g1, g2;
        airngin_internal_external_network(&c, &g1); assert(c && g1 == 1);
        assert(airngin_external_network_set_connected(true) == ESP_OK);                   /* duplicate: no new edge */
        airngin_internal_external_network(&c, &g2); assert(g2 == g1);
        assert(airngin_external_network_set_connected(false) == ESP_OK);
        assert(airngin_external_network_set_connected(false) == ESP_OK);
        airngin_internal_external_network(&c, &g2); assert(!c && g2 == g1 + 1);
        assert(airngin_external_network_set_connected(true) == ESP_OK);
        assert(airngin_start() == ESP_OK);
        assert(airngin_request_provisioning() == ESP_ERR_NOT_SUPPORTED && mock_request_calls == 0);
        assert(airngin_external_network_set_connected(false) == ESP_OK);                  /* while RUNNING */
        assert(airngin_stop() == ESP_OK);
        airngin_internal_external_network(&c, &g2);
        assert(!c);                                                                       /* survives stop (host state) */
        assert(airngin_external_network_set_connected(true) == ESP_OK);
        assert(airngin_start() == ESP_OK && airngin_stop() == ESP_OK);
        airngin_internal_external_network(&c, &g2); assert(c);                            /* still what the host said */
        assert(airngin_deinit() == ESP_OK);
        assert(!airngin_internal_cloud_profile(&copy, NULL));                                   /* credentials wiped */
        assert(airngin_external_network_set_connected(true) == ESP_ERR_INVALID_STATE);    /* uninitialized */

        /* managed mode: the external notification is not supported */
        init_ok();
        assert(airngin_external_network_set_connected(true) == ESP_ERR_NOT_SUPPORTED);
        assert(airngin_get_status(&es) == ESP_OK && es.network_mode == AIRNGIN_NETWORK_MANAGED_WIFI);
        assert(airngin_deinit() == ESP_OK);

        /* version-safe config: a 1.1.0-era (api_version 1, shorter) struct is still valid managed config */
        airngin_config_t v1 = AIRNGIN_CONFIG_DEFAULT();
        v1.api_version = 1; v1.struct_size = offsetof(airngin_config_t, cloud_credentials);
        v1.cloud_credentials = &good;                              /* beyond struct_size: must be ignored */
        assert(airngin_init(&v1) == ESP_OK);
        assert(airngin_internal_network_mode() == AIRNGIN_NETWORK_MANAGED_WIFI);
        assert(airngin_deinit() == ESP_OK);
        v1.struct_size = offsetof(airngin_config_t, cloud_credentials) - 1;
        assert(airngin_init(&v1) == ESP_ERR_INVALID_SIZE);
    }
    /* ---- runtime credential replacement API (EXTERNAL mode) ------------------------------------- */
    fresh();
    {
        airngin_cloud_credentials_t first = { "proj", "broker.example.com", "user", "pass", "client", NULL };
        airngin_cloud_credentials_t second = { "proj2", "other.example.com", "user2", "pass2", "client2", NULL };
        airngin_cloud_credentials_t invalid = { "pro/j", "broker.example.com", "user", "pass", "client", NULL };
        airngin_profile cur; uint32_t g0, g1;

        assert(airngin_external_set_cloud_credentials(&second) == ESP_ERR_INVALID_STATE);      /* UNINITIALIZED */
        init_ok();
        assert(airngin_external_set_cloud_credentials(&second) == ESP_ERR_NOT_SUPPORTED);      /* managed: profile untouched */
        assert(airngin_deinit() == ESP_OK);

        airngin_config_t xc = AIRNGIN_CONFIG_DEFAULT();
        xc.network_mode = AIRNGIN_NETWORK_EXTERNAL; xc.cloud_credentials = &first; xc.event_handler = on_event;
        assert(airngin_init(&xc) == ESP_OK);
        assert(airngin_internal_cloud_profile(&cur, &g0));
        assert(airngin_external_set_cloud_credentials(NULL) == ESP_ERR_INVALID_ARG);
        assert(airngin_external_set_cloud_credentials(&invalid) == ESP_ERR_INVALID_ARG);
        assert(airngin_internal_cloud_generation() == g0);                                    /* invalid: nothing changed */
        assert(airngin_internal_cloud_profile(&cur, NULL) && !strcmp(cur.projectCode, "proj"));

        /* INITIALIZED: accepted; the caller may scribble over its strings straight away */
        char *pass = strdup("secret-two");
        airngin_cloud_credentials_t heap = { "proj2", "other.example.com", "user2", pass, "client2", NULL };
        assert(airngin_external_set_cloud_credentials(&heap) == ESP_OK);
        memset(pass, 'Z', 10); free(pass);
        assert(airngin_internal_cloud_profile(&cur, &g1) && g1 == g0 + 1);
        assert(!strcmp(cur.projectCode, "proj2") && !strcmp(cur.mqttPass, "secret-two") && !strcmp(cur.clientId, "client2"));
        assert(!strstr((const char *)&cur, "pass") || strcmp(cur.mqttPass, "pass") != 0);    /* old password is gone */

        /* rejection verdicts belong to a generation: a stale verdict is ignored, a valid update clears it */
        airngin_internal_credentials_rejected(g1);
        assert(airngin_internal_credentials_rejected_flag());
        assert(airngin_external_set_cloud_credentials(&first) == ESP_OK);
        assert(!airngin_internal_credentials_rejected_flag());
        airngin_internal_credentials_rejected(g1);                                             /* old generation: ignored */
        assert(!airngin_internal_credentials_rejected_flag());
        airngin_internal_credentials_rejected(airngin_internal_cloud_generation());
        assert(airngin_internal_credentials_rejected_flag());
        airngin_internal_credentials_accepted(airngin_internal_cloud_generation());            /* READY clears it */
        assert(!airngin_internal_credentials_rejected_flag());

        /* STARTING (inside the STARTED callback) and RUNNING are accepted, STOPPING is not */
        call_in_started = &second; result_in_started = ESP_FAIL;
        assert(airngin_start() == ESP_OK && result_in_started == ESP_OK);
        call_in_started = NULL;
        assert(airngin_external_set_cloud_credentials(&first) == ESP_OK);                      /* RUNNING */
        mock_stop_results[0] = ESP_ERR_TIMEOUT;
        assert(airngin_stop() == ESP_ERR_TIMEOUT && airngin_get_state() == AIRNGIN_STATE_STOPPING);
        g0 = airngin_internal_cloud_generation();
        assert(airngin_external_set_cloud_credentials(&second) == ESP_ERR_INVALID_STATE);      /* STOPPING */
        assert(airngin_internal_cloud_generation() == g0);
        assert(airngin_stop() == ESP_OK);
        assert(airngin_external_set_cloud_credentials(&second) == ESP_OK);                     /* INITIALIZED again */
        assert(airngin_deinit() == ESP_OK);
        assert(airngin_internal_cloud_generation() == 0 && !airngin_internal_credentials_rejected_flag());
        assert(airngin_external_set_cloud_credentials(&second) == ESP_ERR_INVALID_STATE);

        /* config versions: api_version 2 (no delay field) keeps the Kconfig default; v3 validates the delay */
        airngin_config_t v2 = AIRNGIN_CONFIG_DEFAULT();
        v2.network_mode = AIRNGIN_NETWORK_EXTERNAL; v2.cloud_credentials = &first;
        v2.api_version = 2; v2.struct_size = offsetof(airngin_config_t, external_reconnect_delay_ms);
        v2.external_reconnect_delay_ms = 55555;                                              /* beyond struct_size: ignored */
        assert(airngin_init(&v2) == ESP_OK);
        assert(airngin_internal_external_reconnect_delay_ms() == CONFIG_AIRNGIN_EXTERNAL_RECONNECT_DELAY_MS);
        assert(airngin_deinit() == ESP_OK);
        airngin_config_t v3 = AIRNGIN_CONFIG_DEFAULT();
        v3.network_mode = AIRNGIN_NETWORK_EXTERNAL; v3.cloud_credentials = &first; v3.external_reconnect_delay_ms = 1234;
        assert(airngin_init(&v3) == ESP_OK && airngin_internal_external_reconnect_delay_ms() == 1234);
        assert(airngin_deinit() == ESP_OK);
        v3.external_reconnect_delay_ms = AIRNGIN_EXTERNAL_RECONNECT_DELAY_MAX_MS + 1;
        assert(airngin_init(&v3) == ESP_ERR_INVALID_ARG);
    }

    puts("lifecycle tests passed");
    return 0;
}
