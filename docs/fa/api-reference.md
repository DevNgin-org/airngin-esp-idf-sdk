# مرجع API عمومی

[فهرست مستندات](README.md) · [English](../en/api-reference.md)


منبع اصلی API: `components/airngin/include/airngin.h`.

## Lifecycle

| API | کاربرد | نکته |
|---|---|---|
| `AIRNGIN_CONFIG_DEFAULT()` | config پیش‌فرض build | همیشه از این شروع کنید |
| `airngin_init()` | validate/copy config | شبکه را شروع نمی‌کند |
| `airngin_start()` | شروع runtime | از `INITIALIZED` |
| `airngin_stop()` | توقف runtime | اگر shutdown ناقص باشد state در `STOPPING` می‌ماند و قابل retry است |
| `airngin_deinit()` | آزادکردن singleton config | بعد از stop موفق |
| `airngin_get_state()` | lifecycle snapshot | non-blocking |

## Status

```c
airngin_status_t st = AIRNGIN_STATUS_INIT;
airngin_get_status(&st);
bool ready = airngin_is_ready();
```

فیلدهای مهم: `lifecycle`, `network_mode`, `network_connected`, `clock_trusted`, `mqtt_connected`, `mqtt_ready`, `credentials_available`, `credentials_rejected`, `provisioning_active`, `ready`, `rx_dropped`, `tx_rejected`, `tx_failed`.

## Publish / Report

```c
esp_err_t airngin_publish(const char *key, const char *value);
esp_err_t airngin_report(const char *key, const char *value);
```

Non-blocking؛ stringها قبل از return کپی می‌شوند؛ نیازمند `ready=true`.

## Managed Provisioning

```c
esp_err_t airngin_request_provisioning(void);
esp_err_t airngin_cancel_provisioning(void);
```

در External mode: `ESP_ERR_NOT_SUPPORTED`.

## External Network

```c
esp_err_t airngin_external_network_set_connected(bool connected);
esp_err_t airngin_external_set_cloud_credentials(const airngin_cloud_credentials_t *credentials);
```

اولی وضعیت IP میزبان را اعلام می‌کند؛ دومی credential runtime را بدون restart عوض می‌کند.

## Time

```c
esp_err_t airngin_time_subscribe(airngin_time_source_t source);
esp_err_t airngin_time_unsubscribe(void);
esp_err_t airngin_time_get_latest(airngin_time_info_t *out);
```

Source: `AIRNGIN_TIME_SOURCE_UTC` یا `AIRNGIN_TIME_SOURCE_TEHRAN`.

## Cloud Database

وقتی feature compile شده باشد:

```c
esp_err_t airngin_database_set(const char *key, const char *value, uint32_t *request_id);
esp_err_t airngin_database_get(const char *key, uint32_t *request_id);
esp_err_t airngin_database_delete(const char *key, uint32_t *request_id);
```

نتیجه در `AIRNGIN_EVENT_DATABASE_RESULT` است. `request_id` محلی SDK است و به server ارسال نمی‌شود.

## Notifications

```c
esp_err_t airngin_send_notification_to_center(const char *code);
esp_err_t airngin_send_notification_to_user(const char *code, airngin_notification_channel_t channel);
esp_err_t airngin_send_sms_to_center(const char *code);
esp_err_t airngin_send_sms_to_user(const char *code);
esp_err_t airngin_send_push_to_user(const char *code);
```

Channelها: SMS=20، PUSH=30. `ESP_OK` تحویل نهایی را تضمین نمی‌کند.

## Command response helpers

```c
esp_err_t airngin_command_result_set(airngin_command_result_t *result, const char *value);
esp_err_t airngin_command_result_set_key(airngin_command_result_t *result, const char *key);
```

## Callbackها

`airngin_command_handler_t` روی owner task اجرا می‌شود. بیشتر eventهای runtime هم روی owner task هستند؛ STARTED/STOPPED روی caller lifecycle task اجرا می‌شوند. callbackها کوتاه باشند و از owner task `airngin_stop/deinit` را صدا نزنند.

## Eventها

- `AIRNGIN_EVENT_STARTED`
- `AIRNGIN_EVENT_STOPPED`
- `AIRNGIN_EVENT_PROVISIONING_STARTED`
- `AIRNGIN_EVENT_PROVISIONING_STOPPED`
- `AIRNGIN_EVENT_PROVISIONING_SUCCESS`
- `AIRNGIN_EVENT_PROVISIONING_TIMEOUT`
- `AIRNGIN_EVENT_PROVISIONING_FAILED`
- `AIRNGIN_EVENT_PROVISIONING_CANCELLED`
- `AIRNGIN_EVENT_NETWORK_CONNECTED`
- `AIRNGIN_EVENT_NETWORK_DISCONNECTED`
- `AIRNGIN_EVENT_MQTT_READY`
- `AIRNGIN_EVENT_MQTT_DISCONNECTED`
- `AIRNGIN_EVENT_CREDENTIALS_REJECTED`
- `AIRNGIN_EVENT_TIME_RECEIVED`
- `AIRNGIN_EVENT_DATABASE_RESULT`

برای contract دقیق return-code و lifetime، commentهای public header مرجع نهایی هستند.
