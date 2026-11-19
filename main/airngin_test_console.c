// DEVELOPMENT-ONLY AIRNGIN SDK TEST CONSOLE.
// MAY INVOKE PAID SERVICES. NEVER ENABLE IN PRODUCTION.

#include "airngin_test_console.h"
#include "airngin_test_console_parser.h"

#include "airngin_version.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TEST_CONSOLE_STACK_SIZE 8192U
#define TEST_CONSOLE_EVENT_DEPTH 8U
#define TEST_CONSOLE_MQTT_PORT 8883U
#define TEST_CONSOLE_DB_MESSAGE_MAX 160U
#if CONFIG_AIRNGIN_ENABLE_CLOUD_DATABASE
#define TEST_CONSOLE_LINE_SIZE (CONFIG_AIRNGIN_DATABASE_VALUE_MAX + 80U)
#define TEST_CONSOLE_DB_VALUE_MAX CONFIG_AIRNGIN_DATABASE_VALUE_MAX
#else
#define TEST_CONSOLE_LINE_SIZE (AIRNGIN_COMMAND_VALUE_MAX + 80U)
#define TEST_CONSOLE_DB_VALUE_MAX 0U
#endif

typedef struct {
    airngin_event_t type;
    esp_err_t error;
    union {
        struct { int reason; uint32_t discarded; } mqtt;
        airngin_time_info_t time;
        struct {
            airngin_database_operation_t operation;
            uint32_t request_id;
            esp_err_t status;
            int http_status;
            bool server_success;
            size_t value_len;
            char key[AIRNGIN_DATABASE_KEY_MAX + 1U];
            char message[TEST_CONSOLE_DB_MESSAGE_MAX + 1U];
        } database;
    } data;
    char value[];
} queued_event_t;

static QueueHandle_t event_queue;

static void copy_text(char *out, size_t capacity, const char *text)
{
    if (capacity == 0U) return;
    if (text == NULL) {
        out[0] = '\0';
        return;
    }
    const size_t n = strnlen(text, capacity - 1U);
    memcpy(out, text, n);
    out[n] = '\0';
}

static const char *lifecycle_name(airngin_state_t state)
{
    static const char *const names[] = {"UNINITIALIZED", "INITIALIZED", "STARTING", "RUNNING", "STOPPING"};
    return (unsigned)state < sizeof(names) / sizeof(names[0]) ? names[state] : "UNKNOWN";
}

static const char *network_mode_name(airngin_network_mode_t mode)
{
    return mode == AIRNGIN_NETWORK_EXTERNAL ? "EXTERNAL" : "MANAGED_WIFI";
}

static void print_help(void)
{
    printf("\n==================================================\n"
           "AIRNGIN SDK TEST CONSOLE\n"
           "==================================================\n\n"
           "General:\n"
           "  help\n"
           "  status\n\n"
           "Data:\n"
           "  publish <key> <value>\n"
           "  report <key> <value>\n\n");
#if CONFIG_AIRNGIN_ENABLE_CLOUD_DATABASE
    printf("Cloud Database:\n"
           "  db set <key> <value>\n"
           "  db get <key>\n"
           "  db delete <key>\n\n");
#endif
    printf("Messaging:\n"
           "  sms center <code>\n"
           "  sms user <code>\n"
           "  push user <code>\n\n"
           "Time:\n"
           "  time utc\n"
           "  time tehran\n"
           "  time show\n"
           "  time off\n\n"
           "MQTT transport:\n"
           "  mqtt tls status\n");
#if CONFIG_AIRNGIN_ALLOW_INSECURE_MQTT_TEST
    printf("  mqtt tls on      [TEST ONLY]\n"
           "  mqtt tls off     [TEST ONLY]\n");
#endif
    printf("\nProvisioning:\n"
           "  prov status\n"
           "  prov start\n"
           "  prov cancel\n\n"
           "==================================================\n");
}

static bool status_snapshot(airngin_status_t *status)
{
    *status = (airngin_status_t)AIRNGIN_STATUS_INIT;
    const esp_err_t result = airngin_get_status(status);
    if (result != ESP_OK) printf("Status API result: %s\n", esp_err_to_name(result));
    return result == ESP_OK;
}

