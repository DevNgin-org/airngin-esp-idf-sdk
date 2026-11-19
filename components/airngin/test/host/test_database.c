/* AirNgin Cloud Database (HTTPS API): exact requests, replies, lifecycle, validation, gating. Fake HTTP platform, real lifecycle code.
 * Compiled as: enabled (PLAIN) | enabled in an AES build with/without the explicit allow | feature compiled out. */
#include "airngin.h"
#include "airngin_database.h"
#include "mock_runtime.h"
#include "sdkconfig.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

bool airngin_clock_trusted(void) { static int dummy; (void)dummy; extern bool test_clock_ok; return test_clock_ok; }
bool test_clock_ok = true;
void vTaskDelay(unsigned t) { (void)t; }

#if AIRNGIN_DB_ENABLED
/* ------------------------------ fake HTTP platform ------------------------------ */
static struct {
    int submit_calls, perform_calls, cancel_calls;
    esp_err_t submit_result, perform_result;
    void (*fn)(void *); void *arg;
    char method[8], path[80], query[512], body[2048], content_type[64];
    size_t body_len;
    uint32_t timeout_ms; size_t response_cap;
    int http_status; const char *reply;
} F;

static esp_err_t f_submit(void (*fn)(void *), void *arg) { F.submit_calls++; if (F.submit_result) return F.submit_result; F.fn = fn; F.arg = arg; return ESP_OK; }
static esp_err_t f_perform(const airngin_db_http_request_t *r, uint32_t t, size_t cap, char **resp, size_t *len, int *st)
{
    F.perform_calls++; F.timeout_ms = t; F.response_cap = cap;
    snprintf(F.method, sizeof(F.method), "%s", r->method); snprintf(F.path, sizeof(F.path), "%s", r->path);
    snprintf(F.query, sizeof(F.query), "%s", r->query ? r->query : ""); F.body_len = r->body_len;
    snprintf(F.body, sizeof(F.body), "%s", r->body ? r->body : ""); snprintf(F.content_type, sizeof(F.content_type), "%s", r->content_type ? r->content_type : "");
    *st = F.perform_result ? 0 : F.http_status; *resp = NULL; *len = 0;
    if (F.perform_result) return F.perform_result;
    if (F.reply) { *len = strlen(F.reply); *resp = malloc(*len + 1U); memcpy(*resp, F.reply, *len + 1U); }
    return ESP_OK;
}
static void f_cancel(void) { F.cancel_calls++; }
static const airngin_db_ops_t FAKE = { f_submit, f_perform, f_cancel };
const airngin_db_ops_t *airngin_database_platform_ops(void) { return &FAKE; }

static void run_worker(void) { assert(F.fn); void (*fn)(void *) = F.fn; void *arg = F.arg; F.fn = NULL; fn(arg); }
static void reset_fake(void) { memset(&F, 0, sizeof(F)); F.http_status = 200; }

/* ------------------------------ event capture ------------------------------ */
static int nres; static airngin_database_event_t last; static char last_key[32], last_msg[200], *last_val;
static void on_event(const airngin_event_data_t *e, void *ctx)
{
    (void)ctx;
    if (e->type != AIRNGIN_EVENT_DATABASE_RESULT) return;
    nres++; last = e->data.database;
    snprintf(last_key, sizeof(last_key), "%s", e->data.database.key); snprintf(last_msg, sizeof(last_msg), "%s", e->data.database.message);
    free(last_val); last_val = e->data.database.value ? strdup(e->data.database.value) : NULL;
}

