# ارسال داده و گزارش وضعیت

[فهرست مستندات](README.md) · [English](../en/publish-report.md)


دو API عمومی برای ارسال key/value دارید:

```c
airngin_publish(key, value);
airngin_report(key, value);
```

## تفاوت Publish و Report

در SDK 1.6.0 هر دو از نظر wire-format یک رفتار دارند و روی همان مسیر device-to-server ارسال می‌شوند. نام `report` برای این جدا نگه داشته شده که در نسخه‌های بعدی بتوان reported state را بدون تغییر کد برنامه از telemetry تفکیک کرد.

## مثال

```c
esp_err_t err = airngin_publish("ch1", "on");
if (err != ESP_OK) {
    ESP_LOGW(TAG, "publish failed: %s", esp_err_to_name(err));
}
```

یا:

```c
airngin_report("temperature", "25.4");
```

## رفتار Async

`ESP_OK` یعنی پیام در صف SDK پذیرفته شده، نه اینکه Cloud آن را دریافت کرده است.

- caller block نمی‌شود.
- key/value قبل از return کپی می‌شوند.
- فقط وقتی `ready=true` است پذیرفته می‌شود.
- صف پر/کمبود حافظه → `ESP_ERR_NO_MEM`.
- اگر MQTT session تمام شود، پیام‌های queue شده و ارسال‌نشده discard می‌شوند؛ بعد از reconnect خودکار resend نمی‌شوند.

## Wire format

در PLAIN mode، logical payload فعلی به شکل زیر ساخته می‌شود:

```json
[{"key":"ch1","value":"on"}]
```

و روی:

```text
<projectCode>/DeviceToServer
```

با QoS 1 ارسال می‌شود.

در AES build همان logical JSON با envelope AES روی `/AES` ارسال می‌شود.

## تست با Serial Console

```text
airngin> publish ch1 on
airngin> report ch1 on
```
