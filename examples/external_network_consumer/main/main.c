/*
 * AirNgin in AIRNGIN_NETWORK_EXTERNAL mode - the APPLICATION owns the network.
 *
 *   Application                                   AirNgin (EXTERNAL)
 *   -----------                                   ------------------
 *   NVS, esp_netif, default event loop            MQTT client, TLS
 *   Wi-Fi driver, STA netif, connect/reconnect    AirNgin protocol
 *   SNTP / time                                   RX/TX queues, command handling
 *   Wi-Fi + IP events  --set_connected(bool)-->   publish / report, callbacks
 *
 * AirNgin never touches Wi-Fi, netifs, SNTP, an HTTP server or NVS in this mode, and there is no AirNgin
 * provisioning panel in this mode. Cloud credentials come from
 * Kconfig placeholders (menuconfig -> "AirNgin external-network example"); never commit real ones.
 *
 * Time: AirNgin only OBSERVES whether the system clock is plausible. While the network is up but the clock is not
 * yet set, AirNgin does not start TLS; once this application's SNTP has set the clock, AirNgin starts MQTT by itself
 * (no fake network edge is needed).
 *
 * The example runs forever: nothing here stops or de-initializes AirNgin.
 */
#include <string.h>

#include "airngin.h"

#include "esp_err.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_wifi.h"
#include "nvs_flash.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "ext_app";            /* the application's own logs */
static const char *TAG_AG = "airngin_event";   /* AirNgin events delivered to the application */

/* Set by AirNgin's event callback (owner task); acted on by the application's own task. */
static volatile bool s_credentials_rejected;
static TaskHandle_t s_credential_task;

/* ------------------------------------------------------------------------------------------------------------ */
/* Application-owned Wi-Fi: events -> AirNgin connectivity notification                                          */
/* ------------------------------------------------------------------------------------------------------------ */

/*
 * Runs on the ESP-IDF event-loop task. airngin_external_network_set_connected() is non-blocking and safe here.
 * Nothing in this callback stops AirNgin, waits, or fetches credentials.
 */
static void network_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    esp_err_t err = ESP_OK;

    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        ESP_LOGI(TAG, "Wi-Fi STA started: connecting");
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        const wifi_event_sta_disconnected_t *d = data;
        ESP_LOGW(TAG, "Wi-Fi disconnected (reason %d): telling AirNgin, reconnecting", d ? (int)d->reason : -1);
        err = airngin_external_network_set_connected(false);
        esp_wifi_connect();                              /* the APPLICATION reconnects; AirNgin never does */
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *g = data;
        if (g) ESP_LOGI(TAG, "got IP " IPSTR ": telling AirNgin the network is up", IP2STR(&g->ip_info.ip));
        err = airngin_external_network_set_connected(true);
    } else if (base == IP_EVENT && id == IP_EVENT_STA_LOST_IP) {
        ESP_LOGW(TAG, "lost IP: telling AirNgin the network is down");
        err = airngin_external_network_set_connected(false);
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "airngin_external_network_set_connected failed: %s", esp_err_to_name(err));
    }
}

/* Application-owned time: AirNgin only watches the resulting system clock. */
static void time_synchronized(struct timeval *tv)
{
    ESP_LOGI(TAG, "SNTP synchronized (epoch %lld): AirNgin may now start TLS/MQTT on its own", (long long)tv->tv_sec);
}

/* ------------------------------------------------------------------------------------------------------------ */
/* AirNgin callbacks                                                                                             */
/* ------------------------------------------------------------------------------------------------------------ */

/* Generic example command handler: no device-specific logic. Runs on AirNgin's owner task. */
static esp_err_t on_command(const airngin_command_t *command, airngin_command_result_t *result, void *ctx)
{
    (void)ctx;
    ESP_LOGI(TAG, "command key=%s value=%s", command->key, command->value);
    return airngin_command_result_set(result, "ok");
}

/*
 * AirNgin events. Runs on AirNgin's owner task (STARTED/STOPPED on the lifecycle caller's task). Keep it short and
 * never call airngin_stop()/airngin_deinit() from here (they return ESP_ERR_INVALID_STATE on the owner task).
 */
