/* Real airngin_protocol.c + real airngin.c dispatch/result code + host cJSON. */
#include "airngin.h"
#include "airngin_protocol.h"
#include "mock_runtime.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SERIAL "VTRA0000000001"
static int handler_calls;
static esp_err_t handler_return;
static int handler_mode;   /* 0 echo "on"/"off" semantics, 1 no value, 2 value then error, 3 long value, 4 custom key */

static esp_err_t handler(const airngin_command_t *c, airngin_command_result_t *r, void *ctx)
{
    (void)ctx;
    handler_calls++;
    if (handler_return != ESP_OK && handler_mode != 2) return handler_return;
    if (strcmp(c->key, "output") != 0 && handler_mode == 0) return ESP_ERR_NOT_SUPPORTED;
    switch (handler_mode) {
    case 1: return ESP_OK;
    case 2: (void)airngin_command_result_set(r, "x"); return handler_return;
    case 3: { char v[AIRNGIN_COMMAND_VALUE_MAX + 1]; memset(v, 'v', AIRNGIN_COMMAND_VALUE_MAX); v[AIRNGIN_COMMAND_VALUE_MAX] = 0; return airngin_command_result_set(r, v); }
    case 4: (void)airngin_command_result_set_key(r, "reported"); return airngin_command_result_set(r, c->value);
    default: return airngin_command_result_set(r, c->value);
    }
}

static char resp[AIRNGIN_PROTOCOL_RESPONSE_MAX + 1];
static size_t rlen;
static esp_err_t run(const char *payload, size_t n)
{
    handler_calls = 0;
    rlen = 99;
    esp_err_t e = airngin_protocol_process(payload, n, resp, sizeof(resp), &rlen);
    return e;
}
static esp_err_t runs(const char *p) { return run(p, strlen(p)); }