static void print_status(void)
{
    airngin_status_t s;
    if (!status_snapshot(&s)) return;
    printf("\nAirNgin SDK Status\n"
           "------------------\n"
           "SDK version           : %s\n"
           "Lifecycle             : %s\n"
           "Network mode          : %s\n"
           "Network connected     : %s\n"
           "Clock trusted         : %s\n"
           "MQTT connected        : %s\n"
           "MQTT ready            : %s\n"
           "AirNgin ready         : %s\n"
           "Credentials available : %s\n"
           "Credentials rejected  : %s\n"
           "Provisioning active   : %s\n"
           "AES mode              : %s\n"
           "TLS mode              : ENABLED\n"
           "RX dropped            : %u\n"
           "TX rejected           : %u\n"
           "TX failed             : %u\n",
           AIRNGIN_VERSION_STRING, lifecycle_name(s.lifecycle), network_mode_name(s.network_mode),
           s.network_connected ? "YES" : "NO", s.clock_trusted ? "YES" : "NO",
           s.mqtt_connected ? "YES" : "NO", s.mqtt_ready ? "YES" : "NO", s.ready ? "YES" : "NO",
           s.credentials_available ? "YES" : "NO", s.credentials_rejected ? "YES" : "NO",
           s.provisioning_active ? "YES" : "NO",
#if CONFIG_AIRNGIN_USE_AES
           "AES"
#else
           "PLAIN"
#endif
           , (unsigned)s.rx_dropped, (unsigned)s.tx_rejected, (unsigned)s.tx_failed);
}

static void print_api_result(const char *label, esp_err_t result)
{
    printf("%s: %s (0x%x)\n", label, esp_err_to_name(result), (unsigned)result);
}

static void execute_data(const airngin_test_command_t *cmd, bool report)
{
    const esp_err_t result = report ? airngin_report(cmd->arg1, cmd->arg2) : airngin_publish(cmd->arg1, cmd->arg2);
    printf("\nCOMMAND: %s\nKey       : %s\nValue     : %s\n",
           report ? "REPORT" : "PUBLISH", cmd->arg1, cmd->arg2);
    print_api_result("API result", result);
}

static void execute_database(const airngin_test_command_t *cmd)
{
#if CONFIG_AIRNGIN_ENABLE_CLOUD_DATABASE
    uint32_t request_id = 0U;
    esp_err_t result;
    const char *operation;
    if (cmd->kind == ATC_CMD_DB_SET) {
        operation = "SET";
        result = airngin_database_set(cmd->arg1, cmd->arg2, &request_id);
    } else if (cmd->kind == ATC_CMD_DB_GET) {
        operation = "GET";
        result = airngin_database_get(cmd->arg1, &request_id);
    } else {
        operation = "DELETE";
        result = airngin_database_delete(cmd->arg1, &request_id);
    }
    printf("\nDATABASE %s REQUEST\nKey        : %s\n", operation, cmd->arg1);
    if (cmd->kind == ATC_CMD_DB_SET) printf("Value      : %s\n", cmd->arg2);
    printf("Request ID : %u\n", (unsigned)request_id);
    print_api_result("API result ", result);
    if (result == ESP_OK) printf("Waiting asynchronously for DATABASE_RESULT...\n");
#else
    (void)cmd;
    printf("Cloud Database is unavailable in this build.\n");
#endif
}

static void execute_message(const airngin_test_command_t *cmd)
{
    const bool center = cmd->kind == ATC_CMD_SMS_CENTER;
    const bool sms = cmd->kind != ATC_CMD_PUSH_USER;
    const esp_err_t result = center
        ? airngin_send_notification_to_center(cmd->arg1)
        : airngin_send_notification_to_user(cmd->arg1, sms ? AIRNGIN_NOTIFICATION_SMS : AIRNGIN_NOTIFICATION_PUSH);
    printf("\nMESSAGE TEST\nTarget     : %s\n", center ? "CENTER / PRODUCER" : "DEVICE OWNER");
    if (!center) printf("Channel    : %s\nType       : %d (%s encoding)\n", sms ? "SMS" : "PUSH", sms ? 20 : 30,
#if CONFIG_AIRNGIN_NOTIFICATION_TYPE_AS_STRING
                        "STRING"
#else
                        "NUMBER"
#endif
    );
    printf("Code       : %s\n", cmd->arg1);
    print_api_result("API result ", result);
    printf("NOTE: ESP_OK means accepted by SDK, not confirmed delivery.\n");
}