static void on_airngin_event(const airngin_event_data_t *event, void *ctx)
{
    (void)ctx;
    switch (event->type) {
    case AIRNGIN_EVENT_STARTED:
        ESP_LOGI(TAG_AG, "STARTED (EXTERNAL network mode: this application owns Wi-Fi and time)");
        break;
    case AIRNGIN_EVENT_NETWORK_CONNECTED:
        ESP_LOGI(TAG_AG, "NETWORK_CONNECTED (reported by this application, source=%s)",
                 event->data.network.source == AIRNGIN_NETWORK_SOURCE_EXTERNAL ? "EXTERNAL" : "MANAGED_WIFI");
        break;
    case AIRNGIN_EVENT_NETWORK_DISCONNECTED:
        ESP_LOGW(TAG_AG, "NETWORK_DISCONNECTED");
        break;
    case AIRNGIN_EVENT_MQTT_READY:
        ESP_LOGI(TAG_AG, "MQTT_READY");
        /* One simple, non-blocking report per ready session (it only queues; AirNgin's owner task transmits). */
        if (airngin_report("example", "external-network") != ESP_OK) {
            ESP_LOGW(TAG_AG, "report not queued");
        }
        break;
    case AIRNGIN_EVENT_TIME_RECEIVED:
        /* AirNgin server time (a feed, NOT the TLS bootstrap clock). received_at_ms is this device's own monotonic clock. */
        ESP_LOGI(TAG_AG, "AirNgin time %s %04u-%02u-%02u %02u:%02u:%02u (dow=%u doy=%u week=%u)",
                 event->data.time.source == AIRNGIN_TIME_SOURCE_TEHRAN ? "Tehran" : "UTC", (unsigned)event->data.time.year,
                 (unsigned)event->data.time.month, (unsigned)event->data.time.day, (unsigned)event->data.time.hour,
                 (unsigned)event->data.time.minute, (unsigned)event->data.time.second, (unsigned)event->data.time.day_of_week,
                 (unsigned)event->data.time.day_of_year, (unsigned)event->data.time.week_number);
        break;
    case AIRNGIN_EVENT_DATABASE_RESULT:
        /* Cloud Database (HTTPS API, optional, can be billed): never started by this example. */
        ESP_LOGI(TAG_AG, "Cloud Database result op=%d status=%s http=%d", (int)event->data.database.operation,
                 esp_err_to_name(event->data.database.status), event->data.database.http_status);
        break;
    case AIRNGIN_EVENT_MQTT_DISCONNECTED:
        ESP_LOGW(TAG_AG, "MQTT_DISCONNECTED (reason %d, %u queued publishes discarded)", event->data.mqtt.reason,
                 (unsigned)event->data.mqtt.tx_discarded);
        break;
    case AIRNGIN_EVENT_CREDENTIALS_REJECTED:
        /* AirNgin is now suspended (no retry storm). Do the slow part - obtaining corrected credentials - in an
         * application task, not in this callback. */
        ESP_LOGE(TAG_AG, "CREDENTIALS_REJECTED (broker code %d)", event->data.mqtt.reason);
        s_credentials_rejected = true;
        if (s_credential_task) xTaskNotifyGive(s_credential_task);   /* non-blocking */
        break;
    case AIRNGIN_EVENT_STOPPED:
        ESP_LOGI(TAG_AG, "STOPPED");
        break;
    default:
        break;
    }
}

/* ------------------------------------------------------------------------------------------------------------ */
/* Runtime credential recovery (application task)                                                                */
/* ------------------------------------------------------------------------------------------------------------ */

/*
 * CONCEPTUAL placeholder. A real product would obtain corrected credentials from its own source (a provisioning
 * service, secure storage, a user prompt, ...). This example never holds real secrets, so it has none to offer.
 */
static bool app_get_corrected_credentials(airngin_cloud_credentials_t *out)
{
    (void)out;
    return false;
}

static void credential_recovery_task(void *arg)
{
    (void)arg;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);          /* sleeps until AirNgin reports a rejection: no polling */
        if (!s_credentials_rejected) continue;

        airngin_cloud_credentials_t corrected;
        if (!app_get_corrected_credentials(&corrected)) {
            ESP_LOGW(TAG, "credentials rejected and no corrected credentials are available: AirNgin stays suspended");
            continue;
        }
        /* Copied by AirNgin; ends the old session, rebuilds client + topics, reconnects. No restart needed. */
        const esp_err_t err = airngin_external_set_cloud_credentials(&corrected);
        if (err == ESP_OK) {
            s_credentials_rejected = false;
            ESP_LOGI(TAG, "new cloud credentials installed");
        } else {
            ESP_LOGE(TAG, "airngin_external_set_cloud_credentials failed: %s", esp_err_to_name(err));
        }
    }
}

/* ------------------------------------------------------------------------------------------------------------ */

/* A real (non-folded) run-time test: with the empty default Kconfig values the compiler must NOT be allowed to
 * delete the rest of app_main(), otherwise the default build would silently contain no AirNgin code at all. */
static bool __attribute__((noinline)) is_set(const char *value)
{
    return value != NULL && value[0] != '\0';
}

