#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../../../main/airngin_test_console_parser.h"

static airngin_test_command_t parse_ok(const char *text, airngin_test_command_kind_t expected)
{
    static char line[AIRNGIN_TEST_CONSOLE_PARSE_MAX + 2U];
    strcpy(line, text);
    airngin_test_command_t command;
    assert(airngin_test_console_parse(line, &command) == ATC_PARSE_OK);
    assert(command.kind == expected);
    return command;
}

int main(void)
{
    (void)parse_ok("help", ATC_CMD_HELP);
    (void)parse_ok("status", ATC_CMD_STATUS);
    airngin_test_command_t c = parse_ok("publish temperature 25", ATC_CMD_PUBLISH);
    assert(!strcmp(c.arg1, "temperature") && !strcmp(c.arg2, "25"));
    c = parse_ok("report message \"door opened\"", ATC_CMD_REPORT);
    assert(!strcmp(c.arg1, "message") && !strcmp(c.arg2, "door opened"));
    c = parse_ok("db set greeting \"hello world\"", ATC_CMD_DB_SET);
    assert(!strcmp(c.arg1, "greeting") && !strcmp(c.arg2, "hello world"));
    (void)parse_ok("db get test1", ATC_CMD_DB_GET);
    (void)parse_ok("db delete test1", ATC_CMD_DB_DELETE);
    (void)parse_ok("sms center 1002", ATC_CMD_SMS_CENTER);
    (void)parse_ok("sms user 1002", ATC_CMD_SMS_USER);
    (void)parse_ok("push user 1002", ATC_CMD_PUSH_USER);
    (void)parse_ok("time utc", ATC_CMD_TIME_UTC);
    (void)parse_ok("time tehran", ATC_CMD_TIME_TEHRAN);
    (void)parse_ok("time show", ATC_CMD_TIME_SHOW);
    (void)parse_ok("time off", ATC_CMD_TIME_OFF);
    (void)parse_ok("prov status", ATC_CMD_PROV_STATUS);
    (void)parse_ok("prov start", ATC_CMD_PROV_START);
    (void)parse_ok("prov cancel", ATC_CMD_PROV_CANCEL);
    (void)parse_ok("mqtt tls status", ATC_CMD_MQTT_TLS_STATUS);
    (void)parse_ok("mqtt tls on", ATC_CMD_MQTT_TLS_ON);
    (void)parse_ok("mqtt tls off", ATC_CMD_MQTT_TLS_OFF);
    assert(airngin_test_console_command_available(ATC_CMD_DB_GET, false, false) == false);
    assert(airngin_test_console_command_available(ATC_CMD_DB_GET, true, false) == true);
    assert(airngin_test_console_command_available(ATC_CMD_MQTT_TLS_OFF, true, false) == false);
    assert(airngin_test_console_command_available(ATC_CMD_MQTT_TLS_OFF, true, true) == true);

    char empty[] = "";
    assert(airngin_test_console_parse(empty, &c) == ATC_PARSE_EMPTY);
    char malformed[] = "db set onlykey";
    assert(airngin_test_console_parse(malformed, &c) == ATC_PARSE_USAGE);
    char unknown[] = "xyz";
    assert(airngin_test_console_parse(unknown, &c) == ATC_PARSE_UNKNOWN);
    assert(!strcmp(c.unknown, "xyz"));

    char *oversized = malloc(AIRNGIN_TEST_CONSOLE_PARSE_MAX + 2U);
    assert(oversized != NULL);
    memset(oversized, 'x', AIRNGIN_TEST_CONSOLE_PARSE_MAX + 1U);
    oversized[AIRNGIN_TEST_CONSOLE_PARSE_MAX + 1U] = '\0';
    assert(airngin_test_console_parse(oversized, &c) == ATC_PARSE_OVERSIZED);
    free(oversized);

    /* Parsing is side-effect free: one parsed paid command represents one dispatch only. */
    c = parse_ok("sms user 1002", ATC_CMD_SMS_USER);
    assert(c.kind == ATC_CMD_SMS_USER && !strcmp(c.arg1, "1002"));
    puts("unified test-console parser tests passed");
    return 0;
}
