# Serial Test Console

[فهرست مستندات](README.md) · [English](../en/serial-test-console.md)


Unified Serial Test Console یک ابزار development/hardware-validation در **برنامه ریشه** است؛ بخشی از API عمومی production نیست.

## فعال‌سازی

```text
CONFIG_AIRNGIN_SERIAL_TEST_CONSOLE=y
```

در Serial Monitor:

```text
Baud rate   : 115200
Line ending : LF
Send as     : Text
```

Prompt:

```text
airngin>
```

## فرمان‌ها

```text
help
status

publish <key> <value>
report <key> <value>

db set <key> <value>
db get <key>
db delete <key>

sms center <code>
sms user <code>
push user <code>

time utc
time tehran
time show
time off

mqtt tls status

prov status
prov start
prov cancel
```

Database commandها فقط وقتی Cloud Database در build فعال باشد نمایش داده می‌شوند.

## مثال

```text
airngin> status
airngin> publish ch1 on
airngin> report ch1 on

airngin> db set greeting "hello world"
airngin> db get greeting

airngin> sms center 1002
airngin> sms user 1002
airngin> push user 1002

airngin> time tehran
airngin> time show
```

برای `publish` و `db set`، باقی خط بعد از key به‌عنوان value گرفته می‌شود و quote خارجی اختیاری است.

## Paid services

`SMS/Push` و `Cloud Database` ممکن است هزینه داشته باشند. Console هیچ‌کدام را خودکار اجرا نمی‌کند؛ هر command دقیقاً یک API call ایجاد می‌کند.

## TLS command

`mqtt tls status` وضعیت TLS و AES را جدا نشان می‌دهد. گزینه خطرناک `CONFIG_AIRNGIN_ALLOW_INSECURE_MQTT_TEST` فقط commandهای test را compile می‌کند؛ تا وقتی endpoint plaintext server تأیید نشده، TLS off پشتیبانی نمی‌شود و نباید در production استفاده شود.

## Async events

Database result و Time event ممکن است بین promptها چاپ شوند. Console داده callback-lifetime را در صورت نیاز copy می‌کند و pointer نامعتبر نگه نمی‌دارد.
