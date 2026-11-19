# AirNgin ESP-IDF component

Reusable native-C AirNgin SDK component for ESP-IDF 5.5.x. Current component version: **1.6.0**.

Developer guides: [Persian](../../docs/fa/README.md) · [English](../../docs/en/README.md).
The public API contract is `include/airngin.h`; this component README is a compact integration note.

## Install locally

Copy this directory to `<your-project>/components/airngin`, then `#include "airngin.h"`.

```c
static esp_err_t on_command(const airngin_command_t *command,
                            airngin_command_result_t *result, void *ctx)
{
    (void)ctx;
    return airngin_command_result_set(result, "ok");   /* interpret command->key/value here */
}

void app_main(void)
{
    airngin_config_t config = AIRNGIN_CONFIG_DEFAULT();
    config.command_handler = on_command;
    ESP_ERROR_CHECK(airngin_init(&config));
    ESP_ERROR_CHECK(airngin_start());
}
```

## Required application configuration (managed mode; not needed with `CONFIG_AIRNGIN_ENABLE_MANAGED_WIFI=n`)

```text
CONFIG_HTTPD_MAX_URI_LEN=12298
# CONFIG_HTTPD_LOG_PURGE_DATA is not set
```

`12298` is the legacy GET `/set?data=` limit (percent-encoded 4096-byte profile). A component cannot safely set another
component's Kconfig value, so the build **fails with an explanatory static assertion** if it is lower, and with an
`#error` if `CONFIG_HTTPD_LOG_PURGE_DATA` (which could log credentials) is enabled. Set a per-product
`CONFIG_AIRNGIN_PROVISIONING_PASSWORD`; the default `00000000` is public.

See `examples/minimal_consumer` in the repository.

## Runtime APIs (1.1.0)

```c
airngin_report("output", "on");              /* unsolicited state; queued, sent by the owner task */
airngin_status_t st = AIRNGIN_STATUS_INIT;
airngin_get_status(&st);                     /* st.ready == RUNNING && Wi-Fi && trusted clock && MQTT subscribed */
airngin_request_provisioning();              /* app owns the button; AirNgin owns provisioning */
```

Event handler: `void on_event(const airngin_event_data_t *event, void *ctx)`. See `API.md` for event ordering, publish
semantics (bounded copy, no offline buffering, discarded on disconnect) and the manual re-provisioning flow.

## Diagnostic logging (development)

`CONFIG_AIRNGIN_DIAGNOSTIC_LOGS` (+ `_VERBOSE`, and the dangerous `_LOG_SECRETS`) print what the state machine is doing and why - lifecycle, Wi-Fi events with reason names,
provisioning, NVS, SNTP, MQTT connect/error/CONNACK, commands, publish - without changing behaviour. Everything compiles out when the master switch is `n`
(the library default). Passwords and the MQTT username are never printed unless `_LOG_SECRETS=y`. See `DIAGNOSTICS.md` (policy, tags, sample logs).

## Network modes (1.2.0)

**Managed Wi-Fi** (default): AirNgin owns Wi-Fi, the default STA/AP netifs, SNTP, provisioning and MQTT. Credentials come from the provisioned NVS profile.

**External** (`cfg.network_mode = AIRNGIN_NETWORK_EXTERNAL`): the **host** owns the network (Wi-Fi, Ethernet, PPP, ...), the netifs and time acquisition. AirNgin owns
only MQTT, TLS, the AirNgin protocol, its queues and callbacks, and takes cloud credentials from `cfg.cloud_credentials`. It never calls `esp_wifi_*`, creates/destroys
Wi-Fi netifs, touches SNTP, the HTTP server or NVS. Tell it about connectivity with `airngin_external_network_set_connected(bool)`.

```c
/* Ethernet example */
static void on_ip(void *a, esp_event_base_t b, int32_t id, void *d) { airngin_external_network_set_connected(true); }
static void on_eth(void *a, esp_event_base_t b, int32_t id, void *d) { if (id == ETHERNET_EVENT_DISCONNECTED) airngin_external_network_set_connected(false); }
```

External mode reconnects `CONFIG_AIRNGIN_EXTERNAL_RECONNECT_DELAY_MS` (3 s) after the host reports "network up" (managed Wi-Fi keeps its 60 s restoration delay), and
`airngin_external_set_cloud_credentials()` replaces the cloud credentials at run time - e.g. to recover from `CREDENTIALS_REJECTED` - without restarting AirNgin.

An external-only project can set `CONFIG_AIRNGIN_ENABLE_MANAGED_WIFI=n`: no Wi-Fi/provisioning/SNTP/NVS-profile code is compiled and `CONFIG_HTTPD_MAX_URI_LEN` is not required.

## Managed network contract (v1)

While running, AirNgin has **exclusive ownership** of the Wi-Fi driver, the default STA netif (`WIFI_STA_DEF`), the
default AP netif (`WIFI_AP_DEF`) and its SNTP session. If the application already created any of these,
`airngin_start()` returns `ESP_ERR_INVALID_STATE` (it does not abort and does not adopt them).
NVS, esp-netif core and the default event loop are **shared**: AirNgin initializes them if needed and never
deinitializes, erases or deletes them (the event loop lives for the process lifetime once created).

## NVS policy

If `nvs_flash_init()` fails with no-free-pages / new-version, the error is returned from `airngin_start()`.
AirNgin never erases the default NVS partition; the host decides. Profile data: namespace `airngin`, key `profile`.

## Lifecycle, callbacks, lifetimes

See `API.md` and the header. Key rules: `airngin_stop()`/`airngin_deinit()` must not be called from command or
runtime-event callbacks (they fail with `ESP_ERR_INVALID_STATE`); a timed-out stop leaves state STOPPING and can be
retried; `user_ctx` must outlive a successful `airngin_stop()`.

## Tunables

`CONFIG_AIRNGIN_TASK_STACK_SIZE` (16384), `CONFIG_AIRNGIN_COMMAND_QUEUE_DEPTH` (8, ~4.1 KB each), `CONFIG_AIRNGIN_TX_QUEUE_DEPTH` (8, pointer slots + exact-size blocks, worst ~590 B each),
`CONFIG_AIRNGIN_STACK_DIAGNOSTICS` (debug: logs the owner-task stack high-water mark after each command).

## TLS

The public broker CA is embedded from `airngin-root-ca.pem`; certificate and hostname verification stay enabled.
