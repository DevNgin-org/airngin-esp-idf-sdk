# Managed Wi-Fi

[فهرست مستندات](README.md) · [English](../en/managed-wifi.md)


در `AIRNGIN_NETWORK_MANAGED_WIFI` خود SDK مالک شبکه Wi-Fi مربوط به AirNgin است.

## AirNgin چه چیزهایی را مدیریت می‌کند؟

- Wi-Fi driver
- default STA netif و AP netif
- اتصال و reconnect Wi-Fi
- SNTP برای clock موردنیاز TLS
- SoftAP + HTTP Provisioning
- پروفایل NVS AirNgin
- MQTT/TLS و پروتکل AirNgin

## برنامه میزبان چه کاری نباید انجام دهد؟

قبل از `airngin_start()` نباید Wi-Fi driver یا default Wi-Fi netif را خودش ساخته باشد. اگر این منابع از قبل وجود داشته باشند، start با `ESP_ERR_INVALID_STATE` رد می‌شود؛ SDK برای تصاحب منابع برنامه abort نمی‌کند.

NVS core، esp-netif core و default event loop منابع shared هستند: SDK در صورت نیاز آن‌ها را initialize می‌کند ولی آن‌ها را erase/delete/deinit نمی‌کند.

## Credentials از کجا می‌آیند؟

در Managed mode، `config.cloud_credentials` باید `NULL` باشد. Username/Password/Project/ClientId از پروفایل ذخیره‌شده توسط Provisioning می‌آیند.

## نمونه

```c
airngin_config_t cfg = AIRNGIN_CONFIG_DEFAULT();
cfg.network_mode = AIRNGIN_NETWORK_MANAGED_WIFI;
cfg.command_handler = on_command;
cfg.event_handler = on_event;

ESP_ERROR_CHECK(airngin_init(&cfg));
ESP_ERROR_CHECK(airngin_start());
```

اگر پروفایل معتبر وجود نداشته باشد یا SDK وارد credential-recovery شده باشد، provisioning panel باز می‌شود.

## Ready

Managed mode زمانی `ready=true` می‌شود که:

```text
RUNNING
+ STA has IP
+ trusted clock
+ MQTT CONNACK
+ personal ServerToDevice SUBACK
```

## انتخاب این حالت

Managed mode مناسب محصولی است که می‌خواهید AirNgin تمام lifecycle اتصال Wi-Fi و provisioning را یکپارچه مدیریت کند.
