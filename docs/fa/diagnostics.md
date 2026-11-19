# Diagnostics

[فهرست مستندات](README.md) · [English](../en/diagnostics.md)


Diagnostics برای development و hardware validation است و نباید به رفتار protocol وابستگی ایجاد کند.

## گزینه‌ها

```text
CONFIG_AIRNGIN_DIAGNOSTIC_LOGS
CONFIG_AIRNGIN_DIAGNOSTIC_VERBOSE
CONFIG_AIRNGIN_DIAGNOSTIC_LOG_SECRETS
CONFIG_AIRNGIN_STACK_DIAGNOSTICS
```

## سطح عادی

با `CONFIG_AIRNGIN_DIAGNOSTIC_LOGS=y` می‌توانید lifecycle، network، MQTT، provisioning، Time، Database و RX/TX را دنبال کنید. secretها به‌صورت plaintext چاپ نمی‌شوند.

## Verbose

`CONFIG_AIRNGIN_DIAGNOSTIC_VERBOSE=y` جزئیات بیشتری مثل topic/payloadهای PLAIN، queue و snapshotهای heap/stack می‌دهد.

## Secret logging

```text
CONFIG_AIRNGIN_DIAGNOSTIC_LOG_SECRETS=y
```

می‌تواند Wi-Fi/MQTT credential و provisioning data را چاپ کند. این گزینه فقط برای debug کوتاه‌مدت است. Firmware با این گزینه را منتشر نکنید و log را share عمومی نکنید.

## RX visibility

Diagnostics جدید RX این مسیرها را نشان می‌دهد:

- MQTT topic و payload کامل PLAIN
- command parse‌شده
- AES envelope metadata؛ plaintext فقط با secret logging
- Time raw + parsed
- Cloud Database HTTPS response raw + parsed
- SUBACK / PUBACK / disconnect
- unknown/invalid topic/payload reason

بافرها با length صریح و chunked logging چاپ می‌شوند؛ embedded NUL باعث overflow یا truncation C-string نمی‌شود.

## Tagهای رایج

```text
AG_LIFE  lifecycle
AG_NET   network
AG_WIFI  managed Wi-Fi
AG_TIME  clock/SNTP
AG_PROV  provisioning
AG_NVS   profile storage
AG_MQTT  MQTT/TLS
AG_RX    incoming data
AG_TX    outgoing data
AG_CMD   parsed commands
AG_DB    Cloud Database
AG_DIAG  heap/stack/status snapshots
```

جزئیات engineering-level موجود در [`components/airngin/DIAGNOSTICS.md`](../../components/airngin/DIAGNOSTICS.md) را هم می‌توانید ببینید.
