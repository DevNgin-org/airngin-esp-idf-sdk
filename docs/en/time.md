# AirNgin time feed

[Documentation index](README.md) · [فارسی](../fa/time.md)


This is a subscription, not an on-demand request. AirNgin broadcasts the time approximately every five minutes.

```c
airngin_time_subscribe(AIRNGIN_TIME_SOURCE_UTC);     // <project>/Time
airngin_time_subscribe(AIRNGIN_TIME_SOURCE_TEHRAN);  // <project>/Time/Tehran
```

The official payload contains `time`, `date`, `dayOfWeek`, `dayOfYear` and `weekNumber`. The parser accepts ASCII, Persian and Arabic-Indic numeric digits.

## Event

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

## Latest cached packet

```c
airngin_time_info_t t;
if (airngin_time_get_latest(&t) == ESP_OK) {
    // use t
}
```

Before the first valid packet this returns `ESP_ERR_NOT_FOUND`.

Stop following the feed with `airngin_time_unsubscribe()`; the last valid value remains cached.

Time topics are public and do not gain `/AES` in AES builds. The feed does not replace the trusted system clock required to bootstrap TLS.

Official AirNgin page: [https://docs.airngin.com/fa/docs/tutorial-time/getting-started/](https://docs.airngin.com/fa/docs/tutorial-time/getting-started/)
