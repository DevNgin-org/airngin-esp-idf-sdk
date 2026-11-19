# دریافت زمان از AirNgin

[فهرست مستندات](README.md) · [English](../en/time.md)


AirNgin یک feed دوره‌ای زمان دارد. این API **request/response نیست**؛ شما subscribe می‌کنید و سرور تقریباً هر 5 دقیقه packet می‌فرستد.

## UTC یا Tehran

```c
airngin_time_subscribe(AIRNGIN_TIME_SOURCE_UTC);
```

Topic:

```text
<projectCode>/Time
```

یا:

```c
airngin_time_subscribe(AIRNGIN_TIME_SOURCE_TEHRAN);
```

Topic:

```text
<projectCode>/Time/Tehran
```

طبق مستند رسمی، payload شامل `time`, `date`, `dayOfWeek`, `dayOfYear`, `weekNumber` است. SDK رشته‌های عددی ASCII، فارسی و Arabic-Indic را parse می‌کند.

## دریافت Event

```c
case AIRNGIN_EVENT_TIME_RECEIVED:
    ESP_LOGI(TAG, "%04u/%02u/%02u %02u:%02u:%02u",
             event->data.time.year,
             event->data.time.month,
             event->data.time.day,
             event->data.time.hour,
             event->data.time.minute,
             event->data.time.second);
    break;
```

## خواندن آخرین مقدار

```c
airngin_time_info_t t;
if (airngin_time_get_latest(&t) == ESP_OK) {
    // use t
}
```

قبل از اولین packet، `ESP_ERR_NOT_FOUND` برمی‌گردد.

## قطع Subscription

```c
airngin_time_unsubscribe();
```

آخرین packet در cache باقی می‌ماند.

## نکات مهم

- Time topic عمومی است و حتی در AES build، `/AES` نمی‌گیرد.
- Time feed روی `ready` اثر ندارد؛ readiness مربوط به personal command subscription است.
- این feed جایگزین ساعت bootstrap برای TLS نیست. قبل از MQTT/TLS، system clock باید از SNTP/RTC معتبر باشد.

مستند رسمی: [دریافت ساعت جاری](https://docs.airngin.com/fa/docs/tutorial-time/getting-started/)
