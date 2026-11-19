#include "output.h"
#include "airngin.h"
#include "provisioning_button.h"
#include "airngin_test_console.h"
#include "esp_log.h"
#include "sdkconfig.h"
#include <string.h>

static const char *TAG = "gpio_switch";

#if CONFIG_AIRNGIN_DIAGNOSTIC_LOGS
/* Readable status snapshot built from the PUBLIC status API only. */
static void print_airngin_status(const char *title)
{
    airngin_status_t s = AIRNGIN_STATUS_INIT;
    if (airngin_get_status(&s) != ESP_OK) {
        ESP_LOGW(TAG, "%s: status unavailable", title);
        return;
    }
    static const char *const states[] = {"UNINITIALIZED", "INITIALIZED", "STARTING", "RUNNING", "STOPPING"};
    ESP_LOGI(TAG, "========== AirNgin Status (%s) ==========", title);
    ESP_LOGI(TAG, "Lifecycle             : %s", (unsigned)s.lifecycle < 5 ? states[s.lifecycle] : "?");
    ESP_LOGI(TAG, "Network mode          : %s", s.network_mode == AIRNGIN_NETWORK_EXTERNAL ? "EXTERNAL" : "MANAGED_WIFI");
    ESP_LOGI(TAG, "Network connected     : %s", s.network_connected ? "YES" : "NO");
    ESP_LOGI(TAG, "Clock trusted         : %s", s.clock_trusted ? "YES" : "NO");
    ESP_LOGI(TAG, "MQTT connected        : %s", s.mqtt_connected ? "YES" : "NO");
    ESP_LOGI(TAG, "MQTT ready            : %s", s.mqtt_ready ? "YES" : "NO");
    ESP_LOGI(TAG, "Ready                 : %s", s.ready ? "YES" : "NO");
    ESP_LOGI(TAG, "Credentials available : %s", s.credentials_available ? "YES" : "NO");
    ESP_LOGI(TAG, "Credentials rejected  : %s", s.credentials_rejected ? "YES" : "NO");
    ESP_LOGI(TAG, "Provisioning active   : %s", s.provisioning_active ? "YES" : "NO");
    ESP_LOGI(TAG, "RX dropped            : %u", (unsigned)s.rx_dropped);
    ESP_LOGI(TAG, "TX rejected           : %u", (unsigned)s.tx_rejected);
    ESP_LOGI(TAG, "TX failed             : %u", (unsigned)s.tx_failed);
    ESP_LOGI(TAG, "=============================================");
}
#else
#define print_airngin_status(title) ((void)0)
#endif

/* Runs on AirNgin's owner task. The command RESPONSE already reports the observed state. */
static esp_err_t handle_airngin_command(const airngin_command_t *command,
                                        airngin_command_result_t *result,
                                        void *user_ctx)
{
    (void)user_ctx;
    if (strcmp(command->key, "output") != 0) return ESP_ERR_NOT_SUPPORTED;

    esp_err_t err;
    if (strcmp(command->value, "on") == 0) {
        err = output_on();
    } else if (strcmp(command->value, "off") == 0) {
        err = output_off();
    } else {
        return ESP_ERR_INVALID_ARG;
    }

    /* Preserve the original sample behavior: publish observed logical state
     * even when the hardware guard rejected the requested write. */
    (void)err;
    return airngin_command_result_set(result, output_is_on() ? "on" : "off");
}

/* Runs on the owner task (runtime events) or the lifecycle caller (STARTED/STOPPED). Keep it short. */
static void handle_airngin_event(const airngin_event_data_t *event, void *user_ctx)
{
    (void)user_ctx;
    switch (event->type) {
    case AIRNGIN_EVENT_STARTED:
        ESP_LOGI(TAG, "AirNgin STARTED");
        break;
    case AIRNGIN_EVENT_NETWORK_CONNECTED:
        ESP_LOGI(TAG, "network connected");
        break;
    case AIRNGIN_EVENT_NETWORK_DISCONNECTED:
        ESP_LOGI(TAG, "network disconnected (reason=%d)", event->data.network.reason);
        break;
    case AIRNGIN_EVENT_MQTT_READY:
        print_airngin_status("MQTT ready");
        /* Unsolicited report: tell the server the current state once the session is ready.
         * (Non-blocking: it only queues; the owner task transmits.) */
        if (airngin_report("output", output_is_on() ? "on" : "off") != ESP_OK) {
            ESP_LOGW(TAG, "initial state report not queued");
        }
        break;
    case AIRNGIN_EVENT_MQTT_DISCONNECTED:
        ESP_LOGI(TAG, "MQTT down (reason=%d, discarded=%u)", event->data.mqtt.reason,
                 (unsigned)event->data.mqtt.tx_discarded);
        break;
    case AIRNGIN_EVENT_PROVISIONING_STARTED:
        ESP_LOGI(TAG, "provisioning panel open (SoftAP + HTTP)");
        break;
    case AIRNGIN_EVENT_PROVISIONING_SUCCESS:
        ESP_LOGI(TAG, "new profile saved; the device restarts shortly");
        break;
    case AIRNGIN_EVENT_PROVISIONING_STOPPED:
        ESP_LOGI(TAG, "provisioning panel closed");
        break;
    case AIRNGIN_EVENT_PROVISIONING_TIMEOUT:
        ESP_LOGI(TAG, "provisioning timed out; stored profile stays in use");
        break;
    case AIRNGIN_EVENT_PROVISIONING_CANCELLED:
        ESP_LOGI(TAG, "provisioning cancelled; previous configuration (if any) stays in use");
        break;
    case AIRNGIN_EVENT_TIME_RECEIVED:
        ESP_LOGI(TAG, "AirNgin time %s %04u-%02u-%02u %02u:%02u:%02u", event->data.time.source == AIRNGIN_TIME_SOURCE_TEHRAN ? "Tehran" : "UTC",
                 (unsigned)event->data.time.year, (unsigned)event->data.time.month, (unsigned)event->data.time.day,
                 (unsigned)event->data.time.hour, (unsigned)event->data.time.minute, (unsigned)event->data.time.second);
        break;
    case AIRNGIN_EVENT_DATABASE_RESULT:
        /* Strings are valid only inside this callback. The stored value is opaque application data. */
        ESP_LOGI(TAG, "Cloud Database result: op=%d request=%u status=%s http=%d server_success=%d key=%s value_len=%u",
                 (int)event->data.database.operation, (unsigned)event->data.database.request_id, esp_err_to_name(event->data.database.status),
                 event->data.database.http_status, (int)event->data.database.server_success, event->data.database.key,
                 (unsigned)event->data.database.value_len);
        break;
    case AIRNGIN_EVENT_PROVISIONING_FAILED:
        ESP_LOGW(TAG, "provisioning panel failed: %s", esp_err_to_name(event->error));
        break;
    default:
        break;
    }
#if CONFIG_AIRNGIN_SERIAL_TEST_CONSOLE
    airngin_test_console_handle_event(event);
#endif
}

