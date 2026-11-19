# Migrating from the old AirNgin sample integration

## Old

```c
#include "airngin_native.h"
airngin_native_start();            /* plus an undocumented application symbol: */
bool airngin_bridge_dispatch(bool on);
```

## New

```c
#include "airngin.h"

static esp_err_t handle_command(const airngin_command_t *command,
                                airngin_command_result_t *result, void *ctx)
{
    /* product-specific: map command->key / command->value, then airngin_command_result_set(...) */
}

void app_main(void)
{
    airngin_config_t config = AIRNGIN_CONFIG_DEFAULT();   /* fills struct_size / api_version */
    config.command_handler = handle_command;
    ESP_ERROR_CHECK(airngin_init(&config));
    ESP_ERROR_CHECK(airngin_start());
}
```

No bridge symbol, no application code referenced by the component.

## Things to know when migrating

- Build `airngin_config_t` from `AIRNGIN_CONFIG_DEFAULT()`; a hand-built struct without `struct_size`/`api_version`
  is rejected (`ESP_ERR_INVALID_SIZE`).
- Do not call `airngin_stop()`/`airngin_deinit()` from the command or event callbacks (`ESP_ERR_INVALID_STATE`).
- If `airngin_stop()` returns an error the state stays STOPPING; call it again. Keep `user_ctx` valid until it returns `ESP_OK`.
- AirNgin needs exclusive ownership of Wi-Fi and the default Wi-Fi netifs (see README).
- Projects must set `CONFIG_HTTPD_MAX_URI_LEN=12298`.

## Deprecated compatibility wrapper

`airngin_native_start()` (component `airngin_native`) remains only for source compatibility and is **deprecated**:
it has no command handler, so inbound commands are ignored. It will be removed before the API is declared stable.

## Migrating 1.0.x -> 1.1.0

1. **Event callback signature changed** (pre-1.x API, intentional):
   ```c
   /* 1.0.x */ static void on_event(airngin_event_t event, void *ctx);
   /* 1.1.0 */ static void on_event(const airngin_event_data_t *event, void *ctx);   /* use event->type */
   ```
   `event` is valid only during the call. `AIRNGIN_EVENT_PROVISIONING_SAVED` is now `AIRNGIN_EVENT_PROVISIONING_SUCCESS`.
   New events: `PROVISIONING_STOPPED`, `PROVISIONING_TIMEOUT`, `PROVISIONING_FAILED`. `AIRNGIN_EVENT_MQTT_CONNECTED` is an alias of `MQTT_READY`
   (connected **and** subscribed).
2. New optional APIs: `airngin_publish()`, `airngin_report()`, `airngin_get_status()`, `airngin_is_ready()`, `airngin_request_provisioning()`.
   Publish is accepted only when `ready`; handle `ESP_ERR_INVALID_STATE` (not ready) and `ESP_ERR_NO_MEM` (queue full).
3. Command handlers are unchanged.
4. `airngin_native_start()` is still deprecated and still has no command handler or event handler.

## Migrating 1.5.x -> 1.6.0

Source compatible; nothing changes unless you enable `CONFIG_AIRNGIN_ENABLE_CLOUD_DATABASE`. New event `AIRNGIN_EVENT_DATABASE_RESULT` (appended; `default:` branches are unaffected) and `data.database` in the event union.
New functions `airngin_database_set/get/delete` (they return `ESP_ERR_NOT_SUPPORTED` while the feature is off). Enabling it adds `esp_http_client` and the certificate bundle (flash) and may incur AirNgin wallet charges.

## Migrating 1.4.x -> 1.5.0

Source compatible. New event `AIRNGIN_EVENT_TIME_RECEIVED` (appended; handlers with a `default:` branch are unaffected) and a new member `time` in the event data union.
New optional APIs: `airngin_time_subscribe/unsubscribe/get_latest`, `airngin_send_notification_to_center/_user` (+ sms/push wrappers). Nothing is subscribed or sent unless the application asks.
AES builds: notification APIs return `ESP_ERR_NOT_SUPPORTED` until the server team confirms the `/AES` notification topics and you set `CONFIG_AIRNGIN_NOTIFICATION_AES_CONFIRMED=y`.

## Migrating 1.3.x -> 1.4.0

