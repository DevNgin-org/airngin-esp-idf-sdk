# امنیت: TLS و AES

[فهرست مستندات](README.md) · [English](../en/security-aes.md)


دو مفهوم جدا را با هم اشتباه نکنید.

## TLS

TLS امنیت transport بین Device و MQTT Broker را فراهم می‌کند. SDK فعلی اتصال MQTT امن روی پورت 8883 را با certificate و hostname verification استفاده می‌کند.

```text
Device
  │ TLS
  ▼
mqtt.airngin.com:8883
```

مستند رسمی AirNgin: [TLS در AirNgin](https://docs.airngin.com/fa/docs/tutorial-security/device-security-with-tls/)

## PLAIN یعنی چه؟

وقتی:

```text
# CONFIG_AIRNGIN_USE_AES is not set
```

payload application-layer به شکل JSON معمولی AirNgin است، اما **خود MQTT همچنان داخل TLS است**. بنابراین PLAIN به معنی TCP بدون رمزنگاری نیست.

## AES application layer

وقتی:

```text
CONFIG_AIRNGIN_USE_AES=y
```

SDK همان logical JSON را با AES-256-GCM در envelope AirNgin قرار می‌دهد و از topicهای `/AES` برای command/publish اصلی استفاده می‌کند.

ویژگی‌های پیاده‌سازی فعلی:

- key: 32 bytes، Base64 در provisioning/external config
- nonce: 12 bytes
- tag: 16 bytes
- authenticated encryption: AES-256-GCM
- clock trusted برای timestamp envelope لازم است
- بدون plaintext fallback

## Managed و External

Managed: `encryptionKey` باید در provisioning معتبر باشد.

External:

```c
airngin_cloud_credentials_t cloud = {
    // ...
    .encryption_key = "BASE64_32_BYTE_KEY"
};
```

## Diagnostics در AES

با diagnostics معمولی envelope و metadata قابل مشاهده‌اند ولی decrypted plaintext چاپ نمی‌شود. plaintext فقط وقتی `CONFIG_AIRNGIN_DIAGNOSTIC_LOG_SECRETS=y` هم باشد قابل log است. AES key حتی در log معمولی چاپ نمی‌شود.

## وضعیت اعتبارسنجی

Build/host tests موجود برای crypto و transport در repository هستند. قبل از production، interoperability و رفتار server پروژه خودتان را روی hardware واقعی تأیید کنید.

## MQTT بدون TLS

SDK 1.6.0 API عمومی برای تغییر runtime TLS ندارد. Serial test console فقط `mqtt tls status` را به‌صورت استاندارد ارائه می‌کند؛ حالت insecure اگر compile شود هم تا وقتی endpoint server تأیید نشده `ESP_ERR_NOT_SUPPORTED` است. هیچ port غیرTLS را در product code فرض نکنید.