static void print_time(const airngin_time_info_t *time)
{
    printf("AirNgin time\n"
           "Source         : %s\n"
           "Date           : %04u-%02u-%02u\n"
           "Time           : %02u:%02u:%02u\n"
           "Day of week    : %u\n"
           "Day of year    : %u\n"
           "Week number    : %u\n"
           "Received at ms : %lld\n",
           time->source == AIRNGIN_TIME_SOURCE_TEHRAN ? "TEHRAN" : "UTC",
           (unsigned)time->year, (unsigned)time->month, (unsigned)time->day,
           (unsigned)time->hour, (unsigned)time->minute, (unsigned)time->second,
           (unsigned)time->day_of_week, (unsigned)time->day_of_year,
           (unsigned)time->week_number, (long long)time->received_at_ms);
}

static void execute_time(airngin_test_command_kind_t kind)
{
    if (kind == ATC_CMD_TIME_SHOW) {
        airngin_time_info_t time;
        const esp_err_t result = airngin_time_get_latest(&time);
        if (result == ESP_ERR_NOT_FOUND) printf("No AirNgin time packet received yet.\n");
        else if (result != ESP_OK) print_api_result("API result", result);
        else print_time(&time);
        return;
    }
    const esp_err_t result = kind == ATC_CMD_TIME_OFF ? airngin_time_unsubscribe()
        : airngin_time_subscribe(kind == ATC_CMD_TIME_UTC ? AIRNGIN_TIME_SOURCE_UTC : AIRNGIN_TIME_SOURCE_TEHRAN);
    print_api_result("API result", result);
}

static void execute_provisioning(airngin_test_command_kind_t kind)
{
    if (kind == ATC_CMD_PROV_STATUS) {
        airngin_status_t s;
        if (status_snapshot(&s)) {
            printf("Provisioning active : %s\nNetwork mode        : %s\n",
                   s.provisioning_active ? "YES" : "NO", network_mode_name(s.network_mode));
        }
        return;
    }
    const esp_err_t result = kind == ATC_CMD_PROV_START
        ? airngin_request_provisioning() : airngin_cancel_provisioning();
    print_api_result("API result", result);
}

static void print_tls_status(void)
{
    printf("\nMQTT transport security\n"
           "-----------------------\n"
           "TLS enabled : YES\n"
           "Port        : %u\n"
           "AES mode    : %s\n\n"
           "TLS is transport security.\n"
           "AES is AirNgin application-layer encryption.\n",
           TEST_CONSOLE_MQTT_PORT,
#if CONFIG_AIRNGIN_USE_AES
           "AES"
#else
           "PLAIN"
#endif
    );
}

static void execute_tls(airngin_test_command_kind_t kind)
{
    if (kind == ATC_CMD_MQTT_TLS_STATUS) {
        print_tls_status();
        return;
    }
#if CONFIG_AIRNGIN_ALLOW_INSECURE_MQTT_TEST
    if (kind == ATC_CMD_MQTT_TLS_ON) {
        printf("Canonical verified TLS is already enabled.\n");
        print_api_result("API result", ESP_OK);
    } else {
        print_api_result("API result", ESP_ERR_NOT_SUPPORTED);
        printf("Server-side plaintext MQTT endpoint is not confirmed.\n"
               "WARNING: Application-layer AES does not replace TLS transport security.\n");
    }
#else
    (void)kind;
    printf("Insecure MQTT test commands are unavailable in this build.\n");
    print_api_result("API result", ESP_ERR_NOT_SUPPORTED);
#endif
}

static void execute_command(airngin_test_command_t *cmd)
{
    const bool available = airngin_test_console_command_available(
        cmd->kind,
#if CONFIG_AIRNGIN_ENABLE_CLOUD_DATABASE
        true,
#else
        false,
#endif
#if CONFIG_AIRNGIN_ALLOW_INSECURE_MQTT_TEST
        true
#else
        false
#endif
    );
    if (!available) {
        if (cmd->kind == ATC_CMD_DB_SET || cmd->kind == ATC_CMD_DB_GET || cmd->kind == ATC_CMD_DB_DELETE) {
            printf("Cloud Database is unavailable in this build.\n");
        } else {
            printf("Insecure MQTT test commands are unavailable in this build.\n");
            print_api_result("API result", ESP_ERR_NOT_SUPPORTED);
        }
        return;
    }
    switch (cmd->kind) {
    case ATC_CMD_HELP: print_help(); break;
    case ATC_CMD_STATUS: print_status(); break;
    case ATC_CMD_PUBLISH: execute_data(cmd, false); break;
    case ATC_CMD_REPORT: execute_data(cmd, true); break;
    case ATC_CMD_DB_SET: case ATC_CMD_DB_GET: case ATC_CMD_DB_DELETE: execute_database(cmd); break;
    case ATC_CMD_SMS_CENTER: case ATC_CMD_SMS_USER: case ATC_CMD_PUSH_USER: execute_message(cmd); break;
    case ATC_CMD_TIME_UTC: case ATC_CMD_TIME_TEHRAN: case ATC_CMD_TIME_SHOW: case ATC_CMD_TIME_OFF: execute_time(cmd->kind); break;
    case ATC_CMD_PROV_STATUS: case ATC_CMD_PROV_START: case ATC_CMD_PROV_CANCEL: execute_provisioning(cmd->kind); break;
    case ATC_CMD_MQTT_TLS_STATUS: case ATC_CMD_MQTT_TLS_ON: case ATC_CMD_MQTT_TLS_OFF: execute_tls(cmd->kind); break;
    default: break;
    }
}

