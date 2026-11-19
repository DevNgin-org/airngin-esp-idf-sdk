# External Network

[فهرست مستندات](README.md) · [English](../en/external-network.md)


`AIRNGIN_NETWORK_EXTERNAL` برای زمانی است که برنامه شما از قبل شبکه را مدیریت می‌کند؛ مثلاً Wi-Fi سفارشی، Ethernet یا PPP.

## مالکیت منابع

```text
Application
├── Wi-Fi / Ethernet / PPP
├── netif
├── reconnect
└── system time / SNTP
          │
          ▼
AirNgin External
├── MQTT
├── TLS
├── protocol
├── RX/TX queues
└── callbacks
```

در این حالت AirNgin نباید Wi-Fi، default Wi-Fi netif، SNTP، provisioning HTTP server یا NVS profile را لمس کند.

## Credentials

```c
static const airngin_cloud_credentials_t cloud = {
    .project_code = "YOUR_PROJECT_CODE",
    .broker_host  = "mqtt.airngin.com",
    .username     = "YOUR_MQTT_USERNAME",
    .password     = "YOUR_MQTT_PASSWORD",
    .client_id    = "YOUR_CLIENT_ID",
    .encryption_key = NULL, // در PLAIN
};

airngin_config_t cfg = AIRNGIN_CONFIG_DEFAULT();
cfg.network_mode = AIRNGIN_NETWORK_EXTERNAL;
cfg.cloud_credentials = &cloud;
```

رشته‌ها در `airngin_init()` کپی می‌شوند.

## اعلام وضعیت شبکه

وقتی برنامه IP قابل استفاده دارد:

```c
airngin_external_network_set_connected(true);
```

وقتی IP از دست می‌رود:

```c
airngin_external_network_set_connected(false);
```

این تابع non-blocking است و فقط state را به owner task اعلام می‌کند.

## ساعت سیستم

TLS به ساعت معتبر نیاز دارد. در External mode، برنامه میزبان باید ساعت سیستم را با SNTP/RTC یا روش معتبر دیگری تنظیم کند. Time feed خود AirNgin جایگزین bootstrap clock نیست چون برای دریافت آن ابتدا MQTT/TLS باید بالا باشد.

## تعویض credential در runtime

```c
airngin_external_set_cloud_credentials(&new_credentials);
```

SDK credential جدید را کپی می‌کند، session قدیمی را در owner task می‌بندد، topicها را بازسازی و اتصال جدید را شروع می‌کند. credentialها فقط در RAM هستند و در `airngin_deinit()` پاک می‌شوند.

نمونه کامل: [`examples/external_network_consumer`](../../examples/external_network_consumer/).
