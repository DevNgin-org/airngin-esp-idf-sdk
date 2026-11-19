# شروع سریع

[فهرست مستندات](README.md) · [English](../en/getting-started.md)


## SDK چه کاری انجام می‌دهد؟

AirNgin SDK لایه اتصال یک Direct Device مبتنی بر ESP32-S3 به AirNgin است. برنامه شما منطق محصول را نگه می‌دارد و SDK مسئول ارتباط AirNgin، صف‌های RX/TX، MQTT/TLS، پردازش فرمان و سرویس‌های اختیاری می‌شود.

در حالت پیش‌فرض `AIRNGIN_NETWORK_MANAGED_WIFI`، خود SDK همچنین Wi-Fi، SNTP و Provisioning را مدیریت می‌کند.

## پیش‌نیازها

- ESP32-S3
- ESP-IDF `>=5.5,<6.0` (نسخه توسعه و تست این مخزن: 5.5.4)
- پروژه CMake استاندارد ESP-IDF
- یک Device/Project معتبر در AirNgin

## ساده‌ترین راه شروع

نمونه [`examples/minimal_consumer`](../../examples/minimal_consumer/) را ببینید.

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

static void on_event(const airngin_event_data_t *event, void *ctx)
{
    (void)ctx;
    if (event->type == AIRNGIN_EVENT_MQTT_READY) {
        ESP_LOGI("app", "AirNgin ready");
    }
}

void app_main(void)
{
    airngin_config_t cfg = AIRNGIN_CONFIG_DEFAULT();
    cfg.command_handler = on_command;
    cfg.event_handler = on_event;

    ESP_ERROR_CHECK(airngin_init(&cfg));
    ESP_ERROR_CHECK(airngin_start());
}
```

## چرخه عمر

```text
UNINITIALIZED
   │ airngin_init()
   ▼
INITIALIZED
   │ airngin_start()
   ▼
STARTING → RUNNING
   │
   │ airngin_stop()
   ▼
STOPPING → INITIALIZED
   │ airngin_deinit()
   ▼
UNINITIALIZED
```

`airngin_start()` شبکه را راه‌اندازی می‌کند؛ `airngin_init()` فقط تنظیمات را کپی و اعتبارسنجی می‌کند.

## چه زمانی دستگاه آماده ارسال است؟

```c
airngin_status_t st = AIRNGIN_STATUS_INIT;
airngin_get_status(&st);

if (st.ready) {
    airngin_publish("temperature", "25");
}
```

`ready` یعنی: `RUNNING + network_connected + clock_trusted + mqtt_ready`.

## قدم بعدی

- اگر می‌خواهید SDK خودش Wi-Fi را مدیریت کند: [Managed Wi-Fi](managed-wifi.md)
- اگر برنامه شما Wi-Fi/Ethernet/PPP دارد: [External Network](external-network.md)
- برای تنظیمات کامل: [Configuration](configuration.md)

مستند رسمی پلتفرم: [https://docs.airngin.com/](https://docs.airngin.com/)