static void print_queued_event(const queued_event_t *event)
{
    switch (event->type) {
    case AIRNGIN_EVENT_MQTT_READY:
        printf("EVENT: MQTT_READY\n");
        break;
    case AIRNGIN_EVENT_MQTT_DISCONNECTED:
        printf("EVENT: MQTT_DISCONNECTED reason=%d discarded=%u\n",
               event->data.mqtt.reason, (unsigned)event->data.mqtt.discarded);
        break;
    case AIRNGIN_EVENT_TIME_RECEIVED:
        printf("EVENT: TIME_RECEIVED\n");
        print_time(&event->data.time);
        break;
    case AIRNGIN_EVENT_DATABASE_RESULT:
        printf("EVENT: DATABASE_RESULT\n"
               "Operation      : %d\nRequest ID     : %u\nSDK result     : %s\n"
               "HTTP status    : %d\nServer success : %s\nKey            : %s\n",
               (int)event->data.database.operation, (unsigned)event->data.database.request_id,
               esp_err_to_name(event->data.database.status), event->data.database.http_status,
               event->data.database.server_success ? "YES" : "NO", event->data.database.key);
        if (event->data.database.value_len > 0U) printf("Value          : %s\n", event->value);
        if (event->data.database.message[0] != '\0') printf("Message        : %s\n", event->data.database.message);
        break;
    case AIRNGIN_EVENT_PROVISIONING_STARTED: printf("EVENT: PROVISIONING_STARTED\n"); break;
    case AIRNGIN_EVENT_PROVISIONING_STOPPED: printf("EVENT: PROVISIONING_STOPPED\n"); break;
    case AIRNGIN_EVENT_PROVISIONING_SUCCESS: printf("EVENT: PROVISIONING_SUCCESS\n"); break;
    case AIRNGIN_EVENT_PROVISIONING_CANCELLED: printf("EVENT: PROVISIONING_CANCELLED\n"); break;
    case AIRNGIN_EVENT_PROVISIONING_TIMEOUT: printf("EVENT: PROVISIONING_TIMEOUT\n"); break;
    case AIRNGIN_EVENT_PROVISIONING_FAILED:
        printf("EVENT: PROVISIONING_FAILED error=%s\n", esp_err_to_name(event->error));
        break;
    default: break;
    }
}

static bool drain_events(void)
{
    bool printed = false;
    queued_event_t *event;
    while (event_queue && xQueueReceive(event_queue, &event, 0) == pdTRUE) {
        if (!printed) printf("\n");
        print_queued_event(event);
        free(event);
        printed = true;
    }
    return printed;
}