Source compatible for PLAIN builds (the default): nothing changes on the wire, in NVS or in the provisioning payload.
- `airngin_cloud_credentials_t` has a new trailing member `encryption_key`. Designated initializers (the documented style) are unaffected; a positional initializer must append `NULL` to avoid `-Wmissing-field-initializers`.
- To use AES: set `CONFIG_AIRNGIN_USE_AES=y`, provision a Base64 32-byte `encryptionKey` (managed) or set `encryption_key` (external), and make sure the server publishes on the `/AES` topics. Devices provisioned by a PLAIN firmware have no key: an AES firmware ignores their profile and opens provisioning.
- Switching a device back from AES to PLAIN needs no migration: the legacy profile blob is untouched, and the next PLAIN save removes the unused key entry.
- The AES hardware-test image is larger; if your app partition is the default 1 MB, select `CONFIG_PARTITION_TABLE_SINGLE_APP_LARGE` (same NVS location, so stored profiles survive).

## Migrating 1.2.x -> 1.3.0

Source compatible; no action required.
- New `airngin_cancel_provisioning()` and event `AIRNGIN_EVENT_PROVISIONING_CANCELLED` (appended; existing values unchanged). Event handlers with a `default:` branch keep working.
  A `PROVISIONING_STOPPED` now also follows a `CANCELLED`.
- The hardware-test app's GPIO16 trigger changed from "connect to GND" to "hold LOW for 10 s" (toggle). Applications with their own button code are not affected.

## Migrating 1.2.0 -> 1.2.1

Source compatible. Behaviour differences in EXTERNAL mode only:

- Reconnect after a host "network up" is ~3 s (was 60 s). Tune with `CONFIG_AIRNGIN_EXTERNAL_RECONNECT_DELAY_MS` or `cfg.external_reconnect_delay_ms`
  (`AIRNGIN_CONFIG_DEFAULT()` fills it in; hand-built configs from API version 2 get the Kconfig default).
- After `AIRNGIN_EVENT_CREDENTIALS_REJECTED` you no longer need stop/deinit/init: call `airngin_external_set_cloud_credentials(&corrected)`.
- `airngin_status_t` has a new trailing field `credentials_rejected`.

```c
static void on_event(const airngin_event_data_t *e, void *ctx)
{
    if (e->type == AIRNGIN_EVENT_CREDENTIALS_REJECTED) s_need_new_credentials = true;   /* fetch them in your own task */
}
/* later, in your task: */
airngin_external_set_cloud_credentials(&corrected);   /* copied; ends the old session, discards queued TX, reconnects */
```

## Migrating 1.1.0 -> 1.2.0

Managed-Wi-Fi applications keep working; fix these compile-time differences:

| 1.1.0 | 1.2.0 |
|---|---|
| `status.wifi_connected` | `status.network_connected` (same meaning in managed mode) |
| `status.provisioned` | `status.credentials_available` (managed: a valid stored profile) |
| `AIRNGIN_EVENT_WIFI_CONNECTED/DISCONNECTED` | `AIRNGIN_EVENT_NETWORK_CONNECTED/DISCONNECTED` (old names still compile as aliases) |
| `event->data.wifi.reason` | `event->data.network.reason` (+ `event->data.network.source`) |
| `AIRNGIN_NETWORK_MANAGED` | `AIRNGIN_NETWORK_MANAGED_WIFI` (old name is an alias) |

`AIRNGIN_CONFIG_DEFAULT()` still selects managed mode. A config struct built against API version 1 (without `cloud_credentials`) is still accepted.

### Switching to an application-owned network (new)

```c
const airngin_cloud_credentials_t cloud = { "PROJ", "broker.example.com", "user", "pass", "client-id" };
airngin_config_t cfg = AIRNGIN_CONFIG_DEFAULT();
cfg.network_mode = AIRNGIN_NETWORK_EXTERNAL;
cfg.cloud_credentials = &cloud;                  /* copied; may be released after airngin_init() */
airngin_init(&cfg);
airngin_external_network_set_connected(true);    /* optional: network already up */
airngin_start();
/* in your IP_EVENT / ETH_EVENT / PPP handler: */
airngin_external_network_set_connected(got_ip);
```

Ethernet: call `airngin_external_network_set_connected(true)` in your `IP_EVENT_ETH_GOT_IP` handler and `(false)` on `ETHERNET_EVENT_DISCONNECTED`.
The host sets the system time itself (SNTP, cellular, RTC). There is no provisioning panel in this mode. See `examples/external_network_consumer`.
Optionally set `CONFIG_AIRNGIN_ENABLE_MANAGED_WIFI=n` in an external-only project to leave out all Wi-Fi/provisioning code.
