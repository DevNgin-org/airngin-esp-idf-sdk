# Publish and report

[Documentation index](README.md) · [فارسی](../fa/publish-report.md)


```c
airngin_publish(key, value);
airngin_report(key, value);
```

In SDK 1.6.0 they intentionally have the same wire behavior. The separate `report` API leaves room for a future protocol distinction without forcing application changes.

```c
esp_err_t err = airngin_publish("ch1", "on");
if (err != ESP_OK) {
    ESP_LOGW(TAG, "publish failed: %s", esp_err_to_name(err));
}
```

## Asynchronous semantics

`ESP_OK` means accepted into the bounded SDK queue, not delivered to the cloud.

- key/value are copied before return
- accepted only while `ready=true`
- queue full/allocation failure returns `ESP_ERR_NO_MEM`
- unsent queued messages are discarded when the MQTT session ends; they are not replayed after reconnect

PLAIN logical payload:

```json
[{"key":"ch1","value":"on"}]
```

Topic:

```text
<projectCode>/DeviceToServer
```

QoS 1. AES builds seal the same logical JSON and use the `/AES` topic.

Serial test console:

```text
airngin> publish ch1 on
airngin> report ch1 on
```
