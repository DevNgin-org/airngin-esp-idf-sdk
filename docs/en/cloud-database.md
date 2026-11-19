# Cloud Database

[Documentation index](README.md) · [فارسی](../fa/cloud-database.md)


Cloud Database in SDK 1.6.0 is a separate **HTTPS API**, not an MQTT topic.

Enable it with:

```text
CONFIG_AIRNGIN_ENABLE_CLOUD_DATABASE=y
```

## Operations

```c
airngin_database_set(key, value, &request_id);
airngin_database_get(key, &request_id);
airngin_database_delete(key, &request_id);
```

There is no list/query API. Setting an existing key updates it.

### SET

SDK endpoint:

```text
POST https://app.airngin.com/api/v1.0/DeviceCloud/AddNewData
Content-Type: application/x-www-form-urlencoded
```

The platform fields are `Username`, `Password`, `DeviceSerial`, `ProjectCode`, `Key`, `Value`. The SDK takes the identity from the current effective AirNgin credentials; your application passes only key/value.

### GET / DELETE

GET uses the platform `GetDeviceCloud` endpoint and DELETE uses `DeleteData`. Results are asynchronous.

## Result event

```c
case AIRNGIN_EVENT_DATABASE_RESULT: {
    const airngin_database_event_t *db = &event->data.database;
    ESP_LOGI(TAG, "op=%d id=%lu status=%s http=%d success=%d",
             db->operation, (unsigned long)db->request_id,
             esp_err_to_name(db->status), db->http_status, db->server_success);
    break;
}
```

`key`, `value` and `message` pointers are valid only during the callback; copy them if you need to retain them.

## Semantics

- `ESP_OK` from set/get/delete means accepted for asynchronous execution, not server success.
- One database request may be outstanding at a time.
- Database requires RUNNING, usable network, trusted clock and credentials. It does **not** require MQTT_READY.
- Writes/deletes are not automatically retried. A timeout can leave their outcome unknown; GET the key to verify.
- Key is 1..20 English alphanumeric characters.
- `CONFIG_AIRNGIN_DATABASE_VALUE_MAX` defaults to 4096 bytes and is an SDK memory bound.
- Current official AirNgin documentation states up to five records per device; that is platform policy, not an SDK queue limit.

## AES builds

The Cloud Database has no AirNgin application-layer AES form; HTTPS/TLS protects the request. AES builds refuse database APIs by default until you explicitly accept this with `CONFIG_AIRNGIN_DATABASE_ALLOW_IN_AES_BUILD=y`.

Official page: [https://docs.airngin.com/fa/docs/tutorial-database/getting-started/](https://docs.airngin.com/fa/docs/tutorial-database/getting-started/)
