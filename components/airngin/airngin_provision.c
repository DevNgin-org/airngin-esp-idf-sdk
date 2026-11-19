#include "airngin.h"
#include "airngin_runtime_ops.h"
#include "airngin_profile.h"
#include "airngin_transport.h"
#include "airngin_identity.h"
#include "airngin_clock.h"
#include "airngin_provision_query.h"
#include "airngin_session.h"
#include "airngin_prov_fsm.h"
#include "airngin_prov_mqtt_gate.h"
#include "airngin_diag.h"
#include "sdkconfig.h"
#include "esp_wifi.h"
#include "esp_mac.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_http_server.h"
#include "esp_timer.h"
#include "esp_system.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "cJSON.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"
#include "lwip/sockets.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <ctype.h>
#include <errno.h>

_Static_assert(CONFIG_HTTPD_MAX_URI_LEN >= AIRNGIN_PROVISION_SET_URI_MAX,
               "AirNgin needs CONFIG_HTTPD_MAX_URI_LEN >= 12298 (percent-encoded 4096-byte GET /set "
               "provisioning payload). Set it in the consuming project's sdkconfig.defaults.");

/* Provisioning data travels in the request line/body: never let the HTTP server log it. */
#if defined(CONFIG_HTTPD_LOG_PURGE_DATA) && CONFIG_HTTPD_LOG_PURGE_DATA
#error "Disable CONFIG_HTTPD_LOG_PURGE_DATA: it can log provisioning credentials"
#endif

#ifndef CONFIG_AIRNGIN_TASK_STACK_SIZE
#define CONFIG_AIRNGIN_TASK_STACK_SIZE 16384
#endif

#define PV_SESSION_TTL_US    120000000LL
#define PV_STOP_WAIT_MS      10000

#define PV_FLAG_PROVISIONED  BIT0
#define PV_FLAG_WIFI_STOPPED BIT1
#define PV_FLAG_STOP_REQUEST BIT2
#define PV_FLAG_OWNER_PARKED BIT3  /* owner finished touching shared state; safe to delete it */
#define PV_FLAG_START        BIT4  /* releases the gated owner task */

static const char *TAG = "airngin_provision";
static httpd_handle_t pv_server;
static esp_netif_t *pv_ap, *pv_sta;
static TaskHandle_t pv_owner;
static EventGroupHandle_t pv_flags;
static esp_event_handler_instance_t pv_we, pv_ie;
static airngin_profile pv_profile;
static bool pv_saved, pv_recovery, pv_wifi, pv_started;
/* Informational only: the default event loop is process-lifetime shared infrastructure
 * and is never deleted by AirNgin, even if AirNgin created it. */
static bool pv_loop_created;
static portMUX_TYPE pv_lock = portMUX_INITIALIZER_UNLOCKED;
static airngin_session_t pv_session;   /* guarded by pv_lock */
static bool pv_ip, pv_seen, pv_lost, pv_restored, pv_panel_notice;
static bool pv_provisioned;          /* a valid profile is stored (guarded by pv_lock) */
static bool pv_manual_request;       /* airngin_request_provisioning() pending (guarded by pv_lock) */
static bool pv_cancel_request;       /* airngin_cancel_provisioning() pending (guarded by pv_lock) */
static int pv_wifi_reason;           /* last STA disconnect reason (guarded by pv_lock) */
static bool pv_panel_open;           /* owner/start/cleanup context only */
static int64_t pv_restored_at, pv_retry;
#if AG_DIAG
#include "airngin_wifi_reason.inc"
/* Why the panel is being opened (set by the caller just before pv_open_panel; never guessed). */
static const char *pv_open_reason = "unknown";
#endif

static esp_err_t pv_reply(httpd_req_t *request, const char *status, const char *body)
{
    httpd_resp_set_status(request, status);
    httpd_resp_set_type(request, "application/json");
    return httpd_resp_sendstr(request, body);
}

static esp_err_t pv_health(httpd_req_t *request)
{
    AG_DIAG_I("AG_PROV", "HTTP GET /health");
    char body[96];
    snprintf(body, sizeof(body), "{\"status\":\"ok\",\"serial\":\"%s\"}",
             airngin_internal_serial());
    return pv_reply(request, "200 OK", body);
}

static esp_err_t pv_reject(httpd_req_t *request, airngin_session_verdict_t verdict)
{
    AG_DIAG_W("AG_PROV", "409 request rejected: %s", verdict == AIRNGIN_SESSION_CLAIMED
              ? "session already claimed by a successful configuration (restart pending)"
              : "no open provisioning session (panel closed or 120 s session expired)");
    return pv_reply(request, "409 Conflict",
                    verdict == AIRNGIN_SESSION_CLAIMED
                        ? "{\"status\":\"error\",\"message\":\"session claimed\"}"
                        : "{\"status\":\"error\",\"message\":\"session unavailable\"}");
}

