# SMS و Push Notification

[فهرست مستندات](README.md) · [English](../en/notifications.md)


AirNgin SDK می‌تواند با **درخواست صریح برنامه** پیام تعریف‌شده در پنل AirNgin را برای تولیدکننده/Center یا دارنده ابزار ارسال کند.

> این سرویس ممکن است از کیف پول AirNgin هزینه کسر کند. SDK هیچ پیام پولی را خودکار روی boot/reconnect/error ارسال نمی‌کند.

## پیام به تولیدکننده / Center

```c
esp_err_t err = airngin_send_notification_to_center("1002");
```

Topic منطقی در PLAIN mode:

```text
<projectCode>/SendNotificationToCenter
```

Payload:

```json
{"code":"1002"}
```

Wrapper معادل:

```c
airngin_send_sms_to_center("1002");
```

## SMS به دارنده ابزار

```c
airngin_send_notification_to_user("1002", AIRNGIN_NOTIFICATION_SMS);
```

یا:

```c
airngin_send_sms_to_user("1002");
```

`AIRNGIN_NOTIFICATION_SMS = 20`.

## Push به دارنده ابزار

```c
airngin_send_notification_to_user("1002", AIRNGIN_NOTIFICATION_PUSH);
```

یا:

```c
airngin_send_push_to_user("1002");
```

`AIRNGIN_NOTIFICATION_PUSH = 30`.

## معنی ESP_OK

`ESP_OK` فقط یعنی درخواست برای ارسال در صف SDK پذیرفته شده است. پروتکل فعلی acknowledgement تحویل SMS/Push به SDK نمی‌دهد؛ بنابراین از `ESP_OK` نتیجه نگیرید که پیام واقعاً تحویل شده یا هزینه کسر شده است.

## پیش‌نیاز

برخلاف Cloud Database، Notification یک قابلیت MQTT است و باید MQTT ready باشد. offline buffering وجود ندارد.

## Number یا String برای type

پیش‌فرض SDK مقدار `type` را عدد می‌فرستد. گزینه compatibility زیر فقط برای سروری است که string بخواهد:

```text
CONFIG_AIRNGIN_NOTIFICATION_TYPE_AS_STRING=y
```

## AES build

تا زمانی که پشتیبانی backend برای notification `/AES` تأیید نشده باشد، در build AES این APIها `ESP_ERR_NOT_SUPPORTED` می‌دهند و به plaintext downgrade نمی‌کنند. فعال‌سازی فقط با `CONFIG_AIRNGIN_NOTIFICATION_AES_CONFIRMED=y` انجام می‌شود.

مستند رسمی: [ارسال پیامک به خودتان یا دارنده ابزار](https://docs.airngin.com/fa/docs/tutorial-sms-notfictaion-gateway/send-message-to-own/)