void app_main(void)
{
    const esp_err_t output_result = output_initialize();
    if (output_result != ESP_OK) {
        ESP_LOGW(TAG, "Output disabled: %s", esp_err_to_name(output_result));
    }

    airngin_config_t config = AIRNGIN_CONFIG_DEFAULT();
    /* Managed Wi-Fi: AirNgin owns Wi-Fi, SNTP and the provisioning panel. This is REQUIRED for the
     * provisioning button: airngin_request_provisioning() returns ESP_ERR_NOT_SUPPORTED in EXTERNAL mode. */
    config.network_mode = AIRNGIN_NETWORK_MANAGED_WIFI;
    config.provisioning_label = "GpioSwitch";
    config.command_handler = handle_airngin_command;
    config.event_handler = handle_airngin_event;

    ESP_LOGI(TAG, "Starting AirNgin in MANAGED_WIFI mode");
    esp_err_t err = airngin_init(&config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "airngin_init failed: %s", esp_err_to_name(err));
        return;
    }
    err = airngin_start();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "airngin_start failed: %s", esp_err_to_name(err));
        return;
    }

#if CONFIG_AIRNGIN_SERIAL_TEST_CONSOLE
    err = airngin_test_console_start();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "AirNgin test console not started: %s", esp_err_to_name(err));
    }
#endif

    /* ---- Manual hardware tests (there is no console in this app; uncomment ONE line, rebuild, flash) ------------------
     * Time feed (free): the server broadcasts about every 5 minutes, so the first AirNgin-time log can take that long.
     *     airngin_time_subscribe(AIRNGIN_TIME_SOURCE_UTC);       // <project>/Time
     *     airngin_time_subscribe(AIRNGIN_TIME_SOURCE_TEHRAN);    // <project>/Time/Tehran
     *     airngin_time_unsubscribe();
     * Cloud Database (HTTPS API, needs CONFIG_AIRNGIN_ENABLE_CLOUD_DATABASE=y; it can be BILLED, up to 5 records per device,
     * key = 1..20 letters/digits). One request at a time; the outcome arrives in AIRNGIN_EVENT_DATABASE_RESULT. Use TEST data only:
     *     // airngin_database_set("testKey1", "test-value", NULL);     // creates or updates
     *     // airngin_database_get("testKey1", NULL);
     *     // airngin_database_delete("testKey1", NULL);
     * Paid services - NEVER enable automatically. They can be charged to your AirNgin wallet; call them from your own
     * explicit trigger once airngin_is_ready(), with message codes configured in the AirNgin panel:
     *     // airngin_send_notification_to_center("TEST_CODE");
     *     // airngin_send_notification_to_user("TEST_CODE", AIRNGIN_NOTIFICATION_SMS);
     *     // airngin_send_notification_to_user("TEST_CODE", AIRNGIN_NOTIFICATION_PUSH);
     * ----------------------------------------------------------------------------------------------------------------- */

    /* The application owns the button. AirNgin keeps running: nothing here ever stops or de-inits it. */
    err = provisioning_button_start();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "provisioning button not available: %s", esp_err_to_name(err));
    }

    print_airngin_status("after start");
    /* Status snapshot (non-blocking). */
    airngin_status_t status = AIRNGIN_STATUS_INIT;
    if (airngin_get_status(&status) == ESP_OK) {
        ESP_LOGI(TAG, "lifecycle=%d credentials=%d ready=%d", (int)status.lifecycle,
                 (int)status.credentials_available, (int)status.ready);
    }
}
