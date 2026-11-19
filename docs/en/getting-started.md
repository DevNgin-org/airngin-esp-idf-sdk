# Getting started

[Documentation index](README.md) · [فارسی](../fa/getting-started.md)


## What does the SDK do?

AirNgin SDK is the connectivity/protocol layer for an ESP32-S3 Direct Device. Your application owns product logic; the SDK owns the AirNgin protocol, MQTT/TLS, bounded RX/TX queues, command dispatch, and optional services.

In the default `AIRNGIN_NETWORK_MANAGED_WIFI` mode it also owns Wi-Fi, SNTP and provisioning.

## Requirements

- ESP32-S3
- ESP-IDF `>=5.5,<6.0` (this repository was developed/validated with 5.5.4)
- Standard ESP-IDF/CMake project
- A valid AirNgin Device/Project

## Minimal integration

See [`examples/minimal_consumer`](../../examples/minimal_consumer/).

```c
#include "airngin.h"
#include "esp_log.h"

static esp_err_t on_command(const airngin_command_t *cmd,
                            airngin_command_result_t *result,
                            void *ctx)
{
    (void)ctx;
    ESP_LOGI("app", "key=%s value=%s", cmd->key, cmd->value);
    return airngin_command_result_set(result, "ok");
}

void app_main(void)
{
    airngin_config_t cfg = AIRNGIN_CONFIG_DEFAULT();
    cfg.command_handler = on_command;

    ESP_ERROR_CHECK(airngin_init(&cfg));
    ESP_ERROR_CHECK(airngin_start());
}
```

## Lifecycle

```text
UNINITIALIZED --init--> INITIALIZED --start--> STARTING --> RUNNING
RUNNING --stop--> STOPPING --success--> INITIALIZED --deinit--> UNINITIALIZED
```

`airngin_init()` copies/validates configuration; `airngin_start()` starts runtime networking/tasks.

## Ready state

```c
airngin_status_t st = AIRNGIN_STATUS_INIT;
airngin_get_status(&st);
if (st.ready) airngin_publish("temperature", "25");
```

`ready` means `RUNNING + network_connected + clock_trusted + mqtt_ready`.

Next: [Managed Wi-Fi](managed-wifi.md), [External network](external-network.md), [Configuration](configuration.md).

Official platform docs: [https://docs.airngin.com/](https://docs.airngin.com/)