void app_main(void)
{
    /* The example needs real cloud credentials; fail with instructions instead of crashing in a boot loop. */
    if (!is_set(CONFIG_EXAMPLE_AIRNGIN_PROJECT_CODE) || !is_set(CONFIG_EXAMPLE_AIRNGIN_USERNAME) ||
        !is_set(CONFIG_EXAMPLE_AIRNGIN_PASSWORD) || !is_set(CONFIG_EXAMPLE_AIRNGIN_CLIENT_ID)) {
        ESP_LOGE(TAG, "AirNgin cloud credentials are not configured.");
        ESP_LOGE(TAG, "Run `idf.py menuconfig` -> \"AirNgin external-network example\" and set the project code, "
                      "user name, password and client id.");
        return;
    }

    /* ---- Application-owned platform: NVS, netif, event loop ---------------------------------------------- */
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());              /* this is the APPLICATION's NVS: its decision, not AirNgin's */
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    /* ---- Application-owned Wi-Fi ------------------------------------------------------------------------ */
    esp_netif_create_default_wifi_sta();
    const wifi_init_config_t wifi_init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&wifi_init));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, network_event_handler, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, ESP_EVENT_ANY_ID, network_event_handler, NULL));

    wifi_config_t wifi = {0};
    strlcpy((char *)wifi.sta.ssid, CONFIG_EXAMPLE_WIFI_SSID, sizeof(wifi.sta.ssid));
    strlcpy((char *)wifi.sta.password, CONFIG_EXAMPLE_WIFI_PASSWORD, sizeof(wifi.sta.password));
    wifi.sta.threshold.authmode = CONFIG_EXAMPLE_WIFI_PASSWORD[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi));

    /* ---- Application-owned time (ESP-IDF 5.5 SNTP) ------------------------------------------------------- */
    esp_sntp_config_t sntp = ESP_NETIF_SNTP_DEFAULT_CONFIG(CONFIG_EXAMPLE_SNTP_SERVER);
    sntp.wait_for_sync = false;                          /* we never block on it; AirNgin just observes the clock */
    sntp.sync_cb = time_synchronized;
    ESP_ERROR_CHECK(esp_netif_sntp_init(&sntp));

    /* ---- AirNgin in EXTERNAL mode ------------------------------------------------------------------------ */
    const airngin_cloud_credentials_t cloud = {          /* copied by airngin_init(); never logged by AirNgin */
        .project_code = CONFIG_EXAMPLE_AIRNGIN_PROJECT_CODE,
        .broker_host = CONFIG_EXAMPLE_AIRNGIN_BROKER_HOST,
        .username = CONFIG_EXAMPLE_AIRNGIN_USERNAME,
        .password = CONFIG_EXAMPLE_AIRNGIN_PASSWORD,
        .client_id = CONFIG_EXAMPLE_AIRNGIN_CLIENT_ID,
        /* PLAIN build (CONFIG_AIRNGIN_USE_AES=n, the default): ignored. AES build: REQUIRED (Base64 of 32 bytes). */
        .encryption_key = CONFIG_EXAMPLE_AIRNGIN_ENCRYPTION_KEY,
    };
    airngin_config_t config = AIRNGIN_CONFIG_DEFAULT();
    config.network_mode = AIRNGIN_NETWORK_EXTERNAL;
    config.cloud_credentials = &cloud;
    config.command_handler = on_command;
    config.event_handler = on_airngin_event;

    xTaskCreate(credential_recovery_task, "cred_recovery", 4096, NULL, 4, &s_credential_task);

    ESP_ERROR_CHECK(airngin_init(&config));
    /* The time feed works in EXTERNAL mode too; it is only a subscription wish, free of charge, applied on every (re)connect. */
#if CONFIG_EXAMPLE_AIRNGIN_TIME_FEED_UTC
    ESP_ERROR_CHECK(airngin_time_subscribe(AIRNGIN_TIME_SOURCE_UTC));
#elif CONFIG_EXAMPLE_AIRNGIN_TIME_FEED_TEHRAN
    ESP_ERROR_CHECK(airngin_time_subscribe(AIRNGIN_TIME_SOURCE_TEHRAN));
#endif
    ESP_ERROR_CHECK(airngin_start());

    /* PAID SERVICES - manual use only. SMS / notifications can be charged to your AirNgin wallet, so this example NEVER
     * sends one by itself (not on boot, connect, error or provisioning). To try it, call from YOUR OWN trigger once MQTT is
     * ready, with a message code you configured in the AirNgin panel:
     *     // airngin_send_notification_to_center("EXAMPLE_CODE");
     *     // airngin_send_notification_to_user("EXAMPLE_CODE", AIRNGIN_NOTIFICATION_PUSH);
     * The Cloud Database (CONFIG_AIRNGIN_ENABLE_CLOUD_DATABASE=y, HTTPS, can also be billed) is manual too:
     *     // airngin_database_set("testKey1", "test-value", NULL);
     * ESP_OK only means "accepted by the SDK for transmission", not "delivered". */

    /* Everything is ready: now bring the network up. Its events drive airngin_external_network_set_connected(). */
    ESP_ERROR_CHECK(esp_wifi_start());

    ESP_LOGI(TAG, "running: Wi-Fi + SNTP are owned by this application, MQTT/TLS by AirNgin (EXTERNAL mode)");
    /* app_main() may return: AirNgin has its own owner task and nothing here ever stops it. */
}