int main(void)
{
    mock_reset();
    airngin_config_t c = AIRNGIN_CONFIG_DEFAULT();
    c.command_handler = handler;
    assert(airngin_init(&c) == ESP_OK);

    /* valid command, exact wire output */
    handler_mode = 0; handler_return = ESP_OK;
    assert(runs("{\"deviceSerial\":\"" SERIAL "\",\"data\":\"{\\\"key\\\":\\\"output\\\",\\\"value\\\":\\\"on\\\"}\"}") == ESP_OK);
    assert(handler_calls == 1 && rlen == strlen(resp));
    assert(!strcmp(resp, "[{\"key\":\"output\",\"value\":\"on\"}]"));

    /* invalid JSON / trailing bytes / non-object */
    assert(runs("not json") == ESP_ERR_INVALID_ARG && handler_calls == 0 && rlen == 0);
    assert(runs("{\"deviceSerial\":\"" SERIAL "\",\"data\":\"{}\"} x") == ESP_ERR_INVALID_ARG);
    assert(runs("[1]") == ESP_ERR_INVALID_ARG);
    assert(run("", 0) == ESP_ERR_INVALID_ARG);

    /* embedded NUL and escaped \u0000 (outer and inner) */
    char nul[] = "{\"deviceSerial\":\"" SERIAL "\",\"data\":\"{}\"}";
    nul[5] = 0;
    assert(run(nul, sizeof(nul) - 1) == ESP_ERR_INVALID_ARG && handler_calls == 0);
    assert(runs("{\"deviceSerial\":\"VTRA\\u00000000001\",\"data\":\"{}\"}") == ESP_ERR_INVALID_ARG);
    assert(runs("{\"deviceSerial\":\"" SERIAL "\",\"data\":\"{\\\"key\\\":\\\"o\\\\u0000x\\\",\\\"value\\\":\\\"on\\\"}\"}") == ESP_ERR_INVALID_ARG);
    assert(handler_calls == 0);

    /* invalid UTF-8 is rejected before the application sees it; valid UTF-8 passes */
    const char *bad[] = {
        "{\"deviceSerial\":\"" SERIAL "\",\"data\":\"{\\\"key\\\":\\\"output\\\",\\\"value\\\":\\\"\xff\\\"}\"}",
        "{\"deviceSerial\":\"" SERIAL "\",\"data\":\"{\\\"key\\\":\\\"output\\\",\\\"value\\\":\\\"\xc0\x80\\\"}\"}",   /* overlong */
        "{\"deviceSerial\":\"" SERIAL "\",\"data\":\"{\\\"key\\\":\\\"output\\\",\\\"value\\\":\\\"\xed\xa0\x80\\\"}\"}", /* surrogate */
        "{\"deviceSerial\":\"" SERIAL "\",\"data\":\"{\\\"key\\\":\\\"output\\\",\\\"value\\\":\\\"\xe2\x82\\\"}\"}",     /* truncated */
        "{\"deviceSerial\":\"" SERIAL "\",\"data\":\"{\\\"key\\\":\\\"output\\\",\\\"value\\\":\\\"\xf5\x80\x80\x80\\\"}\"}", /* > U+10FFFF */
    };
    for (unsigned i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        assert(runs(bad[i]) == ESP_ERR_INVALID_ARG && handler_calls == 0);
    }
    assert(runs("{\"deviceSerial\":\"" SERIAL "\",\"data\":\"{\\\"key\\\":\\\"output\\\",\\\"value\\\":\\\"\xc3\xa9\\\"}\"}") == ESP_OK);
    assert(handler_calls == 1 && strstr(resp, "\xc3\xa9"));

    /* envelope / pair validation */
    assert(runs("{\"deviceSerial\":\"VTRA0000000002\",\"data\":\"{}\"}") == ESP_ERR_INVALID_ARG);   /* wrong serial */
    assert(runs("{\"deviceSerial\":\"" SERIAL "\",\"data\":\"{}\",\"x\":1}") == ESP_ERR_INVALID_ARG);   /* extra field */
    assert(runs("{\"deviceSerial\":\"" SERIAL "\"}") == ESP_ERR_INVALID_ARG);                           /* missing data */
    assert(runs("{\"deviceSerial\":\"" SERIAL "\",\"data\":\"{\\\"key\\\":\\\"a\\\"}\"}") == ESP_ERR_INVALID_ARG);  /* missing value */
    assert(runs("{\"deviceSerial\":\"" SERIAL "\",\"data\":\"{\\\"value\\\":\\\"a\\\"}\"}") == ESP_ERR_INVALID_ARG); /* missing key */
    assert(runs("{\"deviceSerial\":\"" SERIAL "\",\"data\":\"{\\\"key\\\":\\\"a\\\",\\\"key\\\":\\\"b\\\",\\\"value\\\":\\\"c\\\"}\"}") == ESP_ERR_INVALID_ARG); /* duplicate */
    assert(runs("{\"deviceSerial\":\"" SERIAL "\",\"data\":\"{\\\"key\\\":\\\"a\\\",\\\"value\\\":1}\"}") == ESP_ERR_INVALID_ARG);   /* non-string */
    assert(runs("{\"deviceSerial\":\"" SERIAL "\",\"data\":\"{\\\"key\\\":\\\"a\\\",\\\"value\\\":\\\"c\\\",\\\"z\\\":1}\"}") == ESP_ERR_INVALID_ARG);
    assert(handler_calls == 0);

    /* size limits: key 64 ok / 65 and empty rejected; value 512 ok / 513 rejected */
    char key[80], val[600], inner[900], outer[1400];
    #define BUILD(klen, vlen) do { memset(key, 'k', klen); key[klen] = 0; memset(val, 'v', vlen); val[vlen] = 0; \
        snprintf(inner, sizeof(inner), "{\\\"key\\\":\\\"%s\\\",\\\"value\\\":\\\"%s\\\"}", key, val); \
        snprintf(outer, sizeof(outer), "{\"deviceSerial\":\"" SERIAL "\",\"data\":\"%s\"}", inner); } while (0)
    handler_mode = 1;   /* accept everything without value */
    BUILD(64, 512); assert(runs(outer) == ESP_OK && handler_calls == 1);
    BUILD(65, 1);   assert(runs(outer) == ESP_ERR_INVALID_SIZE && handler_calls == 0);
    BUILD(0, 1);    assert(runs(outer) == ESP_ERR_INVALID_SIZE && handler_calls == 0);
    BUILD(1, 513);  assert(runs(outer) == ESP_ERR_INVALID_SIZE && handler_calls == 0);

    /* near-maximum (4096-byte) MQTT payload: inner JSON padded with whitespace */
    {
        static char big[4097], padded[4097];
        const char *head = "{\"deviceSerial\":\"" SERIAL "\",\"data\":\"{\\\"key\\\":\\\"output\\\",\\\"value\\\":\\\"on\\\"}";
        const char *tail = "\"}";
        size_t pad = 4096 - strlen(head) - strlen(tail);
        memset(padded, ' ', pad); padded[pad] = 0;
        snprintf(big, sizeof(big), "%s%s%s", head, padded, tail);
        assert(strlen(big) == 4096);
        handler_mode = 0;
        assert(run(big, 4096) == ESP_OK && handler_calls == 1 && !strcmp(resp, "[{\"key\":\"output\",\"value\":\"on\"}]"));
        big[4096] = ' '; assert(run(big, 4097) == ESP_ERR_INVALID_ARG && handler_calls == 0);
    }

    /* handler outcomes */
    handler_mode = 0; handler_return = ESP_OK;
    assert(runs("{\"deviceSerial\":\"" SERIAL "\",\"data\":\"{\\\"key\\\":\\\"other\\\",\\\"value\\\":\\\"on\\\"}\"}") == ESP_ERR_NOT_SUPPORTED && rlen == 0);  /* unsupported */
    handler_return = ESP_FAIL;
    assert(runs("{\"deviceSerial\":\"" SERIAL "\",\"data\":\"{\\\"key\\\":\\\"output\\\",\\\"value\\\":\\\"on\\\"}\"}") == ESP_FAIL && rlen == 0);     /* handler error */
    handler_return = ESP_OK; handler_mode = 1;
    assert(runs("{\"deviceSerial\":\"" SERIAL "\",\"data\":\"{\\\"key\\\":\\\"output\\\",\\\"value\\\":\\\"on\\\"}\"}") == ESP_OK && rlen == 0);          /* no response */
    handler_mode = 2; handler_return = ESP_FAIL;
    assert(runs("{\"deviceSerial\":\"" SERIAL "\",\"data\":\"{\\\"key\\\":\\\"output\\\",\\\"value\\\":\\\"on\\\"}\"}") == ESP_FAIL && rlen == 0);          /* value + error => none */
    handler_mode = 3; handler_return = ESP_OK;
    assert(runs("{\"deviceSerial\":\"" SERIAL "\",\"data\":\"{\\\"key\\\":\\\"output\\\",\\\"value\\\":\\\"on\\\"}\"}") == ESP_OK && rlen > 512);       /* max value response */
    handler_mode = 4;   /* optional response key; default behaviour unchanged elsewhere */
    assert(runs("{\"deviceSerial\":\"" SERIAL "\",\"data\":\"{\\\"key\\\":\\\"output\\\",\\\"value\\\":\\\"on\\\"}\"}") == ESP_OK);
    assert(!strcmp(resp, "[{\"key\":\"reported\",\"value\":\"on\"}]"));

    /* small response buffer is reported, not overrun */
    char tiny[8]; size_t tl = 0; handler_mode = 0;
    const char *ok = "{\"deviceSerial\":\"" SERIAL "\",\"data\":\"{\\\"key\\\":\\\"output\\\",\\\"value\\\":\\\"on\\\"}\"}";
    assert(airngin_protocol_process(ok, strlen(ok), tiny, sizeof(tiny), &tl) == ESP_ERR_INVALID_SIZE && tl == 0);

    /* shared serializer: same bytes for responses and public publishes */
    char out[AIRNGIN_PROTOCOL_RESPONSE_MAX + 1]; size_t ol = 0;
    assert(airngin_protocol_build_report("output", "on", out, sizeof(out), &ol) == ESP_OK);
    assert(!strcmp(out, "[{\"key\":\"output\",\"value\":\"on\"}]") && ol == strlen(out));
    assert(airngin_protocol_build_report("k", "", out, sizeof(out), &ol) == ESP_OK && !strcmp(out, "[{\"key\":\"k\",\"value\":\"\"}]"));
    assert(airngin_protocol_build_report("q\"\\", "l\n", out, sizeof(out), &ol) == ESP_OK);   /* JSON escaping */
    assert(strstr(out, "q\\\"\\\\") && strstr(out, "l\\n"));
    assert(airngin_protocol_build_report("k", "v", tiny, sizeof(tiny), &tl) == ESP_ERR_INVALID_SIZE && tl == 0);
    assert(airngin_protocol_build_report(NULL, "v", out, sizeof(out), &ol) == ESP_ERR_INVALID_ARG);
    handler_mode = 0; handler_return = ESP_OK;
    assert(runs("{\"deviceSerial\":\"" SERIAL "\",\"data\":\"{\\\"key\\\":\\\"output\\\",\\\"value\\\":\\\"on\\\"}\"}") == ESP_OK);
    char direct[128]; size_t dl;
    assert(airngin_protocol_build_report("output", "on", direct, sizeof(direct), &dl) == ESP_OK && !strcmp(direct, resp));

    puts("protocol tests passed");
    return 0;
}
