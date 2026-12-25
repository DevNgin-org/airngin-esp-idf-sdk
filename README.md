# AirNgin ESP-IDF SDK

**AirNgin libraries · کتابخانه‌های ایر انجین**

[ESP32 CoAP](https://github.com/DevNgin-org/AirNgin-CoAP) · [STM32 CoAP LAN](https://github.com/DevNgin-org/AirNgin-CoAP-STM32-LAN) · [ESP32 MQTT](https://github.com/DevNgin-org/AirNgin-Arduino) · [STM32 MQTT LAN](https://github.com/DevNgin-org/AirNginSTM32LAN) · [ESP8266 MQTT](https://github.com/DevNgin-org/AirNgin-ESP8266-Arduino) · [Simulator](https://github.com/DevNgin-org/AirNgin-Hardware-Simulator)

**Version 1.6.0 · ESP32-S3 · ESP-IDF 5.5.x · C / FreeRTOS**

[![AirNgin SDK](https://img.shields.io/badge/AirNgin-SDK-0066FF)](https://docs.airngin.com/)
![Version](https://img.shields.io/badge/version-1.6.0-2ea44f)
![ESP-IDF](https://img.shields.io/badge/ESP--IDF-5.5.x-E7352C)
![Target](https://img.shields.io/badge/target-ESP32--S3-orange)
[![License: 0BSD](https://img.shields.io/badge/license-0BSD-brightgreen)](LICENSE)

[فارسی](docs/fa/README.md) · [English](docs/en/README.md) · [Official AirNgin Docs](https://docs.airngin.com/)

AirNgin ESP-IDF SDK is a reusable ESP-IDF component for connecting an ESP32-S3 Direct Device to AirNgin. It manages the AirNgin MQTT/TLS protocol, command dispatch, publish/report, provisioning in managed Wi-Fi mode, optional application-layer AES, the AirNgin time feed, SMS/push requests, and the optional Cloud Database HTTPS client.

> **Start here:** if you are integrating the SDK into a product, use `components/airngin`. The root application is a hardware-validation example, not a production template.

## Built for IoT product teams

Use the SDK to move from an ESP32-S3 prototype to an AirNgin-connected product with a documented C API, two network ownership models, bilingual guides, integration examples, and host-side regression tests. Device manufacturers can keep their application focused on product behavior while the component handles the AirNgin connection and protocol lifecycle.

## Main capabilities

| Capability | What the SDK provides |
|---|---|
| Managed Wi-Fi | AirNgin owns Wi-Fi STA, provisioning SoftAP, SNTP and reconnect logic |
| External network | Your application owns Wi-Fi/Ethernet/PPP/time; AirNgin owns MQTT/TLS/protocol |
| MQTT over TLS | Broker connection on port 8883 with certificate and hostname verification |
| PLAIN / AES | Compile-time application protocol mode; AES-256-GCM is additional to TLS |
| Commands | Server-to-device command parsing and application callback |
| Publish / report | Non-blocking device-to-server key/value API |
| Provisioning | Automatic, manual and cancelable managed-mode provisioning |
| Time feed | Subscribe to AirNgin UTC or Tehran time broadcasts |
| SMS / Push | Explicit requests to producer/center or device owner |
| Cloud Database | Optional HTTPS set/get/delete client |
| Diagnostics | Detailed RX/TX/state diagnostics with separate secret controls |
| Serial test console | Development-only interactive hardware validation console |

## Quick start

The smallest integration is available in [`examples/minimal_consumer`](examples/minimal_consumer/).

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

In default **managed Wi-Fi** mode, cloud credentials come from the profile created by AirNgin provisioning. If no usable profile exists, the SDK opens its provisioning SoftAP.

## Choose the right application

| Directory | Purpose |
|---|---|
| `components/airngin/` | The actual reusable SDK component |
| `examples/minimal_consumer/` | Minimal managed-mode integration |
| `examples/external_network_consumer/` | Application-owned Wi-Fi/SNTP + AirNgin external mode |
| `main/` | Full hardware-validation app: GPIO output, GPIO16 provisioning button, unified serial test console |
| `components/airngin_native/` | **Deprecated compatibility shim** for old `airngin_native_start()` users; new projects should not use it |

## Documentation

### فارسی

- [شروع سریع](docs/fa/getting-started.md)
- [نصب و ساختار پروژه](docs/fa/installation.md)
- [تنظیمات و Kconfig](docs/fa/configuration.md)
- [Managed Wi-Fi](docs/fa/managed-wifi.md)
- [External Network](docs/fa/external-network.md)
- [Provisioning](docs/fa/provisioning.md)
- [ارسال داده و گزارش وضعیت](docs/fa/publish-report.md)
- [دریافت فرمان](docs/fa/receiving-commands.md)
- [دریافت زمان](docs/fa/time.md)
- [SMS و Push Notification](docs/fa/notifications.md)
- [Cloud Database](docs/fa/cloud-database.md)
- [TLS و AES](docs/fa/security-aes.md)
- [Diagnostics](docs/fa/diagnostics.md)
- [Serial Test Console](docs/fa/serial-test-console.md)
- [مرجع API](docs/fa/api-reference.md)
- [رفع خطا](docs/fa/troubleshooting.md)

### English

- [Getting started](docs/en/getting-started.md)
- [Installation and repository layout](docs/en/installation.md)
- [Configuration and Kconfig](docs/en/configuration.md)
- [Managed Wi-Fi](docs/en/managed-wifi.md)
- [External network](docs/en/external-network.md)
- [Provisioning](docs/en/provisioning.md)
- [Publish and report](docs/en/publish-report.md)
- [Receiving commands](docs/en/receiving-commands.md)
- [Time feed](docs/en/time.md)
- [SMS and push notifications](docs/en/notifications.md)
- [Cloud Database](docs/en/cloud-database.md)
- [TLS and AES](docs/en/security-aes.md)
- [Diagnostics](docs/en/diagnostics.md)
- [Serial Test Console](docs/en/serial-test-console.md)
- [API reference](docs/en/api-reference.md)
- [Troubleshooting](docs/en/troubleshooting.md)

## Security defaults and production notes

- MQTT uses **TLS on port 8883**. PLAIN mode means “no AirNgin application-layer AES”; it does **not** mean plaintext network transport.
- `CONFIG_AIRNGIN_DIAGNOSTIC_LOG_SECRETS` and `CONFIG_AIRNGIN_DATABASE_LOG_REQUEST_PARAMS` can expose credentials. Keep them **off** in production.
- The root hardware-test project intentionally enables verbose diagnostics in its current `sdkconfig`; review all debug options before shipping.
- The default provisioning AP password in Kconfig is suitable only for bench work. Set a product-specific password.
- SMS/push and Cloud Database may consume AirNgin wallet credit; the SDK never sends paid operations automatically.

## Build

```bash
source $IDF_PATH/export.sh
idf.py build
```

The root hardware-test app uses the **Single App Large** partition layout because debug/AES/Database combinations can exceed the default 1 MB app partition. A small production application may choose a different partition layout after measuring its own binary.

## Official platform documentation

- [AirNgin Docs](https://docs.airngin.com/)
- [TLS in AirNgin](https://docs.airngin.com/fa/docs/tutorial-security/device-security-with-tls/)
- [Current time feed](https://docs.airngin.com/fa/docs/tutorial-time/getting-started/)
- [SMS / Push Notification](https://docs.airngin.com/fa/docs/tutorial-sms-notfictaion-gateway/send-message-to-own/)
- [Cloud Database](https://docs.airngin.com/fa/docs/tutorial-database/getting-started/)

## Compatibility note

`components/airngin_native` exists only as a deprecated source-compatibility shim. It cannot register the modern command/event handlers and should not be used for new integrations. See [MIGRATION.md](MIGRATION.md) for historical migration notes.

## [Try it yourself](examples/dual_switch)

Configure like minimal_consumer. Set ch1 and ch2 to on, then ch1 to off. Check the log for ch1=0 ch2=1. Both switches are virtual.