#define USER "user-1"
#define PASS "p@ss&1=2"
#define PROJECT "7667937654372XNN"
#define SERIAL "VTRA0000000001"
#define AUTH "Username=user-1&Password=p%40ss%261%3D2&DeviceSerial=" SERIAL "&ProjectCode=" PROJECT
#define OK_SET  "{\"isSuccess\":true,\"message\":\"Done\",\"returnType\":0,\"requestId\":\"3f2504e0-4f89-11d3-9a0c-0305e82c3301\",\"data\":null}"
#define OK_GET  "{\"isSuccess\":true,\"message\":\"Done\",\"returnType\":0,\"requestId\":\"3f2504e0-4f89-11d3-9a0c-0305e82c3301\",\"data\":{\"value\":\"{\\\"n\\\":42}\"}}"
#define NO_KEY  "{\"isSuccess\":false,\"message\":\"no such key\",\"returnType\":2,\"requestId\":null,\"data\":null}"

static void to_running(void)
{
    mock_reset(); reset_fake(); test_clock_ok = true; nres = 0;
    airngin_config_t c = AIRNGIN_CONFIG_DEFAULT(); c.event_handler = on_event;
    assert(airngin_init(&c) == ESP_OK && airngin_start() == ESP_OK);
    mock_status.network_connected = true;
    mock_set_effective_cloud_credentials(PROJECT, USER, PASS);
}
__attribute__((unused)) static void to_uninit(void) { assert(airngin_database_shutdown() == ESP_OK); assert(airngin_stop() == ESP_OK && airngin_deinit() == ESP_OK); }
static void finish(const char *reply) { F.reply = reply; run_worker(); airngin_database_poll(); }
#endif