static void test_console_task(void *argument)
{
    (void)argument;
    char *line = malloc(TEST_CONSOLE_LINE_SIZE);
    if (line == NULL) {
        printf("AirNgin test console failed: no memory\n");
        vTaskDelete(NULL);
    }
    size_t used = 0U;
    bool discard = false;

    print_help();
    printf("\nWARNING:\n"
           "Some AirNgin SMS/notification operations may consume wallet credit.\n"
           "Commands are executed only when explicitly entered.\n");
#if CONFIG_AIRNGIN_ALLOW_INSECURE_MQTT_TEST
    printf("##################################################\n"
           "DANGEROUS: INSECURE MQTT TEST COMMANDS COMPILED IN\n"
           "Plaintext server support is NOT confirmed.\n"
           "DO NOT USE THIS BUILD IN PRODUCTION.\n"
           "##################################################\n");
#endif
    printf("airngin> ");
    fflush(stdout);

    for (;;) {
        if (drain_events()) {
            printf("airngin> ");
            fflush(stdout);
        }
        if (!fgets(line + used, TEST_CONSOLE_LINE_SIZE - used, stdin)) {
            clearerr(stdin);
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }
        const size_t received = strlen(line + used);
        const bool complete = memchr(line + used, '\n', received) || memchr(line + used, '\r', received);
        used += received;
        if (!complete) {
            if (used < TEST_CONSOLE_LINE_SIZE - 1U) continue;
            used = 0U;
            discard = true;
            continue;
        }
        if (discard) {
            discard = false;
            used = 0U;
            printf("Input too long. Type 'help'.\nairngin> ");
            fflush(stdout);
            continue;
        }
        while (used > 0U && (line[used - 1U] == '\n' || line[used - 1U] == '\r')) line[--used] = '\0';

        airngin_test_command_t command;
        const airngin_test_parse_result_t parsed = airngin_test_console_parse(line, &command);
        if (parsed == ATC_PARSE_OK) execute_command(&command);
        else if (parsed == ATC_PARSE_UNKNOWN) {
            printf("Unknown command: %s\nType 'help' for available commands.\n", command.unknown);
        } else if (parsed == ATC_PARSE_USAGE) {
            printf("Usage: %s\n", command.usage ? command.usage : "help");
        } else if (parsed == ATC_PARSE_OVERSIZED) {
            printf("Input too long. Type 'help'.\n");
        }
        used = 0U;
        printf("airngin> ");
        fflush(stdout);
    }
}

esp_err_t airngin_test_console_start(void)
{
    if (event_queue != NULL) return ESP_ERR_INVALID_STATE;
    event_queue = xQueueCreate(TEST_CONSOLE_EVENT_DEPTH, sizeof(queued_event_t *));
    if (event_queue == NULL) return ESP_ERR_NO_MEM;
    if (xTaskCreate(test_console_task, "airngin_console", TEST_CONSOLE_STACK_SIZE,
                    NULL, tskIDLE_PRIORITY + 1U, NULL) != pdPASS) {
        vQueueDelete(event_queue);
        event_queue = NULL;
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

void airngin_test_console_handle_event(const airngin_event_data_t *event)
{
    if (event == NULL || event_queue == NULL) return;
    switch (event->type) {
    case AIRNGIN_EVENT_MQTT_READY: case AIRNGIN_EVENT_MQTT_DISCONNECTED:
    case AIRNGIN_EVENT_TIME_RECEIVED: case AIRNGIN_EVENT_DATABASE_RESULT:
    case AIRNGIN_EVENT_PROVISIONING_STARTED: case AIRNGIN_EVENT_PROVISIONING_STOPPED:
    case AIRNGIN_EVENT_PROVISIONING_SUCCESS: case AIRNGIN_EVENT_PROVISIONING_CANCELLED:
    case AIRNGIN_EVENT_PROVISIONING_TIMEOUT: case AIRNGIN_EVENT_PROVISIONING_FAILED:
        break;
    default:
        return;
    }

    size_t value_len = 0U;
    if (event->type == AIRNGIN_EVENT_DATABASE_RESULT && event->data.database.value != NULL) {
        value_len = event->data.database.value_len;
        if (value_len > TEST_CONSOLE_DB_VALUE_MAX) value_len = TEST_CONSOLE_DB_VALUE_MAX;
    }
    queued_event_t *copy = calloc(1U, sizeof(*copy) + value_len + 1U);
    if (copy == NULL) return;
    copy->type = event->type;
    copy->error = event->error;
    if (event->type == AIRNGIN_EVENT_MQTT_DISCONNECTED) {
        copy->data.mqtt.reason = event->data.mqtt.reason;
        copy->data.mqtt.discarded = event->data.mqtt.tx_discarded;
    } else if (event->type == AIRNGIN_EVENT_TIME_RECEIVED) {
        copy->data.time = event->data.time;
    } else if (event->type == AIRNGIN_EVENT_DATABASE_RESULT) {
        copy->data.database.operation = event->data.database.operation;
        copy->data.database.request_id = event->data.database.request_id;
        copy->data.database.status = event->data.database.status;
        copy->data.database.http_status = event->data.database.http_status;
        copy->data.database.server_success = event->data.database.server_success;
        copy->data.database.value_len = value_len;
        copy_text(copy->data.database.key, sizeof(copy->data.database.key), event->data.database.key);
        copy_text(copy->data.database.message, sizeof(copy->data.database.message), event->data.database.message);
        if (value_len > 0U) memcpy(copy->value, event->data.database.value, value_len);
        copy->value[value_len] = '\0';
    }
    if (xQueueSend(event_queue, &copy, 0) != pdTRUE) free(copy);
}
