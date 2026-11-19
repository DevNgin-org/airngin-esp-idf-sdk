/* Public notification + time-feed API against the real lifecycle code (airngin.c) and a scripted runtime mock.
 * Compiled three times: PLAIN, AES (notification AES unconfirmed -> NOT_SUPPORTED) and AES + AIRNGIN_NOTIFICATION_AES_CONFIRMED. */
#include "airngin.h"
#include "mock_runtime.h"
#include "sdkconfig.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void init_ok(void)
{
    airngin_config_t c = AIRNGIN_CONFIG_DEFAULT();
    assert(airngin_init(&c) == ESP_OK);
}

int main(void)
{
    char long_code[AIRNGIN_NOTIFICATION_CODE_MAX + 8];
    memset(long_code, 'A', sizeof(long_code)); long_code[sizeof(long_code) - 1] = 0;
    char max_code[AIRNGIN_NOTIFICATION_CODE_MAX + 1];
    memset(max_code, 'B', AIRNGIN_NOTIFICATION_CODE_MAX); max_code[AIRNGIN_NOTIFICATION_CODE_MAX] = 0;

    /* ---------------- time feed wish: lifecycle gating ---------------- */
    mock_reset();
    airngin_time_info_t t;
    assert(airngin_time_subscribe(AIRNGIN_TIME_SOURCE_UTC) == ESP_ERR_INVALID_STATE);      /* UNINITIALIZED */
    assert(airngin_time_unsubscribe() == ESP_ERR_INVALID_STATE);
    assert(airngin_time_get_latest(&t) == ESP_ERR_INVALID_STATE);
    init_ok();
    assert(airngin_time_get_latest(NULL) == ESP_ERR_INVALID_ARG);
    assert(airngin_time_get_latest(&t) == ESP_ERR_NOT_FOUND);                                /* nothing received yet */
    assert(airngin_time_subscribe((airngin_time_source_t)9) == ESP_ERR_INVALID_ARG);
    assert(airngin_time_subscribe(AIRNGIN_TIME_SOURCE_TEHRAN) == ESP_OK);                    /* INITIALIZED: before start */
    airngin_time_source_t s = AIRNGIN_TIME_SOURCE_UTC;
    assert(airngin_internal_time_wanted(&s) && s == AIRNGIN_TIME_SOURCE_TEHRAN);
    assert(airngin_start() == ESP_OK);                                                       /* wish survives start */
    assert(airngin_internal_time_wanted(&s) && s == AIRNGIN_TIME_SOURCE_TEHRAN);
    assert(airngin_time_subscribe(AIRNGIN_TIME_SOURCE_UTC) == ESP_OK);                       /* RUNNING: switch */
    assert(airngin_internal_time_wanted(&s) && s == AIRNGIN_TIME_SOURCE_UTC);
    {   /* latest cache: stored by the owner task, returned as a copy */
        airngin_time_info_t in = { .source = AIRNGIN_TIME_SOURCE_UTC, .year = 2026, .month = 11, .day = 10, .hour = 10, .minute = 15, .second = 30,
                                   .day_of_week = 3, .day_of_year = 314, .week_number = 46, .received_at_ms = 12345 };
        airngin_internal_time_store(&in);
        airngin_time_info_t out; memset(&out, 0, sizeof(out));
        assert(airngin_time_get_latest(&out) == ESP_OK && !memcmp(&in, &out, sizeof(in)));
        in.year = 1999;                                                                       /* caller copy is independent */
        assert(airngin_time_get_latest(&out) == ESP_OK && out.year == 2026);
    }
    assert(airngin_time_unsubscribe() == ESP_OK && !airngin_internal_time_wanted(&s));
    assert(airngin_time_unsubscribe() == ESP_OK);                                            /* idempotent */
    assert(airngin_time_get_latest(&t) == ESP_OK);                                           /* latest packet is kept */
    assert(airngin_stop() == ESP_OK);
    assert(airngin_time_subscribe(AIRNGIN_TIME_SOURCE_UTC) == ESP_OK);                       /* INITIALIZED after stop */
    assert(airngin_deinit() == ESP_OK);
    assert(!airngin_internal_time_wanted(&s));                                               /* forgotten by deinit */
    assert(airngin_time_get_latest(&t) == ESP_ERR_INVALID_STATE);

    /* ---------------- notifications ---------------- */
    mock_reset();
#if CONFIG_AIRNGIN_USE_AES && !CONFIG_AIRNGIN_NOTIFICATION_AES_CONFIRMED
    assert(airngin_send_notification_to_center("ERR01") == ESP_ERR_NOT_SUPPORTED);          /* the build mode is decided first */
#else
    assert(airngin_send_notification_to_center("ERR01") == ESP_ERR_INVALID_STATE);          /* UNINITIALIZED */
#endif
    init_ok();
    assert(airngin_start() == ESP_OK);
    assert(airngin_send_notification_to_center(NULL) == ESP_ERR_INVALID_ARG);
    assert(airngin_send_notification_to_center("") == ESP_ERR_INVALID_SIZE);
    assert(airngin_send_notification_to_center(long_code) == ESP_ERR_INVALID_SIZE);
    assert(airngin_send_notification_to_center("bad\ncode") == ESP_ERR_INVALID_ARG);        /* control character */
    assert(airngin_send_notification_to_center("bad\xC3(") == ESP_ERR_INVALID_ARG);         /* invalid UTF-8 */
    assert(airngin_send_notification_to_user("POOL_FULL", (airngin_notification_channel_t)21) == ESP_ERR_INVALID_ARG);
    assert(airngin_send_notification_to_user("POOL_FULL", (airngin_notification_channel_t)0) == ESP_ERR_INVALID_ARG);
    assert(mock_notify_calls == 0);                                                          /* nothing reached the runtime */

#if CONFIG_AIRNGIN_USE_AES && !CONFIG_AIRNGIN_NOTIFICATION_AES_CONFIRMED
    /* AES firmware, /AES notification topics NOT confirmed: never sends, never downgrades to plaintext */
    assert(airngin_send_notification_to_center("ERR01") == ESP_ERR_NOT_SUPPORTED);
    assert(airngin_send_notification_to_user("POOL_FULL", AIRNGIN_NOTIFICATION_SMS) == ESP_ERR_NOT_SUPPORTED);
    assert(airngin_send_sms_to_center("ERR01") == ESP_ERR_NOT_SUPPORTED);
    assert(airngin_send_push_to_user("POOL_FULL") == ESP_ERR_NOT_SUPPORTED);
    assert(mock_notify_calls == 0);
    assert(airngin_stop() == ESP_OK);
    puts("notification API tests passed (AES build, notification AES unconfirmed)");
#else
    assert(airngin_send_notification_to_center("ERR01") == ESP_OK);
    assert(mock_notify_calls == 1 && !mock_notify_user && !strcmp(mock_notify_code, "ERR01"));
    assert(airngin_send_notification_to_center(max_code) == ESP_OK && !strcmp(mock_notify_code, max_code));   /* exactly at the SDK limit */
    assert(airngin_send_notification_to_user("POOL_FULL", AIRNGIN_NOTIFICATION_SMS) == ESP_OK);
    assert(mock_notify_user && mock_notify_channel == 20 && !strcmp(mock_notify_code, "POOL_FULL"));
    assert(airngin_send_notification_to_user("POOL_FULL", AIRNGIN_NOTIFICATION_PUSH) == ESP_OK && mock_notify_channel == 30);
    /* wrappers delegate */
    int before = mock_notify_calls;
    assert(airngin_send_sms_to_center("C1") == ESP_OK && !mock_notify_user && mock_notify_calls == before + 1);
    assert(airngin_send_sms_to_user("C2") == ESP_OK && mock_notify_user && mock_notify_channel == 20);
    assert(airngin_send_push_to_user("C3") == ESP_OK && mock_notify_user && mock_notify_channel == 30 && !strcmp(mock_notify_code, "C3"));
    /* the caller's string is copied: the runtime got its own copy of the code */
    { char tmp[8] = "COPY1"; assert(airngin_send_notification_to_center(tmp) == ESP_OK); tmp[0] = 'X'; assert(!strcmp(mock_notify_code, "COPY1")); }
    /* runtime refusals are passed through unchanged */
    mock_notify_result = ESP_ERR_INVALID_STATE; assert(airngin_send_notification_to_center("ERR01") == ESP_ERR_INVALID_STATE);   /* MQTT not ready */
    mock_notify_result = ESP_ERR_NO_MEM;        assert(airngin_send_notification_to_user("X", AIRNGIN_NOTIFICATION_SMS) == ESP_ERR_NO_MEM);   /* queue full */
    mock_notify_result = ESP_OK;
    /* not RUNNING: refused before the runtime is asked */
    mock_stop_results[0] = ESP_ERR_TIMEOUT;
    assert(airngin_stop() == ESP_ERR_TIMEOUT);                                                /* STOPPING */
    before = mock_notify_calls;
    assert(airngin_send_notification_to_center("ERR01") == ESP_ERR_INVALID_STATE && mock_notify_calls == before);
    assert(airngin_stop() == ESP_OK);
    assert(airngin_send_notification_to_center("ERR01") == ESP_ERR_INVALID_STATE && mock_notify_calls == before);   /* INITIALIZED */
#if CONFIG_AIRNGIN_USE_AES
    puts("notification API tests passed (AES build, notification AES confirmed)");
#else
    puts("notification API tests passed (PLAIN build)");
#endif
#endif
    assert(airngin_deinit() == ESP_OK);
    return 0;
}
