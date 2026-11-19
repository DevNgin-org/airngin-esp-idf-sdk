# Public API reference

[Documentation index](README.md) · [فارسی](../fa/api-reference.md)


The canonical public header is `components/airngin/include/airngin.h`.

## Lifecycle

| API | Purpose |
|---|---|
| `AIRNGIN_CONFIG_DEFAULT()` | build-time defaults |
| `airngin_init()` | validate/copy config; no networking |
| `airngin_start()` | start runtime |
| `airngin_stop()` | stop runtime; retry if shutdown remains incomplete |
| `airngin_deinit()` | release singleton config after stop |
| `airngin_get_state()` | lifecycle snapshot |

## Status

```c
airngin_status_t st = AIRNGIN_STATUS_INIT;
airngin_get_status(&st);
airngin_is_ready();
```

Status includes network mode/connectivity, clock trust, MQTT connected/ready, credential/provisioning state, `ready`, and RX/TX counters.

## Publish/report

```c
esp_err_t airngin_publish(const char *key, const char *value);
esp_err_t airngin_report(const char *key, const char *value);
```

Non-blocking, copies input, requires `ready=true`.

## Provisioning

```c
airngin_request_provisioning();
airngin_cancel_provisioning();
```

Managed mode only.

## External network

```c
airngin_external_network_set_connected(bool connected);
airngin_external_set_cloud_credentials(const airngin_cloud_credentials_t *credentials);
```

## Time

```c
airngin_time_subscribe(source);
airngin_time_unsubscribe();
airngin_time_get_latest(&info);
```

## Cloud Database

```c
airngin_database_set(key, value, &request_id);
airngin_database_get(key, &request_id);
airngin_database_delete(key, &request_id);
```

Outcome arrives in `AIRNGIN_EVENT_DATABASE_RESULT`.

## Notifications

```c
airngin_send_notification_to_center(code);
airngin_send_notification_to_user(code, channel);
airngin_send_sms_to_center(code);
airngin_send_sms_to_user(code);
airngin_send_push_to_user(code);
```

`AIRNGIN_NOTIFICATION_SMS=20`, `AIRNGIN_NOTIFICATION_PUSH=30`.

## Command-result helpers

```c
airngin_command_result_set(result, value);
airngin_command_result_set_key(result, key);
```

## Events

Lifecycle: STARTED, STOPPED. Provisioning: STARTED, STOPPED, SUCCESS, TIMEOUT, FAILED, CANCELLED. Network: CONNECTED/DISCONNECTED. MQTT: READY/DISCONNECTED/CREDENTIALS_REJECTED. Services: TIME_RECEIVED, DATABASE_RESULT.

Command handlers and most runtime events execute on the AirNgin owner task; keep callbacks short and never stop/deinit the SDK from the owner-task callback.

For exact return codes, size limits and pointer lifetimes, the comments in `airngin.h` are authoritative.