static esp_err_t pv_set(httpd_req_t *request)
{
    AG_DIAG_DECL(const char *why = "malformed request")
    AG_DIAG_I("AG_PROV", "HTTP %s /set (socket fd=%d)", request->method == HTTP_POST ? "POST" : "GET",
              httpd_req_to_sockfd(request));
    AG_DIAG_I("AG_PROV", "client accepted from AP interface");

    /* Early admission (cheap). The claim itself is taken only around the save. */
    portENTER_CRITICAL(&pv_lock);
    airngin_session_verdict_t verdict = airngin_session_check(&pv_session, esp_timer_get_time());
    portEXIT_CRITICAL(&pv_lock);
    if (verdict != AIRNGIN_SESSION_ADMIT) return pv_reject(request, verdict);

    char *body = calloc(1, AIRNGIN_PROVISION_JSON_MAX + 1U);
    if (!body) {
        AG_DIAG_E("AG_PROV", "out of memory for the request body (%u bytes)", (unsigned)(AIRNGIN_PROVISION_JSON_MAX + 1U));
        return ESP_ERR_NO_MEM;
    }

    size_t length = 0;
    bool good = true;
    if (request->method == HTTP_POST) {
        AG_DIAG_I("AG_PROV", "content_length=%d (limit %u)", (int)request->content_len, (unsigned)AIRNGIN_PROVISION_JSON_MAX);
        if (request->content_len <= 0 || request->content_len > AIRNGIN_PROVISION_JSON_MAX) {
            AG_DIAG_DO(why = "content_length is zero or above the 4096-byte limit");
            good = false;
        } else {
            while (length < (size_t)request->content_len) {
                const int received = httpd_req_recv(request, body + length,
                                                    request->content_len - length);
                if (received <= 0) {
                    AG_DIAG_DO(why = "body receive failed or the client closed early");
                    good = false;
                    break;
                }
                length += (size_t)received;
            }
        }
#if AG_DIAG
        if (good) {   /* EXACT bytes received, before any parsing */
            ESP_LOGI("AG_PROV", "========== PROVISIONING RAW RX ==========");
            ESP_LOGI("AG_PROV", "Method       : POST");
            ESP_LOGI("AG_PROV", "URI          : /set");
            ESP_LOGI("AG_PROV", "Content len  : %u", (unsigned)length);
            airngin_diag_dump_raw("AG_PROV", "Raw payload", body, length);
            ESP_LOGI("AG_PROV", "=========================================");
        }
#endif
    } else {
        const size_t query_len = httpd_req_get_url_query_len(request);
        char *query = NULL;
        if (query_len < 6U || query_len > AIRNGIN_PROVISION_QUERY_MAX) {
            AG_DIAG_DO(why = "query length outside 6..12293 bytes");
            good = false;
        } else {
            query = malloc(query_len + 1U);
            if (!query) {
                AG_DIAG_DO(why = "out of memory for the query copy");
                good = false;
            }
        }
        if (good) {
            if (httpd_req_get_url_query_str(request, query, query_len + 1U) != ESP_OK ||
                strncmp(query, "data=", 5U)) {
                AG_DIAG_DO(why = "query is not data=<json>");
                good = false;
            } else {
#if AG_DIAG
                ESP_LOGI("AG_PROV", "========== PROVISIONING RAW RX ==========");
                ESP_LOGI("AG_PROV", "Method       : GET");
                ESP_LOGI("AG_PROV", "URI          : /set");
                ESP_LOGI("AG_PROV", "Query len    : %u", (unsigned)query_len);
                airngin_diag_dump_raw("AG_PROV", "Raw encoded query", query, query_len);   /* before URL decoding */
                ESP_LOGI("AG_PROV", "=========================================");
#endif
                good = airngin_provision_decode_query(query, query_len, body,
                                                      AIRNGIN_PROVISION_JSON_MAX + 1U,
                                                      &length);
                if (!good) {
                    AG_DIAG_DO(why = "URL decoding failed (bad %XX escape, NUL, '&' or decoded size above 4096)");
                } else {
                    AG_DIAG_I("AG_PROV", "URL decoding OK: %u -> %u bytes", (unsigned)query_len, (unsigned)length);
                    airngin_diag_dump_raw("AG_PROV", "Decoded provisioning data", body, length);
                }
            }
        }
        free(query);
    }

    if (good) {
        const char *end = NULL;
        cJSON *syntax = cJSON_ParseWithLengthOpts(body, length, &end, false);
        good = syntax != NULL && !memchr(body, 0, length);
        if (syntax) {
            while (end < body + length && isspace((unsigned char)*end)) ++end;
            good = good && end == body + length;
            cJSON_Delete(syntax);
        }
        if (!good) AG_DIAG_DO(why = "not a single valid JSON document (syntax error, NUL byte or trailing bytes)");
    }

    if (!good) {
        AG_DIAG_W("AG_PROV", "400 malformed request: %s", why);
        free(body);
        return pv_reply(request, "400 Bad Request",
                        "{\"status\":\"error\",\"message\":\"malformed request\"}");
    }

    airngin_profile profile = {0};
    esp_err_t err = airngin_profile_parse(body, (unsigned)length, &profile);
    free(body);
    if (err != ESP_OK) {
        AG_DIAG_W("AG_PROV", "422 invalid configuration: payload validation failed " AG_ERRF, AG_ERRV(err));
        return pv_reply(request, "422 Unprocessable Entity",
                        "{\"status\":\"error\",\"message\":\"invalid or unsaved configuration\"}");
    }
#if AG_DIAG
    ESP_LOGI("AG_PROV", "device serial (configured, not part of the payload) = %s", airngin_internal_serial());
    airngin_diag_log_profile("AG_PROV", "PROVISIONING PARSED", &profile);
#endif

    /* Critical section: re-check expiry/claim and take the single save slot. */
    portENTER_CRITICAL(&pv_lock);
    verdict = airngin_session_begin_save(&pv_session, esp_timer_get_time());
    portEXIT_CRITICAL(&pv_lock);
    if (verdict != AIRNGIN_SESSION_ADMIT) return pv_reject(request, verdict);

#if AG_DIAG
    ESP_LOGI("AG_PROV", "no normalization happens between parse and store: the profile below is byte-for-byte what is written");
    airngin_diag_log_profile("AG_PROV", "PROVISIONING FINAL PROFILE", &profile);
#endif
    err = airngin_profile_save(&profile);
    portENTER_CRITICAL(&pv_lock);
    airngin_session_end_save(&pv_session, err == ESP_OK);
    if (err == ESP_OK) pv_provisioned = true;
    portEXIT_CRITICAL(&pv_lock);
    if (err != ESP_OK) {
        AG_DIAG_E("AG_PROV", "422 profile NOT saved: NVS write/readback failed " AG_ERRF " (previous profile kept)", AG_ERRV(err));
        return pv_reply(request, "422 Unprocessable Entity",
                        "{\"status\":\"error\",\"message\":\"invalid or unsaved configuration\"}");
    }

    AG_DIAG_I("AG_PROV", "========== Provisioning Success ==========");
    AG_DIAG_I("AG_PROV", "Profile validated     : YES");
    AG_DIAG_I("AG_PROV", "NVS write             : PASS");
    AG_DIAG_I("AG_PROV", "Readback verification : PASS");
    AG_DIAG_I("AG_PROV", "Restart scheduled     : 3000 ms");
    AG_DIAG_I("AG_PROV", "===========================================");
    const esp_err_t sent = pv_reply(request, "200 OK", "{\"status\":\"ok\"}");
    xEventGroupSetBits(pv_flags, PV_FLAG_PROVISIONED);
    return sent;
}

