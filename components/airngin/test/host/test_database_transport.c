/* Cloud Database <-> the REAL airngin_mqtt.c: credentials follow the MQTT client, results are delivered by the owner tick
 * independently of MQTT readiness, and destroy() deals with a request that is still in flight. */
#include "mqtt_harness.h"
#include "airngin_database.h"
#include "nvs_multi_fake.h"
#include "../../airngin_mqtt.c"

airngin_state_t airngin_get_state(void) { return AIRNGIN_STATE_RUNNING; }
static bool net_up = true;
void airngin_runtime_get_status(airngin_runtime_status_t *o) { memset(o, 0, sizeof(*o)); o->network_connected = net_up; }
bool airngin_runtime_in_owner_task(void) { return true; }
esp_err_t airngin_runtime_get_effective_cloud_credentials(airngin_effective_cloud_credentials_t *out)
{
    if (!out) return ESP_ERR_INVALID_ARG;
    airngin_profile p = {0};
    const esp_err_t err = airngin_transport_get_effective_cloud_profile(&p);
    if (err != ESP_OK) return err;
    memset(out, 0, sizeof(*out));
    out->source = AIRNGIN_EFFECTIVE_CREDENTIALS_MANAGED_NVS_PROFILE;
    strcpy(out->project_code, p.projectCode); strcpy(out->username, p.mqttUser); strcpy(out->password, p.mqttPass);
    strcpy(out->client_id, p.clientId); strcpy(out->broker_host, p.mqttBroker); strcpy(out->device_serial, airngin_internal_serial());
    airngin_secure_zero(&p, sizeof(p));
    return ESP_OK;
}

static void (*pending_fn)(void *); static void *pending_arg; static int performs;
static esp_err_t f_submit(void (*fn)(void *), void *arg) { pending_fn = fn; pending_arg = arg; return ESP_OK; }
static char last_http_auth[512];
static esp_err_t f_perform(const airngin_db_http_request_t *r, uint32_t t, size_t cap, char **resp, size_t *len, int *st)
{
    (void)t; (void)cap; performs++;
    snprintf(last_http_auth, sizeof(last_http_auth), "%s", r->body ? r->body : r->query);
    static const char reply[] = "{\"isSuccess\":true,\"message\":\"Done\",\"data\":{\"value\":\"42\"}}";
    *len = sizeof(reply) - 1U; *resp = malloc(sizeof(reply)); memcpy(*resp, reply, sizeof(reply)); *st = 200;
    return ESP_OK;
}
static void f_cancel(void) {}
static const airngin_db_ops_t FAKE = { f_submit, f_perform, f_cancel };
const airngin_db_ops_t *airngin_database_platform_ops(void) { return &FAKE; }
static esp_mqtt_client_handle_t cli(void) { return mt_client; }
static void ev(int id, esp_mqtt_event_t *e) { e->event_id = id; cli()->handler(NULL, "mqtt", id, e); }
static void run_worker(void) { void (*fn)(void *) = pending_fn; pending_fn = NULL; assert(fn); fn(pending_arg); }

static int count_events(airngin_event_t t) { int n = 0; for (int i = 0; i < nev; i++) n += evs[i].type == t; return n; }