int main(void)
{
#if !AIRNGIN_DB_ENABLED
    mock_reset();
    uint32_t id = 7;
    assert(airngin_database_set("k", "v", &id) == ESP_ERR_NOT_SUPPORTED && airngin_database_get("k", &id) == ESP_ERR_NOT_SUPPORTED &&
           airngin_database_delete("k", NULL) == ESP_ERR_NOT_SUPPORTED);
    puts("cloud database tests passed (feature compiled out)");
    return 0;
#else
    uint32_t id = 0;
#if CONFIG_AIRNGIN_USE_AES && !CONFIG_AIRNGIN_DATABASE_ALLOW_IN_AES_BUILD
    /* AES build without the explicit acceptance: never TLS-only by accident */
    to_running();
    assert(airngin_database_set("k", "v", &id) == ESP_ERR_NOT_SUPPORTED && airngin_database_get("k", &id) == ESP_ERR_NOT_SUPPORTED &&
           airngin_database_delete("k", &id) == ESP_ERR_NOT_SUPPORTED && F.submit_calls == 0);
    to_uninit();
    puts("cloud database tests passed (AES build, not allowed)");
    return 0;
#endif

    /* ====================== pure helpers ====================== */
    { char o[64];
      assert(airngin_db_urlencode("aZ09-._~", 8, o, sizeof(o)) == 8 && !strcmp(o, "aZ09-._~"));
      assert(airngin_db_urlencode("a b&c=d/\xC3\xA9", 10, o, sizeof(o)) > 0 && !strcmp(o, "a%20b%26c%3Dd%2F%C3%A9"));
      assert(airngin_db_urlencode("abc", 3, o, 3) == -1 && airngin_db_urlencode("abc", 3, o, 4) == 3);
      assert(airngin_db_urlencode("\xFF", 1, o, 3) == -1 && airngin_db_urlencode("\xFF", 1, o, 4) == 3); }
    { size_t n;
      assert(airngin_db_validate_key(NULL, &n) == ESP_ERR_INVALID_ARG && airngin_db_validate_key("", &n) == ESP_ERR_INVALID_SIZE);
      assert(airngin_db_validate_key("countCar", &n) == ESP_OK && n == 8);
      assert(airngin_db_validate_key("12345678901234567890", &n) == ESP_OK && airngin_db_validate_key("123456789012345678901", &n) == ESP_ERR_INVALID_SIZE);
      assert(airngin_db_validate_key("a b", &n) == ESP_ERR_INVALID_ARG && airngin_db_validate_key("a-b", &n) == ESP_ERR_INVALID_ARG &&
             airngin_db_validate_key("a_b", &n) == ESP_ERR_INVALID_ARG && airngin_db_validate_key("a/b", &n) == ESP_ERR_INVALID_ARG &&
             airngin_db_validate_key("\xC3\xA9", &n) == ESP_ERR_INVALID_ARG);                       /* English letters and digits ONLY */
      assert(airngin_db_validate_value(NULL, &n) == ESP_ERR_INVALID_ARG && airngin_db_validate_value("", &n) == ESP_ERR_INVALID_SIZE);
      assert(airngin_db_validate_value("{\"a\":1}", &n) == ESP_OK && n == 7 && airngin_db_validate_value("bad\xC3(", &n) == ESP_ERR_INVALID_ARG);
      char *big = malloc(AIRNGIN_DATABASE_VALUE_MAX + 2U); memset(big, 'v', AIRNGIN_DATABASE_VALUE_MAX + 1U); big[AIRNGIN_DATABASE_VALUE_MAX + 1U] = 0;
      assert(airngin_db_validate_value(big, &n) == ESP_ERR_INVALID_SIZE); big[AIRNGIN_DATABASE_VALUE_MAX] = 0; assert(airngin_db_validate_value(big, &n) == ESP_OK); free(big); }

    /* ====================== exact requests ====================== */
    { airngin_db_credentials_t c = { USER, PASS, SERIAL, PROJECT }; airngin_db_http_request_t r;
      assert(airngin_db_build_request(AIRNGIN_DATABASE_OP_SET, &c, "countCar", "{\"n\":42} é", &r) == ESP_OK);
      assert(!strcmp(r.method, "POST") && !strcmp(r.path, "/api/v1.0/DeviceCloud/AddNewData") && r.query == NULL && !strcmp(r.content_type, "application/x-www-form-urlencoded"));
      assert(!strcmp(r.body, AUTH "&Key=countCar&Value=%7B%22n%22%3A42%7D%20%C3%A9") && r.body_len == strlen(r.body));
      airngin_db_request_free(&r);
      assert(airngin_db_build_request(AIRNGIN_DATABASE_OP_GET, &c, "countCar", NULL, &r) == ESP_OK);
      assert(!strcmp(r.method, "POST") && !strcmp(r.path, "/api/v1.0/DeviceCloud/GetDeviceCloud") && r.body == NULL && r.body_len == 0 && !strcmp(r.query, AUTH "&Key=countCar"));
      airngin_db_request_free(&r);
      assert(airngin_db_build_request(AIRNGIN_DATABASE_OP_DELETE, &c, "countCar", NULL, &r) == ESP_OK);
      assert(!strcmp(r.method, "DELETE") && !strcmp(r.path, "/api/v1.0/DeviceCloud/DeleteData") && r.body == NULL && !strcmp(r.query, AUTH "&Key=countCar") && r.content_type == NULL);
      airngin_db_request_free(&r);
      assert(airngin_db_build_request((airngin_database_operation_t)9, &c, "k", NULL, &r) == ESP_ERR_INVALID_ARG);
      assert(airngin_db_build_request(AIRNGIN_DATABASE_OP_SET, &c, "k", NULL, &r) == ESP_ERR_INVALID_ARG); }

    /* ====================== reply parsing ====================== */
    { airngin_db_reply_t rp;
      assert(airngin_db_parse_reply(AIRNGIN_DATABASE_OP_SET, 200, OK_SET, strlen(OK_SET), &rp) == ESP_OK && rp.server_success && !rp.value && !strcmp(rp.message, "Done"));
      assert(airngin_db_parse_reply(AIRNGIN_DATABASE_OP_GET, 200, OK_GET, strlen(OK_GET), &rp) == ESP_OK && rp.server_success && !strcmp(rp.value, "{\"n\":42}") && rp.value_len == 8);
      free(rp.value);
      assert(airngin_db_parse_reply(AIRNGIN_DATABASE_OP_GET, 200, NO_KEY, strlen(NO_KEY), &rp) == ESP_OK && !rp.server_success && !rp.value && !strcmp(rp.message, "no such key"));
      const char *pascal = "{\"IsSuccess\":true,\"Message\":\"m\",\"Data\":{\"Value\":\"x\"}}";                      /* serializer casing does not matter */
      assert(airngin_db_parse_reply(AIRNGIN_DATABASE_OP_GET, 200, pascal, strlen(pascal), &rp) == ESP_OK && !strcmp(rp.value, "x")); free(rp.value);
      const char *no_data = "{\"isSuccess\":true,\"message\":\"m\",\"data\":null}";
      assert(airngin_db_parse_reply(AIRNGIN_DATABASE_OP_GET, 200, no_data, strlen(no_data), &rp) == ESP_ERR_INVALID_RESPONSE);   /* GET success needs data.value */
      const char *num = "{\"isSuccess\":true,\"data\":{\"value\":5}}";
      assert(airngin_db_parse_reply(AIRNGIN_DATABASE_OP_GET, 200, num, strlen(num), &rp) == ESP_ERR_INVALID_RESPONSE);
      assert(airngin_db_parse_reply(AIRNGIN_DATABASE_OP_GET, 200, "{\"isSuccess\":\"yes\"}", 19, &rp) == ESP_ERR_INVALID_RESPONSE);
      assert(airngin_db_parse_reply(AIRNGIN_DATABASE_OP_SET, 200, "not json", 8, &rp) == ESP_ERR_INVALID_RESPONSE);
      assert(airngin_db_parse_reply(AIRNGIN_DATABASE_OP_SET, 200, "[]", 2, &rp) == ESP_ERR_INVALID_RESPONSE);
      assert(airngin_db_parse_reply(AIRNGIN_DATABASE_OP_SET, 200, "", 0, &rp) == ESP_ERR_INVALID_RESPONSE);
      assert(airngin_db_parse_reply(AIRNGIN_DATABASE_OP_SET, 500, OK_SET, strlen(OK_SET), &rp) == ESP_ERR_INVALID_RESPONSE);      /* only HTTP 200 carries the envelope */
      assert(airngin_db_parse_reply(AIRNGIN_DATABASE_OP_SET, 400, NO_KEY, strlen(NO_KEY), &rp) == ESP_ERR_INVALID_RESPONSE);
      /* a long message is cut on a UTF-8 boundary */
      char longmsg[600]; strcpy(longmsg, "{\"isSuccess\":false,\"message\":\""); for (int i = 0; i < 150; i++) strcat(longmsg, "\xC3\xA9"); strcat(longmsg, "\"}");
      assert(airngin_db_parse_reply(AIRNGIN_DATABASE_OP_SET, 200, longmsg, strlen(longmsg), &rp) == ESP_OK && strlen(rp.message) <= AIRNGIN_DATABASE_MESSAGE_MAX && strlen(rp.message) % 2 == 0); }

    /* ====================== lifecycle: SET / GET / DELETE ====================== */
    to_running();
    assert(airngin_database_set("countCar", "{\"n\":42}", &id) == ESP_OK && id == 1);
    assert(F.submit_calls == 1 && F.perform_calls == 0 && nres == 0);                       /* nothing happens in the caller's task */
    airngin_database_poll(); assert(nres == 0);                                              /* nor before the worker finished */
    finish(OK_SET);
    assert(nres == 1 && last.operation == AIRNGIN_DATABASE_OP_SET && last.request_id == 1 && last.status == ESP_OK && last.server_success && last.http_status == 200);
    assert(!strcmp(last_key, "countCar") && last_val == NULL && !strcmp(last_msg, "Done"));
    assert(!strcmp(F.method, "POST") && !strcmp(F.path, "/api/v1.0/DeviceCloud/AddNewData") && !strcmp(F.body, AUTH "&Key=countCar&Value=%7B%22n%22%3A42%7D") && F.query[0] == 0);
    assert(F.timeout_ms == (uint32_t)CONFIG_AIRNGIN_DATABASE_TIMEOUT_MS && F.response_cap == AIRNGIN_DATABASE_RESPONSE_MAX);
    airngin_database_poll(); assert(nres == 1);                                              /* delivered exactly once */

    assert(airngin_database_get("countCar", &id) == ESP_OK && id == 2);
    finish(OK_GET);
    assert(nres == 2 && last.operation == AIRNGIN_DATABASE_OP_GET && last.status == ESP_OK && last_val && !strcmp(last_val, "{\"n\":42}") && last.value_len == 8);
    assert(!strcmp(F.method, "POST") && !strcmp(F.path, "/api/v1.0/DeviceCloud/GetDeviceCloud") && !strcmp(F.query, AUTH "&Key=countCar") && F.body[0] == 0 && F.body_len == 0);

    assert(airngin_database_get("gone", &id) == ESP_OK);
    finish(NO_KEY);
    assert(nres == 3 && last.status == ESP_FAIL && !last.server_success && last.value == NULL && !strcmp(last_msg, "no such key") && last.http_status == 200);

    assert(airngin_database_delete("countCar", &id) == ESP_OK && id == 4);
    finish(OK_SET);
    assert(nres == 4 && last.operation == AIRNGIN_DATABASE_OP_DELETE && last.status == ESP_OK);
    assert(!strcmp(F.method, "DELETE") && !strcmp(F.path, "/api/v1.0/DeviceCloud/DeleteData") && !strcmp(F.query, AUTH "&Key=countCar"));

    /* the caller's strings are copied: mutating them after the call changes nothing */
    { char k[16] = "keyOne", v[16] = "valueOne";
      assert(airngin_database_set(k, v, NULL) == ESP_OK); strcpy(k, "XXXXXX"); strcpy(v, "YYYYYYYY"); finish(OK_SET);
      assert(strstr(F.body, "Key=keyOne&Value=valueOne")); }

    /* ====================== validation / gating (nothing reaches the platform) ====================== */
    reset_fake();
    assert(airngin_database_set(NULL, "v", &id) == ESP_ERR_INVALID_ARG && airngin_database_set("k", NULL, &id) == ESP_ERR_INVALID_ARG);
    assert(airngin_database_set("", "v", &id) == ESP_ERR_INVALID_SIZE && airngin_database_set("k", "", &id) == ESP_ERR_INVALID_SIZE);
    assert(airngin_database_set("123456789012345678901", "v", &id) == ESP_ERR_INVALID_SIZE && airngin_database_get("bad key", &id) == ESP_ERR_INVALID_ARG);
    assert(airngin_database_delete("bad-key", &id) == ESP_ERR_INVALID_ARG && airngin_database_get(NULL, &id) == ESP_ERR_INVALID_ARG);
    assert(F.submit_calls == 0);
    test_clock_ok = false; assert(airngin_database_get("k", &id) == ESP_ERR_INVALID_STATE); test_clock_ok = true;        /* TLS needs a trusted clock */
    mock_status.network_connected = false; assert(airngin_database_get("k", &id) == ESP_ERR_INVALID_STATE); mock_status.network_connected = true;
    mock_set_effective_cloud_credentials("SHORT", USER, PASS); assert(airngin_database_get("k", &id) == ESP_ERR_INVALID_STATE);   /* server needs exactly 16 */
    mock_set_effective_cloud_credentials(NULL, NULL, NULL); assert(airngin_database_get("k", &id) == ESP_ERR_INVALID_STATE);       /* no credentials yet */
    mock_set_effective_cloud_credentials(PROJECT, USER, PASS);
    assert(F.submit_calls == 0);

    /* busy: ONE request until its result was delivered */
    assert(airngin_database_set("k1", "v", &id) == ESP_OK);
    assert(airngin_database_get("k2", &id) == ESP_ERR_NO_MEM);                             /* accepted but not started */
    run_worker();
    assert(airngin_database_get("k2", &id) == ESP_ERR_NO_MEM);                             /* finished, result not yet delivered */
    F.reply = OK_SET; airngin_database_poll();
    int before = nres; F.reply = OK_SET;
    assert(airngin_database_get("k2", &id) == ESP_OK); finish(OK_GET); assert(nres == before + 1);

    /* platform cannot start the worker: the slot is released, nothing leaks, the next call works */
    F.submit_result = ESP_ERR_NO_MEM; assert(airngin_database_set("k", "v", &id) == ESP_ERR_NO_MEM); F.submit_result = ESP_OK;
    assert(airngin_database_set("k", "v", &id) == ESP_OK); finish(OK_SET);

    /* ====================== failures: deterministic, never retried ====================== */
    uint32_t req0, fail0, to0; airngin_database_counters(&req0, &fail0, &to0);
    F.perform_calls = 0; F.perform_result = ESP_ERR_TIMEOUT;
    assert(airngin_database_set("k", "v", &id) == ESP_OK); finish(NULL);
    assert(last.status == ESP_ERR_TIMEOUT && last.http_status == 0 && !last.server_success && F.perform_calls == 1);            /* one attempt, no retry */
    F.perform_result = 0x8001; assert(airngin_database_delete("k", &id) == ESP_OK); finish(NULL); assert(last.status == 0x8001 && F.perform_calls == 2);
    F.perform_result = ESP_ERR_NO_MEM; assert(airngin_database_get("k", &id) == ESP_OK); finish(NULL); assert(last.status == ESP_ERR_NO_MEM);   /* reply above the bound */
    F.perform_result = ESP_OK; F.http_status = 500;
    assert(airngin_database_set("k", "v", &id) == ESP_OK); finish("oops"); assert(last.status == ESP_ERR_INVALID_RESPONSE && last.http_status == 500);
    F.http_status = 200;
    assert(airngin_database_set("k", "v", &id) == ESP_OK); finish("garbage"); assert(last.status == ESP_ERR_INVALID_RESPONSE);
    assert(airngin_database_get("k", &id) == ESP_OK); finish("{\"isSuccess\":true,\"data\":null}"); assert(last.status == ESP_ERR_INVALID_RESPONSE);
    { uint32_t req1, fail1, to1; airngin_database_counters(&req1, &fail1, &to1);
      assert(req1 - req0 == 6 && fail1 - fail0 == 6 && to1 - to0 == 1); }

    /* ====================== stop while a request is outstanding ====================== */
    assert(airngin_database_set("k", "secret", &id) == ESP_OK);                              /* accepted, worker not started yet */
    assert(airngin_database_shutdown() == ESP_ERR_TIMEOUT && F.cancel_calls >= 1);          /* cannot finish until the job ends: retryable */
    assert(airngin_database_get("k", &id) == ESP_ERR_NO_MEM);                                /* no new work while shutting down */
    int calls = F.perform_calls; run_worker();
    assert(F.perform_calls == calls);                                                        /* a cancelled job never touches the network */
    assert(airngin_database_shutdown() == ESP_OK);                                           /* undelivered result dropped */
    nres = 0; airngin_database_poll(); assert(nres == 0);
    mock_set_effective_cloud_credentials(NULL, NULL, NULL);                                  /* transport teardown removes the sole source */
    assert(airngin_database_get("k", &id) == ESP_ERR_INVALID_STATE);

    /* lifecycle gate */
    mock_set_effective_cloud_credentials(PROJECT, USER, PASS);
    assert(airngin_stop() == ESP_OK);
    assert(airngin_database_get("k", &id) == ESP_ERR_INVALID_STATE);                         /* INITIALIZED, not RUNNING */
    assert(airngin_deinit() == ESP_OK);
    assert(airngin_database_get("k", &id) == ESP_ERR_INVALID_STATE);                         /* UNINITIALIZED */
    free(last_val);
#if CONFIG_AIRNGIN_USE_AES
    puts("cloud database tests passed (AES build, explicitly allowed)");
#else
    puts("cloud database tests passed (PLAIN build)");
#endif
    return 0;
#endif
}