static void pv_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    const int64_t event_time = esp_timer_get_time();
#if AG_DIAG
    if (base == WIFI_EVENT) {
        switch (id) {
        case WIFI_EVENT_STA_START:
            AG_DIAG_I("AG_WIFI", "STA_START");
            break;
        case WIFI_EVENT_STA_CONNECTED: {
            const wifi_event_sta_connected_t *c = data;
            if (c) AG_DIAG_I("AG_WIFI", "STA_CONNECTED ssid=\"%.*s\" channel=%u authmode=%d", (int)c->ssid_len,
                             (const char *)c->ssid, (unsigned)c->channel, (int)c->authmode);
            break;
        }
        case WIFI_EVENT_STA_DISCONNECTED: {
            const wifi_event_sta_disconnected_t *d = data;
            if (d) AG_DIAG_W("AG_WIFI", "STA_DISCONNECTED reason=%d (%s)", (int)d->reason, airngin_wifi_reason_name(d->reason));
            break;
        }
        case WIFI_EVENT_STA_STOP:
            AG_DIAG_I("AG_WIFI", "STA_STOP");
            break;
        case WIFI_EVENT_AP_START:
            AG_DIAG_I("AG_WIFI", "AP_START");
            break;
        case WIFI_EVENT_AP_STOP:
            AG_DIAG_I("AG_WIFI", "AP_STOP");
            break;
        case WIFI_EVENT_AP_STACONNECTED: {
            const wifi_event_ap_staconnected_t *c = data;
            if (c) AG_DIAG_I("AG_WIFI", "AP client connected mac=" MACSTR " aid=%d", MAC2STR(c->mac), (int)c->aid);
            break;
        }
        case WIFI_EVENT_AP_STADISCONNECTED: {
            const wifi_event_ap_stadisconnected_t *c = data;
            if (c) AG_DIAG_I("AG_WIFI", "AP client disconnected mac=" MACSTR " aid=%d", MAC2STR(c->mac), (int)c->aid);
            break;
        }
        default:
            break;
        }
    } else if (base == IP_EVENT) {
        if (id == IP_EVENT_STA_GOT_IP && data) {
            const ip_event_got_ip_t *g = data;
            AG_DIAG_I("AG_WIFI", "GOT_IP ip=" IPSTR " mask=" IPSTR " gw=" IPSTR, IP2STR(&g->ip_info.ip),
                      IP2STR(&g->ip_info.netmask), IP2STR(&g->ip_info.gw));
        } else if (id == IP_EVENT_STA_LOST_IP) {
            AG_DIAG_W("AG_WIFI", "LOST_IP");
        }
    }
#endif

    portENTER_CRITICAL(&pv_lock);
    if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        pv_ip = true;
        if (pv_seen && pv_lost) {
            pv_restored = true;
            pv_restored_at = event_time;
        }
        pv_seen = true;
        pv_lost = false;
    }
    if ((base == WIFI_EVENT &&
         (id == WIFI_EVENT_STA_DISCONNECTED || id == WIFI_EVENT_STA_STOP)) ||
        (base == IP_EVENT && id == IP_EVENT_STA_LOST_IP)) {
        pv_ip = false;
        if (pv_seen) pv_lost = true;
        if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED && data) {
            pv_wifi_reason = ((const wifi_event_sta_disconnected_t *)data)->reason;
        }
    }
    portEXIT_CRITICAL(&pv_lock);

    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_STOP && pv_flags) {
        xEventGroupSetBits(pv_flags, PV_FLAG_WIFI_STOPPED);
    }
}

static esp_err_t airngin_http_ap_open(httpd_handle_t server, int fd)
{
    (void)server;
    wifi_mode_t mode = WIFI_MODE_NULL;
    esp_err_t err = esp_wifi_get_mode(&mode);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "HTTP fd=%d rejected: Wi-Fi mode unavailable: %s",
                 fd, esp_err_to_name(err));
        return err;
    }
    if (mode != WIFI_MODE_AP) {
        ESP_LOGW(TAG, "HTTP fd=%d rejected: Wi-Fi mode=%d, expected AP-only mode=%d",
                 fd, (int)mode, (int)WIFI_MODE_AP);
        return ESP_FAIL;
    }
    if (!pv_ap) {
        ESP_LOGW(TAG, "HTTP fd=%d rejected: AP netif unavailable", fd);
        return ESP_FAIL;
    }

    esp_netif_ip_info_t ip = {0};
    err = esp_netif_get_ip_info(pv_ap, &ip);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "HTTP fd=%d rejected: AP IP unavailable: %s",
                 fd, esp_err_to_name(err));
        return err;
    }

    struct sockaddr_storage local = {0};
    socklen_t local_len = sizeof(local);
    const int local_rc = getsockname(fd, (struct sockaddr *)&local, &local_len);
    if (local_rc != 0) {
        const int sock_errno = errno;
        ESP_LOGW(TAG, "HTTP fd=%d rejected: getsockname return=%d, errno=%d",
                 fd, local_rc, sock_errno);
        return ESP_FAIL;
    }

    esp_ip4_addr_t local_ip = {0};
    if (local.ss_family == AF_INET) {
        local_ip.addr = ((struct sockaddr_in *)&local)->sin_addr.s_addr;
    }
#if CONFIG_LWIP_IPV6
    else if (local.ss_family == AF_INET6) {
        struct sockaddr_in6 *local6 = (struct sockaddr_in6 *)&local;
        if (!IN6_IS_ADDR_V4MAPPED(&local6->sin6_addr)) {
            ESP_LOGW(TAG, "HTTP fd=%d rejected: native IPv6 local address is not the IPv4 AP", fd);
            return ESP_FAIL;
        }
        memcpy(&local_ip.addr, &local6->sin6_addr.s6_addr[12], sizeof(local_ip.addr));
    }
#endif
    else {
        ESP_LOGW(TAG, "HTTP fd=%d rejected: unsupported local address family=%d",
                 fd, (int)local.ss_family);
        return ESP_FAIL;
    }

    if (local_ip.addr == ip.ip.addr) {
        AG_DIAG_V("AG_PROV", "HTTP socket fd=%d accepted: local address is the AP address", fd);
        return ESP_OK;
    }
    ESP_LOGW(TAG, "HTTP fd=%d rejected: local IP=" IPSTR ", AP IP=" IPSTR,
             fd, IP2STR(&local_ip), IP2STR(&ip.ip));
    return ESP_FAIL;
}

/* A failed stop keeps the ownership flags set so a later cleanup can retry. */
static esp_err_t pv_close_panel(void)
{
    esp_err_t first_error = ESP_OK;
    portENTER_CRITICAL(&pv_lock);
    airngin_session_close(&pv_session);
    portEXIT_CRITICAL(&pv_lock);
    if (pv_server) {
        const esp_err_t err = httpd_stop(pv_server);
        AG_DIAG_I("AG_PROV", "HTTP server stop: " AG_ERRF, AG_ERRV(err));
        if (err == ESP_OK) pv_server = NULL;
        else first_error = err;
    }
    if (!pv_server) pv_panel_open = false;
    if (pv_started) {
        const esp_err_t err = esp_wifi_stop();
        AG_DIAG_I("AG_WIFI", "esp_wifi_stop: " AG_ERRF, AG_ERRV(err));
        if (err == ESP_OK) pv_started = false;
        else if (first_error == ESP_OK) first_error = err;
    }
    return first_error;
}

