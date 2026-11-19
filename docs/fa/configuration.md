# تنظیمات و Kconfig

[فهرست مستندات](README.md) · [English](../en/configuration.md)


## اصل مهم

برای تنظیمات runtime از `AIRNGIN_CONFIG_DEFAULT()` شروع کنید و فقط فیلدهای لازم را تغییر دهید.

```c
airngin_config_t cfg = AIRNGIN_CONFIG_DEFAULT();
cfg.command_handler = on_command;
cfg.event_handler = on_event;
```

## گزینه‌های مهم SDK

| گزینه | پیش‌فرض | کاربرد | پیشنهاد Production |
|---|---:|---|---|
| `CONFIG_AIRNGIN_PRODUCER` | `VTRA` | کد 4 کاراکتری تولیدکننده | مقدار واقعی محصول |
| `CONFIG_AIRNGIN_SERIAL` | خالی | سریال پیش‌فرض 14 کاراکتری | از فرآیند تولید تنظیم شود |
| `CONFIG_AIRNGIN_PROVISIONING_PASSWORD` | `00000000` | رمز SoftAP | حتماً تغییر دهید |
| `CONFIG_AIRNGIN_USE_AES` | `n` | PLAIN/AES application protocol | بر اساس قرارداد پروژه |
| `CONFIG_AIRNGIN_ENABLE_MANAGED_WIFI` | `y` | کامپایل Managed Wi-Fi | برای external-only می‌تواند `n` باشد |
| `CONFIG_AIRNGIN_EXTERNAL_RECONNECT_DELAY_MS` | `3000` | تأخیر شروع MQTT در External | معمولاً پیش‌فرض |
| `CONFIG_AIRNGIN_TASK_STACK_SIZE` | `16384` | stack owner task | فقط بعد از اندازه‌گیری کم کنید |
| `CONFIG_AIRNGIN_COMMAND_QUEUE_DEPTH` | `8` | صف فرمان RX | بر اساس RAM/بار |
| `CONFIG_AIRNGIN_TX_QUEUE_DEPTH` | `8` | صف Publish/Report | بر اساس RAM/بار |
| `CONFIG_AIRNGIN_ENABLE_CLOUD_DATABASE` | `n` | HTTPS Cloud DB | فقط در صورت نیاز |
| `CONFIG_AIRNGIN_DIAGNOSTIC_LOGS` | `n` | diagnostics | در production معمولاً `n` |
| `CONFIG_AIRNGIN_DIAGNOSTIC_VERBOSE` | `n` | جزئیات بیشتر | development |
| `CONFIG_AIRNGIN_DIAGNOSTIC_LOG_SECRETS` | `n` | چاپ secret | **هرگز production** |
| `CONFIG_AIRNGIN_STACK_DIAGNOSTICS` | `n` | اندازه‌گیری stack | validation |

## Cloud Database

وقتی `CONFIG_AIRNGIN_ENABLE_CLOUD_DATABASE=y` است:

- `CONFIG_AIRNGIN_DATABASE_VALUE_MAX` پیش‌فرض 4096 بایت، **محدودیت SDK** است.
- `CONFIG_AIRNGIN_DATABASE_TIMEOUT_MS` پیش‌فرض 15000ms است.
- `CONFIG_AIRNGIN_DATABASE_TASK_STACK_SIZE` پیش‌فرض 8192 است.
- `CONFIG_AIRNGIN_DATABASE_LOG_REQUEST_PARAMS` credential را plaintext چاپ می‌کند و فقط برای debug اضطراری است.

## Managed Provisioning و HTTP Server

Managed mode نیاز دارد:

```text
CONFIG_HTTPD_MAX_URI_LEN >= 12298
# CONFIG_HTTPD_LOG_PURGE_DATA is not set
```

SDK در صورت کافی نبودن این تنظیمات build را با خطای واضح متوقف می‌کند.

## تنظیمات برنامه تست ریشه

`main/Kconfig.projbuild` گزینه‌های برنامه تست را تعریف می‌کند، نه SDK عمومی:

- `CONFIG_SWITCH_GPIO`
- `CONFIG_PROVISIONING_BUTTON_GPIO`
- `CONFIG_PROVISIONING_BUTTON_HOLD_MS`
- `CONFIG_PROVISIONING_BUTTON_DEBOUNCE_MS`
- `CONFIG_AIRNGIN_SERIAL_TEST_CONSOLE`
- `CONFIG_AIRNGIN_ALLOW_INSECURE_MQTT_TEST`

این گزینه‌ها بخشی از API کتابخانه نیستند.
