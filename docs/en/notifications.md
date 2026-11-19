# SMS and push notifications

[Documentation index](README.md) · [فارسی](../fa/notifications.md)


The SDK can explicitly request a preconfigured AirNgin message to the product producer/center or the device owner.

> These services may consume AirNgin wallet credit. The SDK never sends paid messages automatically on boot, reconnect or error.

## Producer / center

```c
airngin_send_notification_to_center("1002");
// or
airngin_send_sms_to_center("1002");
```

PLAIN topic:

```text
<projectCode>/SendNotificationToCenter
```

Logical payload:

```json
{"code":"1002"}
```

## Owner SMS

```c
airngin_send_notification_to_user("1002", AIRNGIN_NOTIFICATION_SMS);
airngin_send_sms_to_user("1002");
```

SMS channel value is 20.

## Owner push

```c
airngin_send_notification_to_user("1002", AIRNGIN_NOTIFICATION_PUSH);
airngin_send_push_to_user("1002");
```

Push channel value is 30.

`ESP_OK` means the SDK accepted/queued the request; it is not delivery confirmation.

Notifications require MQTT ready and are not buffered offline.

`CONFIG_AIRNGIN_NOTIFICATION_TYPE_AS_STRING=y` is a compatibility switch for deployments that require `"type":"20"` instead of numeric `"type":20`.

In AES builds the SDK refuses notification calls unless `/AES` notification support was explicitly confirmed with `CONFIG_AIRNGIN_NOTIFICATION_AES_CONFIRMED=y`; it never silently downgrades to plaintext.

Official page: [https://docs.airngin.com/fa/docs/tutorial-sms-notfictaion-gateway/send-message-to-own/](https://docs.airngin.com/fa/docs/tutorial-sms-notfictaion-gateway/send-message-to-own/)