static esp_err_t pv_open_panel(void)
{
    esp_err_t err;
    wifi_mode_t mode;
#if AG_DIAG
    ESP_LOGI("AG_PROV", "========== Provisioning Begin ==========");
    ESP_LOGI("AG_PROV", "Reason              : %s", pv_open_reason);
    ESP_LOGI("AG_PROV", "Current state       : %s", airngin_diag_state_name(airngin_get_state()));
    ESP_LOGI("AG_PROV", "Stored profile      : %s", pv_saved ? "yes" : "no");
    ESP_LOGI("AG_PROV", "Network mode        : MANAGED_WIFI");
    ESP_LOGI("AG_PROV", "=========================================");
#endif
    if (pv_started) {
        err = esp_wifi_get_mode(&mode);
        if (err != ESP_OK) return err;
        AG_DIAG_I("AG_WIFI", "stopping the running Wi-Fi (%s) to open the provisioning AP", mode == WIFI_MODE_STA ? "STA" : "other mode");
        xEventGroupClearBits(pv_flags, PV_FLAG_WIFI_STOPPED);
        err = esp_wifi_stop();
        if (err != ESP_OK) {
            AG_DIAG_E("AG_WIFI", "esp_wifi_stop failed " AG_ERRF, AG_ERRV(err));
            return err;
        }
        pv_started = false;
        if (mode == WIFI_MODE_STA &&
            !(xEventGroupWaitBits(pv_flags, PV_FLAG_WIFI_STOPPED, pdFALSE, pdTRUE,
                                  pdMS_TO_TICKS(5000)) & PV_FLAG_WIFI_STOPPED)) {
            AG_DIAG_E("AG_WIFI", "STA_STOP was not observed within 5000 ms");
            return ESP_ERR_TIMEOUT;
        }
    }

    AG_DIAG_I("AG_PROV", "SoftAP starting");
    err = esp_wifi_set_mode(WIFI_MODE_AP);
    if (err != ESP_OK) {
        AG_DIAG_E("AG_WIFI", "esp_wifi_set_mode(AP) failed " AG_ERRF, AG_ERRV(err));
        return err;
    }

    wifi_config_t config = {0};
    const int ssid_chars = snprintf((char *)config.ap.ssid, sizeof(config.ap.ssid),
                                    "%s_%s", airngin_internal_serial(),
                                    airngin_internal_provisioning_label());
    if (ssid_chars < 0 || (size_t)ssid_chars >= sizeof(config.ap.ssid)) {
        return ESP_ERR_INVALID_SIZE;
    }
    config.ap.ssid_len = (uint8_t)ssid_chars;
    const char *password = airngin_internal_provisioning_password();
    memcpy(config.ap.password, password, strlen(password) + 1U);
    config.ap.authmode = WIFI_AUTH_WPA2_PSK;
    config.ap.max_connection = 4;

    err = esp_wifi_set_config(WIFI_IF_AP, &config);
    if (err != ESP_OK) {
        AG_DIAG_E("AG_WIFI", "esp_wifi_set_config(AP) failed " AG_ERRF, AG_ERRV(err));
        return err;
    }
    err = esp_wifi_start();
    if (err != ESP_OK) {
        AG_DIAG_E("AG_WIFI", "esp_wifi_start (AP) failed " AG_ERRF, AG_ERRV(err));
        return err;
    }
    pv_started = true;
#if AG_DIAG
    {
        uint8_t channel = 0;
        wifi_second_chan_t second;
        (void)esp_wifi_get_channel(&channel, &second);
        esp_netif_ip_info_t ap_ip = {0};
        (void)esp_netif_get_ip_info(pv_ap, &ap_ip);
        ESP_LOGI("AG_PROV", "SSID=%.*s", (int)config.ap.ssid_len, (const char *)config.ap.ssid);
        ESP_LOGI("AG_PROV", "channel=%u auth=WPA2 max_connections=%u", (unsigned)channel, (unsigned)config.ap.max_connection);
        ESP_LOGI("AG_PROV", "AP password: configured, length=%u (never printed)", (unsigned)strlen(password));
        ESP_LOGI("AG_PROV", "AP IP=" IPSTR, IP2STR(&ap_ip.ip));
    }
#endif

    httpd_config_t http_config = HTTPD_DEFAULT_CONFIG();
    http_config.max_uri_handlers = 3;
    http_config.stack_size = 16384;
    http_config.max_uri_len = AIRNGIN_PROVISION_SET_URI_MAX;
    http_config.open_fn = airngin_http_ap_open;
    /* A bounded socket pool that evicts the least recently used connection keeps a
     * stalled or abusive client from starving provisioning. */
    http_config.lru_purge_enable = true;
    http_config.max_open_sockets = 4;
    err = httpd_start(&pv_server, &http_config);
    if (err != ESP_OK) {
        AG_DIAG_E("AG_PROV", "httpd_start failed " AG_ERRF, AG_ERRV(err));
        (void)pv_close_panel();
        return err;
    }
    AG_DIAG_I("AG_PROV", "HTTP server started (max %u sockets, LRU purge on)", (unsigned)http_config.max_open_sockets);

    const httpd_uri_t health = {.uri = "/health", .method = HTTP_GET, .handler = pv_health};
    const httpd_uri_t get = {.uri = "/set", .method = HTTP_GET, .handler = pv_set};
    const httpd_uri_t post = {.uri = "/set", .method = HTTP_POST, .handler = pv_set};
    err = httpd_register_uri_handler(pv_server, &health);
    if (err == ESP_OK) err = httpd_register_uri_handler(pv_server, &get);
    if (err == ESP_OK) err = httpd_register_uri_handler(pv_server, &post);
    if (err != ESP_OK) {
        AG_DIAG_E("AG_PROV", "URI handler registration failed " AG_ERRF, AG_ERRV(err));
        (void)pv_close_panel();
        return err;
    }
    AG_DIAG_I("AG_PROV", "GET /health available");
    AG_DIAG_I("AG_PROV", "GET/POST /set available");

    portENTER_CRITICAL(&pv_lock);
    airngin_session_open(&pv_session, esp_timer_get_time(), PV_SESSION_TTL_US);
    portEXIT_CRITICAL(&pv_lock);
    pv_panel_open = true;
    AG_DIAG_I("AG_PROV", "provisioning timeout=%u s", (unsigned)(PV_SESSION_TTL_US / 1000000LL));
    airngin_diag_snapshot("provisioning open", false);
    return ESP_OK;
}

static bool pv_has_resources(void)
{
    return pv_flags || pv_ap || pv_sta || pv_we || pv_ie || pv_wifi || pv_started || pv_server;
}

