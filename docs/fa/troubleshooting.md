# رفع خطا و عیب‌یابی

[فهرست مستندات](README.md) · [English](../en/troubleshooting.md)


## `MQTT not ready` / `ESP_ERR_INVALID_STATE` در publish

`airngin_publish/report` فقط وقتی `ready=true` هستند کار می‌کنند. `status` را بررسی کنید:

```text
network_connected
clock_trusted
mqtt_connected
mqtt_ready
credentials_rejected
```

## Clock trusted نیست

TLS certificate validation به ساعت معتبر نیاز دارد. Managed mode از SNTP داخلی استفاده می‌کند. External mode باید ساعت را خودش تأمین کند.

## دستگاه مستقیم وارد Provisioning می‌شود

معمولاً پروفایل معتبر وجود ندارد یا recovery flag به دلیل credential rejection فعال شده است. لاگ `AG_PROV` و `credentials_rejected` را ببینید.

## GPIO16 Provisioning کار نمی‌کند

GPIO16 logic فقط در root hardware app است. `CONFIG_PROVISIONING_BUTTON_GPIO` و hold/debounce را بررسی کنید. GPIO باید 10 ثانیه پیوسته LOW باشد.

## Firmware در 1MB جا نمی‌شود

AES، Database، certificate bundle و diagnostics flash را افزایش می‌دهند. برای hardware-test از `Single App Large` استفاده کنید یا featureهای غیرضروری را در product build خاموش کنید.

## Cloud Database خطای HTTP می‌دهد

- `CONFIG_AIRNGIN_ENABLE_CLOUD_DATABASE=y`
- network و clock معتبر
- credential/profile موجود
- Database به MQTT_READY نیاز ندارد
- `AIRNGIN_EVENT_DATABASE_RESULT` را کامل log کنید
- `ESP_OK` از call به معنی server success نیست

`CONFIG_AIRNGIN_DATABASE_LOG_REQUEST_PARAMS` credential را plaintext چاپ می‌کند؛ فقط برای debug کوتاه‌مدت و هرگز در firmware production.

## Serial Console فرمان را نمی‌گیرد

Serial Monitor:

```text
115200
Line ending = LF
Text mode
```

اگر `airngin>` را می‌بینید ولی command اجرا نمی‌شود، line ending را بررسی کنید.

## پورت Serial قفل است

در macOS فقط یک process باید `/dev/cu.usbmodem...` را باز کند. `idf_monitor`, VS Code Serial Monitor و `miniterm` را همزمان باز نکنید. با `lsof /dev/cu.usbmodem...` process مالک را پیدا کنید.

## `waiting for download`

```text
boot: ... DOWNLOAD(USB/UART0)
waiting for download
```

یعنی ESP32-S3 وارد ROM download bootloader شده، نه اینکه از اینترنت چیزی دانلود کند. BOOT/GPIO0 را رها و EN/RESET را بزنید، یا firmware را flash کنید.

## SDK Configuration Editor: Python mismatch

اگر project با Python قدیمی configure شده و extension از venv دیگری استفاده می‌کند:

```bash
rm -rf build
idf.py reconfigure
```

`sdkconfig` را برای این مشکل پاک نکنید مگر اینکه عمداً می‌خواهید تنظیمات را reset کنید.

## Diagnostics پرحجم است

برای production خاموش کنید:

```text
# CONFIG_AIRNGIN_DIAGNOSTIC_LOGS is not set
# CONFIG_AIRNGIN_DIAGNOSTIC_LOG_SECRETS is not set
```