int main(void)
{
    uint32_t id = 0;
    airngin_profile p = {0};
    strcpy(p.projectCode, "7667937654372XNN"); strcpy(p.mqttBroker, "broker.example.com");
    strcpy(p.mqttUser, "known-test-user"); strcpy(p.mqttPass, "known-test-pass"); strcpy(p.clientId, "c");

    /* no transport yet: no credentials */
    assert(airngin_database_get("k", &id) == ESP_ERR_INVALID_STATE);
    assert(airngin_transport_init(&p) == ESP_OK);                              /* the client's credentials are handed to the database */
    assert(!strcmp(mqtt_cfg_user, "known-test-user") && !strcmp(mqtt_cfg_pass, "known-test-pass"));
    assert(!mt_ready && !mt_connected);

    /* a request does not need MQTT, and the result is delivered by the owner tick even while MQTT is down */
    assert(airngin_database_get("k", &id) == ESP_OK && performs == 0);
    nev = 0; now_us += 100;
    airngin_transport_tick(false, now_us); assert(count_events(AIRNGIN_EVENT_DATABASE_RESULT) == 0);   /* worker not finished */
    run_worker(); assert(performs == 1 && count_events(AIRNGIN_EVENT_DATABASE_RESULT) == 0);          /* nobody but the owner task emits */
    assert(strstr(last_http_auth, "Username=known-test-user&Password=known-test-pass&") == last_http_auth);
    now_us += 100; airngin_transport_tick(false, now_us);
    assert(count_events(AIRNGIN_EVENT_DATABASE_RESULT) == 1);
    { int i; for (i = 0; i < nev; i++) if (evs[i].type == AIRNGIN_EVENT_DATABASE_RESULT) break;
      assert(evs[i].data.database.status == ESP_OK && evs[i].data.database.request_id == id && evs[i].data.database.operation == AIRNGIN_DATABASE_OP_GET); }
    now_us += 100; airngin_transport_tick(false, now_us); assert(count_events(AIRNGIN_EVENT_DATABASE_RESULT) == 1);   /* exactly once */
    assert(!mt_ready);                                                                                  /* core readiness untouched */

    /* an MQTT disconnect does not disturb a Cloud Database request */
    assert(airngin_database_set("k", "v", &id) == ESP_OK);
    { esp_mqtt_event_t e = {0}; ev(MQTT_EVENT_DISCONNECTED, &e); }                                      /* session loss while the request runs */
    run_worker(); nev = 0; now_us += 100; airngin_transport_tick(false, now_us);
    assert(count_events(AIRNGIN_EVENT_DATABASE_RESULT) == 1);

    /* destroy() while a request is in flight: cancelled, retryable, nothing leaks */
    assert(airngin_database_delete("k", &id) == ESP_OK);
    assert(airngin_transport_destroy() == ESP_ERR_TIMEOUT);                    /* the job has not finished: stop() would retry */
    assert(mt_client != NULL);
    int performs_before = performs; run_worker();
    assert(performs == performs_before);                                       /* the cancelled job never reached the network */
    assert(airngin_transport_destroy() == ESP_OK && mt_client == NULL && live_clients == 0 && live_queues == 0);
    assert(airngin_database_get("k", &id) == ESP_ERR_INVALID_STATE);          /* credentials wiped with the client */

    /* credential replacement hands the NEW credentials over */
    assert(airngin_transport_init(&p) == ESP_OK);
    strcpy(p.mqttUser, "user-2"); strcpy(p.mqttPass, "pass-2");
    assert(airngin_transport_replace_credentials(&p, now_us) == ESP_OK);
    assert(!strcmp(mqtt_cfg_user, "user-2") && !strcmp(mqtt_cfg_pass, "pass-2"));
    assert(airngin_database_get("k", &id) == ESP_OK); run_worker();
    assert(strstr(last_http_auth, "Username=user-2&Password=pass-2&") == last_http_auth);
    assert(airngin_transport_destroy() == ESP_OK);                             /* finished but undelivered result: dropped, not leaked */
    assert(live_clients == 0 && live_queues == 0);

    /* Managed provisioning persistence: a reboot loads only the newly committed profile, and both MQTT and the next
     * Database request consume that exact loaded identity (there is no separate DB credential storage). */
    fk_reset();
    airngin_profile stored = {0}, loaded = {0};
    strcpy(stored.modemSsid, "TestWiFi"); strcpy(stored.modemPass, "wifi-pass");
    strcpy(stored.projectCode, "7667937654372XNN"); strcpy(stored.mqttBroker, "broker.example.com");
    strcpy(stored.mqttUser, "old-test-user"); strcpy(stored.mqttPass, "old-test-pass"); strcpy(stored.clientId, "old-client");
    assert(airngin_profile_save(&stored) == ESP_OK && airngin_profile_load(&loaded) == ESP_OK);
    assert(airngin_transport_init(&loaded) == ESP_OK);
    assert(!strcmp(mqtt_cfg_user, "old-test-user") && !strcmp(mqtt_cfg_pass, "old-test-pass"));
    assert(airngin_database_get("k", &id) == ESP_OK); run_worker();
    assert(strstr(last_http_auth, "Username=old-test-user&Password=old-test-pass&") == last_http_auth);
    assert(airngin_transport_destroy() == ESP_OK);

    strcpy(stored.mqttUser, "new-test-user"); strcpy(stored.mqttPass, "new-test-pass"); strcpy(stored.clientId, "new-client");
    assert(airngin_profile_save(&stored) == ESP_OK);
    memset(&loaded, 0, sizeof(loaded));
    assert(airngin_profile_load(&loaded) == ESP_OK && airngin_transport_init(&loaded) == ESP_OK);
    assert(!strcmp(mqtt_cfg_user, "new-test-user") && !strcmp(mqtt_cfg_pass, "new-test-pass"));
    assert(airngin_database_get("k", &id) == ESP_OK); run_worker();
    assert(strstr(last_http_auth, "Username=new-test-user&Password=new-test-pass&") == last_http_auth);
    assert(airngin_transport_destroy() == ESP_OK);
    airngin_secure_zero(&stored, sizeof(stored)); airngin_secure_zero(&loaded, sizeof(loaded));
    assert(live_clients == 0 && live_queues == 0);
    puts("cloud database transport integration tests passed");
    return 0;
}