/*
 * Tear down everything AirNgin created, in dependency order:
 *   HTTP server -> MQTT -> SNTP -> event handlers -> Wi-Fi stop -> Wi-Fi deinit
 *   -> default netifs -> event group.
 * Every step is conditional on its own ownership handle/flag and an ownership
 * flag is cleared ONLY when the corresponding teardown succeeded. A failing step
 * stops the sequence (dependent resources must not be destroyed while a
 * prerequisite is still live) and its error is returned; the function is safe to
 * call again to resume. Must run only when the owner task is parked or absent.
 * The default event loop, NVS and esp-netif core are shared and left untouched.
 */
static esp_err_t pv_cleanup(bool delete_flags)
{
    esp_err_t err;

    if (pv_server) {
        err = httpd_stop(pv_server);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "httpd_stop: " AG_ERRF, AG_ERRV(err));
            return err;
        }
        pv_server = NULL;
        AG_DIAG_I("AG_PROV", "cleanup: HTTP server stopped");
    }
    portENTER_CRITICAL(&pv_lock);
    airngin_session_close(&pv_session);
    portEXIT_CRITICAL(&pv_lock);

    AG_DIAG_I("AG_MQTT", "cleanup: MQTT client teardown");
    err = airngin_transport_destroy();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "MQTT teardown: " AG_ERRF, AG_ERRV(err));
        return err;
    }

    airngin_clock_stop();   /* SNTP session owned by AirNgin; idempotent */
    AG_DIAG_I("AG_TIME", "cleanup: SNTP stopped");

    esp_err_t handler_error = ESP_OK;
    if (pv_we) {
        err = esp_event_handler_instance_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID, pv_we);
        if (err == ESP_OK) pv_we = NULL;
        else handler_error = err;
    }
    if (pv_ie) {
        err = esp_event_handler_instance_unregister(IP_EVENT, ESP_EVENT_ANY_ID, pv_ie);
        if (err == ESP_OK) pv_ie = NULL;
        else if (handler_error == ESP_OK) handler_error = err;
    }
    if (handler_error != ESP_OK) {
        /* pv_event still references pv_flags: keep everything alive and retry later. */
        ESP_LOGW(TAG, "event handler unregister: " AG_ERRF, AG_ERRV(handler_error));
        return handler_error;
    }
    AG_DIAG_I("AG_WIFI", "cleanup: Wi-Fi/IP event handlers unregistered");

    if (pv_started) {
        err = esp_wifi_stop();
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "esp_wifi_stop: " AG_ERRF, AG_ERRV(err));
            return err;
        }
        pv_started = false;
        AG_DIAG_I("AG_WIFI", "cleanup: Wi-Fi stopped");
    }
    if (pv_wifi) {
        err = esp_wifi_deinit();
        if (err != ESP_OK) {
            /* The driver may still use the netifs: do NOT destroy them. */
            ESP_LOGW(TAG, "esp_wifi_deinit: " AG_ERRF, AG_ERRV(err));
            return err;
        }
        pv_wifi = false;
        AG_DIAG_I("AG_WIFI", "cleanup: Wi-Fi driver deinitialized");
    }

    if (pv_ap) {
        esp_netif_destroy_default_wifi(pv_ap);
        pv_ap = NULL;
    }
    if (pv_sta) {
        esp_netif_destroy_default_wifi(pv_sta);
        pv_sta = NULL;
        AG_DIAG_I("AG_WIFI", "cleanup: default STA/AP netifs destroyed");
    }

    portENTER_CRITICAL(&pv_lock);
    pv_ip = false;
    portEXIT_CRITICAL(&pv_lock);

    if (delete_flags && pv_flags) {
        vEventGroupDelete(pv_flags);
        pv_flags = NULL;
    }
    return ESP_OK;
}

/*
 * Safe point for task termination. After the PARKED bit is set the owner never
 * touches pv_flags or any other shared state again; it blocks until the stopping
 * task deletes it (airngin_managed_stop). This is the join: shared primitives are
 * deleted only after the owner has provably finished using them.
 */
static void pv_park(void)
{
    xEventGroupSetBits(pv_flags, PV_FLAG_OWNER_PARKED);
    for (;;) {
        vTaskSuspend(NULL);
    }
}

/* Resume station mode with the stored profile (after a manual panel session). Idempotent. */
static esp_err_t pv_resume_sta(int64_t now)
{
    AG_DIAG_I("AG_WIFI", "restoring previous STA profile ssid=\"%s\"", pv_profile.modemSsid);
    esp_err_t err = pv_close_panel();
    if (err != ESP_OK) {
        AG_DIAG_W("AG_WIFI", "STA restore postponed: panel close " AG_ERRF, AG_ERRV(err));
        return err;
    }
    err = esp_wifi_set_mode(WIFI_MODE_STA);
    if (err != ESP_OK) {
        AG_DIAG_E("AG_WIFI", "esp_wifi_set_mode(STA) failed " AG_ERRF, AG_ERRV(err));
        return err;
    }
    wifi_config_t config = {0};
    memcpy(config.sta.ssid, pv_profile.modemSsid, strlen(pv_profile.modemSsid));
    memcpy(config.sta.password, pv_profile.modemPass, strlen(pv_profile.modemPass));
    err = esp_wifi_set_config(WIFI_IF_STA, &config);
    if (err != ESP_OK) return err;
    err = esp_wifi_start();
    if (err != ESP_OK) {
        AG_DIAG_E("AG_WIFI", "esp_wifi_start (STA) failed " AG_ERRF, AG_ERRV(err));
        return err;
    }
    pv_started = true;
    pv_retry = now;   /* connect immediately */
    AG_DIAG_I("AG_WIFI", "STA restored; reconnecting");
    return ESP_OK;
}

static void pv_emit(airngin_event_t type, esp_err_t error, int reason)
{
    airngin_event_data_t event = { .type = type, .error = error };
    if (type == AIRNGIN_EVENT_NETWORK_CONNECTED || type == AIRNGIN_EVENT_NETWORK_DISCONNECTED) {
        event.data.network.source = AIRNGIN_NETWORK_SOURCE_MANAGED_WIFI;
        event.data.network.reason = reason;
    }
    airngin_internal_emit(&event);
}

/* ops adapters for airngin_prov_step() */
static esp_err_t pvo_stop_mqtt(void *ctx) { (void)ctx; return airngin_transport_stop(); }
static esp_err_t pvo_open(void *ctx)
{
    (void)ctx;
    AG_DIAG_DO(pv_open_reason = "application request (airngin_request_provisioning(); the SDK does not know which input triggered it)");
    return pv_open_panel();
}
static esp_err_t pvo_close(void *ctx) { (void)ctx; return pv_close_panel(); }
static esp_err_t pvo_resume(void *ctx, int64_t now) { (void)ctx; return pv_resume_sta(now); }
static void pvo_emit(void *ctx, airngin_event_t e, esp_err_t err)
{
    (void)ctx;
#if AG_DIAG
    if (e == AIRNGIN_EVENT_PROVISIONING_TIMEOUT) {
        const bool resumes = pv_saved && !pv_recovery;
        ESP_LOGI("AG_PROV", "========== Provisioning Timeout ==========");
        ESP_LOGI("AG_PROV", "New profile saved   : NO");
        ESP_LOGI("AG_PROV", "Previous profile    : %s", pv_saved ? "retained" : "none (device stays idle until a request or reboot)");
        ESP_LOGI("AG_PROV", "Returning to STA    : %s", resumes ? "YES" : "NO");
        ESP_LOGI("AG_PROV", "===========================================");
    } else if (e == AIRNGIN_EVENT_PROVISIONING_CANCELLED) {
        const bool resumes = pv_saved && !pv_recovery;
        ESP_LOGI("AG_PROV", "========== Provisioning Cancelled ==========");
        ESP_LOGI("AG_PROV", "Closed by            : airngin_cancel_provisioning()");
        ESP_LOGI("AG_PROV", "New profile saved    : NO");
        ESP_LOGI("AG_PROV", "Previous profile     : %s", pv_saved ? "retained" : "none (device stays RUNNING and idle; reopen with a new request or restart)");
        ESP_LOGI("AG_PROV", "Returning to STA     : %s", resumes ? "YES" : "NO");
        ESP_LOGI("AG_PROV", "=============================================");
    } else if (e == AIRNGIN_EVENT_PROVISIONING_FAILED) {
        ESP_LOGE("AG_PROV", "provisioning panel could not be opened " AG_ERRF, AG_ERRV(err));
    }
#endif
    pv_emit(e, err, 0);
}
static const airngin_prov_ops_t pv_ops = {
    .stop_mqtt = pvo_stop_mqtt, .open_panel = pvo_open, .close_panel = pvo_close,
    .resume_sta = pvo_resume, .emit = pvo_emit,
};

static void pv_task(void *arg)
{
    (void)arg;
    int64_t restart = 0;
    bool marking = false;
    bool ip_report_initialized = false;
    bool ip_reported = false;
    airngin_prov_fsm_t fsm = {0};

    /* Gated start: airngin_start() delivers STARTED before releasing us. */
    (void)xEventGroupWaitBits(pv_flags, PV_FLAG_START | PV_FLAG_STOP_REQUEST,
                              pdFALSE, pdFALSE, portMAX_DELAY);

    for (;;) {
        const int64_t now = esp_timer_get_time();
        const EventBits_t bits = xEventGroupGetBits(pv_flags);

        if (bits & PV_FLAG_STOP_REQUEST) {
            airngin_clock_stop();
            (void)airngin_transport_stop();
            (void)pv_close_panel();   /* residual failures are retried by pv_cleanup */
            pv_park();
        }

        portENTER_CRITICAL(&pv_lock);
        const bool ip = pv_ip;
        const bool restored = pv_restored;
        const int64_t restored_at = pv_restored_at;
        const bool panel_notice = pv_panel_notice;
        const bool session_expired = airngin_session_expired(&pv_session, now);
        const bool manual_request = pv_manual_request;
        const bool cancel_request = pv_cancel_request;
        const bool session_claimed = pv_session.claimed;
        const bool session_saving = pv_session.saving;
        const int wifi_reason = pv_wifi_reason;
        const bool has_profile = pv_saved;
        pv_restored = false;
        pv_panel_notice = false;
        portEXIT_CRITICAL(&pv_lock);

        if (panel_notice) pv_emit(AIRNGIN_EVENT_PROVISIONING_STARTED, ESP_OK, 0);

        if (!ip_report_initialized) {
            ip_report_initialized = true;
            ip_reported = ip;
            if (ip) pv_emit(AIRNGIN_EVENT_NETWORK_CONNECTED, ESP_OK, 0);
        } else if (ip != ip_reported) {
            ip_reported = ip;
            if (ip) pv_emit(AIRNGIN_EVENT_NETWORK_CONNECTED, ESP_OK, 0);
            else pv_emit(AIRNGIN_EVENT_NETWORK_DISCONNECTED, ESP_OK, wifi_reason);
        }

        airngin_clock_tick(ip);
        if (restored) airngin_transport_wifi_recovered(restored_at);

        if (bits & PV_FLAG_PROVISIONED) {
            if (!restart) {
                restart = now + 3000000LL;
                AG_DIAG_I("AG_PROV", "new profile saved: device restarts in 3000 ms");
            }
            if (now >= restart) {
                airngin_clock_stop();
                if (pv_close_panel() == ESP_OK) {
                    /* Original successful-provisioning semantics: tidy up, then reboot. */
                    (void)pv_cleanup(false);
                    AG_DIAG_I("AG_PROV", "restarting device after successful provisioning");
                    esp_restart();
                }
            }
        }

        const airngin_prov_in_t in = {
            .now_us = now, .panel_open = pv_panel_open, .session_expired = session_expired,
            .provisioned_bit = (bits & PV_FLAG_PROVISIONED) != 0, .restart_pending = restart != 0,
            .marking = marking, .recovery = pv_recovery, .has_profile = has_profile,
            .manual_request = manual_request, .cancel_request = cancel_request,
            .session_claimed = session_claimed, .session_saving = session_saving,
        };
        airngin_prov_out_t out;
        airngin_prov_step(&fsm, &in, &out, &pv_ops, NULL);
        if (out.clear_manual_request || out.clear_cancel_request) {
            portENTER_CRITICAL(&pv_lock);
            if (out.clear_manual_request) pv_manual_request = false;
            if (out.clear_cancel_request) pv_cancel_request = false;
            portEXIT_CRITICAL(&pv_lock);
        }

        if (pv_saved && !pv_recovery && !pv_panel_open && !fsm.resume_pending && !ip &&
            now >= pv_retry) {
            const esp_err_t connect_err = esp_wifi_connect();
            AG_DIAG_I("AG_WIFI", "connecting ssid=\"%s\": esp_wifi_connect " AG_ERRF " (next attempt in 60 s if still offline)",
                      pv_profile.modemSsid, AG_ERRV(connect_err));
            (void)connect_err;
            pv_retry = now + 60000000LL;
        }

        portENTER_CRITICAL(&pv_lock);
        const bool request_now = pv_manual_request;   /* live value: includes a request recorded during this iteration */
        portEXIT_CRITICAL(&pv_lock);
        if (!pv_recovery && airngin_prov_transport_tick(&fsm, &in, pv_panel_open, request_now, ip, now) == 2) {
            pv_recovery = true;
            marking = true;
            AG_DIAG_W("AG_PROV", "broker rejected the stored credentials: flagging the profile for recovery, then opening provisioning");
            (void)airngin_transport_stop();
            pv_profile.recovery = true;
            pv_retry = now;
        }

        if (marking && now >= pv_retry) {
            if (airngin_profile_save(&pv_profile) == ESP_OK) {
                AG_DIAG_DO(pv_open_reason = "credential recovery: the broker rejected the stored credentials");
                const esp_err_t opened = pv_open_panel();
                if (opened == ESP_OK) {
                    marking = false;
                    fsm.expiry_pending = false;
                    pv_emit(AIRNGIN_EVENT_PROVISIONING_STARTED, ESP_OK, 0);
                } else {
                    pv_emit(AIRNGIN_EVENT_PROVISIONING_FAILED, opened, 0);
                    pv_retry = now + 60000000LL;
                }
            } else {
                pv_retry = now + 60000000LL;
            }
        }

        airngin_diag_status_watch();   /* logs network / clock / MQTT / ready CHANGES only */
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

bool airngin_managed_in_owner_task(void)
{
    return pv_owner != NULL && xTaskGetCurrentTaskHandle() == pv_owner;
}

void airngin_managed_get_status(airngin_runtime_status_t *out)
{
    if (!out) return;
    memset(out, 0, sizeof(*out));
    portENTER_CRITICAL(&pv_lock);
    out->network_connected = pv_ip;
    out->credentials_available = pv_provisioned;
    out->provisioning_active = pv_session.open;
    portEXIT_CRITICAL(&pv_lock);
    out->clock_trusted = airngin_clock_trusted();
    out->mqtt_connected = airngin_transport_connected();
    out->mqtt_ready = airngin_transport_ready();
    out->credentials_rejected = pv_recovery;   /* informational: credential-recovery mode (unchanged behaviour) */
    airngin_transport_counters(&out->rx_dropped, &out->tx_rejected, &out->tx_failed);
}

esp_err_t airngin_managed_publish(const char *key, size_t key_len, const char *value, size_t value_len)
{
    return airngin_transport_enqueue_publish(key, key_len, value, value_len);
}

esp_err_t airngin_managed_notify(bool to_user, int channel, const char *code, size_t code_len)
{
    return airngin_transport_enqueue_notification(to_user, channel, code, code_len);
}

esp_err_t airngin_managed_cancel_provisioning(void)
{
    esp_err_t err = ESP_OK;
    portENTER_CRITICAL(&pv_lock);
    /* Active = the panel is open and no configuration has been committed yet, or a request is still waiting to open it.
     * A committed profile (claimed) means provisioning SUCCEEDED: nothing to cancel, success wins. */
    const bool active = (pv_session.open && !pv_session.claimed) || pv_manual_request;
    if (active) pv_cancel_request = true;      /* coalesced; the owner task performs the transition */
    else err = ESP_ERR_INVALID_STATE;
    portEXIT_CRITICAL(&pv_lock);
    return err;
}

esp_err_t airngin_managed_request_provisioning(void)
{
    portENTER_CRITICAL(&pv_lock);
    pv_manual_request = true;
    portEXIT_CRITICAL(&pv_lock);
    return ESP_OK;
}

void airngin_managed_release_owner(void)
{
    if (pv_owner && pv_flags) xEventGroupSetBits(pv_flags, PV_FLAG_START);
}

esp_err_t airngin_managed_start(void)
{
    if (!airngin_identity_valid(airngin_internal_serial(),
                                airngin_internal_producer_code())) {
        return ESP_ERR_INVALID_ARG;
    }
    if (pv_owner) return ESP_ERR_INVALID_STATE;

    /* A previous start/stop left resources behind (cleanup failed): finish that first. */
    airngin_clock_set_external(false);   /* managed mode acquires time itself (SNTP) */
    if (pv_has_resources()) {
        const esp_err_t cleanup_err = pv_cleanup(true);
        if (cleanup_err != ESP_OK) return cleanup_err;
    }

    pv_saved = false;
    pv_recovery = false;
    memset(&pv_session, 0, sizeof(pv_session));
    pv_ip = false;
    pv_seen = false;
    pv_lost = false;
    pv_restored = false;
    pv_panel_notice = false;
    pv_manual_request = false;
    pv_cancel_request = false;
    pv_provisioned = false;
    pv_wifi_reason = 0;
    pv_panel_open = false;
    pv_retry = 0;
    pv_restored_at = 0;
    memset(&pv_profile, 0, sizeof(pv_profile));

    /*
     * NVS, esp-netif and the default event loop are shared process-wide services.
     * AirNgin may initialize them but never deinitializes, erases or deletes them.
     * In particular nvs_flash_init() errors (no free pages / new version) are
     * returned to the host: erasing the default NVS partition would destroy
     * unrelated application data.
     */
    AG_DIAG_I("AG_NET", "managed Wi-Fi runtime starting");
    esp_err_t err = nvs_flash_init();
    if (err != ESP_OK) {
        AG_DIAG_E("AG_NVS", "nvs_flash_init failed " AG_ERRF " (AirNgin never erases the host's NVS)", AG_ERRV(err));
        return err;
    }
    AG_DIAG_I("AG_NVS", "nvs_flash_init OK");
    err = esp_netif_init();
    if (err != ESP_OK) {
        AG_DIAG_E("AG_NET", "esp_netif_init failed " AG_ERRF, AG_ERRV(err));
        return err;
    }

    err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        AG_DIAG_E("AG_NET", "default event loop creation failed " AG_ERRF, AG_ERRV(err));
        return err;
    }
    pv_loop_created = err == ESP_OK;
    if (pv_loop_created) {
        ESP_LOGI(TAG, "Created the default event loop (kept for the process lifetime)");
    }

    /*
     * Managed mode needs exclusive ownership of the Wi-Fi driver and of the default
     * STA/AP netifs. The esp_netif_create_default_wifi_*() helpers abort() on a
     * duplicate key, and a second esp_wifi_init() would corrupt the host's driver,
     * so refuse cleanly instead of adopting something we do not own.
     */
    wifi_mode_t existing_mode;
    if (esp_wifi_get_mode(&existing_mode) != ESP_ERR_WIFI_NOT_INIT) {
        ESP_LOGE(TAG, "Wi-Fi driver already initialized by the application; "
                      "AIRNGIN_NETWORK_MANAGED_WIFI requires exclusive Wi-Fi ownership");
        return ESP_ERR_INVALID_STATE;
    }
    if (esp_netif_get_handle_from_ifkey("WIFI_STA_DEF") ||
        esp_netif_get_handle_from_ifkey("WIFI_AP_DEF")) {
        ESP_LOGE(TAG, "Default Wi-Fi STA/AP netif already exists and is not owned by AirNgin; "
                      "AIRNGIN_NETWORK_MANAGED_WIFI requires exclusive netif ownership");
        return ESP_ERR_INVALID_STATE;
    }

    pv_flags = xEventGroupCreate();
    if (!pv_flags) {
        err = ESP_ERR_NO_MEM;
        goto fail;
    }

    pv_saved = airngin_profile_load(&pv_profile) == ESP_OK;
    pv_recovery = pv_saved && pv_profile.recovery;
    AG_DIAG_I("AG_NVS", "profile loaded: stored=%s recovery_flag=%s", pv_saved ? "YES" : "NO", pv_recovery ? "YES" : "NO");
    portENTER_CRITICAL(&pv_lock);
    pv_provisioned = pv_saved;
    portEXIT_CRITICAL(&pv_lock);

    pv_ap = esp_netif_create_default_wifi_ap();
    pv_sta = esp_netif_create_default_wifi_sta();
    if (!pv_ap || !pv_sta) {
        err = ESP_ERR_NO_MEM;
        goto fail;
    }

    AG_DIAG_I("AG_WIFI", "STA netif created");
    AG_DIAG_I("AG_WIFI", "AP netif created");
    const wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    err = esp_wifi_init(&init);
    if (err != ESP_OK) {
        AG_DIAG_E("AG_WIFI", "esp_wifi_init failed " AG_ERRF, AG_ERRV(err));
        goto fail;
    }
    pv_wifi = true;
    AG_DIAG_I("AG_WIFI", "Wi-Fi driver init");

    err = esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                              pv_event, NULL, &pv_we);
    if (err != ESP_OK) goto fail;
    err = esp_event_handler_instance_register(IP_EVENT, ESP_EVENT_ANY_ID,
                                              pv_event, NULL, &pv_ie);
    if (err != ESP_OK) goto fail;

    err = esp_wifi_set_storage(WIFI_STORAGE_RAM);
    if (err != ESP_OK) goto fail;

    esp_netif_ip_info_t ip = {0};
    IP4_ADDR(&ip.ip, 192, 168, 1, 1);
    IP4_ADDR(&ip.gw, 192, 168, 1, 1);
    IP4_ADDR(&ip.netmask, 255, 255, 255, 0);
    err = esp_netif_dhcps_stop(pv_ap);
    if (err != ESP_OK && err != ESP_ERR_ESP_NETIF_DHCP_ALREADY_STOPPED) goto fail;
    err = esp_netif_set_ip_info(pv_ap, &ip);
    if (err != ESP_OK) goto fail;
    err = esp_netif_dhcps_start(pv_ap);
    if (err != ESP_OK) goto fail;

    if (pv_saved && !pv_recovery) {
        AG_DIAG_I("AG_WIFI", "Wi-Fi mode=STA; stored profile will be used (ssid=\"%s\")", pv_profile.modemSsid);
        err = esp_wifi_set_mode(WIFI_MODE_STA);
        if (err != ESP_OK) goto fail;
        wifi_config_t config = {0};
        memcpy(config.sta.ssid, pv_profile.modemSsid, strlen(pv_profile.modemSsid));
        memcpy(config.sta.password, pv_profile.modemPass, strlen(pv_profile.modemPass));
        err = esp_wifi_set_config(WIFI_IF_STA, &config);
        if (err != ESP_OK) goto fail;
        err = airngin_transport_init(&pv_profile);
        if (err != ESP_OK) goto fail;
        err = esp_wifi_start();
        if (err != ESP_OK) {
            AG_DIAG_E("AG_WIFI", "esp_wifi_start (STA) failed " AG_ERRF, AG_ERRV(err));
            goto fail;
        }
        pv_started = true;
    } else {
        AG_DIAG_DO(pv_open_reason = pv_saved ? "stored profile is flagged for credential recovery (broker rejected it earlier)"
                                             : "no valid stored profile: automatic provisioning");
        AG_DIAG_I("AG_PROV", "%s", pv_saved ? "stored profile flagged for recovery: opening provisioning"
                                            : "no valid AirNgin profile: automatic provisioning required");
        err = pv_open_panel();
        if (err != ESP_OK) goto fail;
        portENTER_CRITICAL(&pv_lock);
        pv_panel_notice = true;   /* PROVISIONING_STARTED, delivered by the owner after STARTED */
        portEXIT_CRITICAL(&pv_lock);
    }

    if (xTaskCreate(pv_task, "airngin_owner", CONFIG_AIRNGIN_TASK_STACK_SIZE, NULL, 5,
                    &pv_owner) != pdPASS) {
        pv_owner = NULL;
        err = ESP_ERR_NO_MEM;
        AG_DIAG_E("AG_LIFE", "owner task creation failed (out of memory)");
        goto fail;
    }
    AG_DIAG_I("AG_LIFE", "owner task created (stack %u bytes), gated until STARTED is delivered", (unsigned)CONFIG_AIRNGIN_TASK_STACK_SIZE);
    return ESP_OK;

fail:
    {
        const esp_err_t cleanup_err = pv_cleanup(true);
        if (cleanup_err != ESP_OK) {
            ESP_LOGE(TAG, "start failed (%s) and cleanup is incomplete (%s); "
                          "the next airngin_start() will finish it",
                     esp_err_to_name(err), esp_err_to_name(cleanup_err));
        }
    }
    return err;
}

esp_err_t airngin_managed_stop(void)
{
    if (airngin_managed_in_owner_task()) return ESP_ERR_INVALID_STATE;

    if (pv_owner) {
        if (!pv_flags) return ESP_ERR_INVALID_STATE;
        xEventGroupSetBits(pv_flags, PV_FLAG_STOP_REQUEST);
        const EventBits_t bits = xEventGroupWaitBits(pv_flags, PV_FLAG_OWNER_PARKED,
                                                      pdFALSE, pdTRUE,
                                                      pdMS_TO_TICKS(PV_STOP_WAIT_MS));
        if (!(bits & PV_FLAG_OWNER_PARKED)) {
            /* Owner still busy (e.g. a long command callback). Nothing was touched:
             * the stop request stays latched and a later call resumes the wait. */
            return ESP_ERR_TIMEOUT;
        }
        vTaskDelete(pv_owner);   /* parked: holds no lock and never touches shared state */
        pv_owner = NULL;
    }
    return pv_cleanup(true);
}
