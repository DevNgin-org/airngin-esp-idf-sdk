# Managed Wi-Fi

[Documentation index](README.md) · [فارسی](../fa/managed-wifi.md)


`AIRNGIN_NETWORK_MANAGED_WIFI` is the default mode. AirNgin owns the Wi-Fi resources used by the SDK.

## AirNgin owns

- Wi-Fi driver
- default STA and AP netifs
- reconnects
- SNTP for TLS clock trust
- provisioning SoftAP + HTTP server
- AirNgin NVS profile
- MQTT/TLS/protocol

The host must not create the Wi-Fi driver or default Wi-Fi netifs before `airngin_start()`. If those resources already exist, start returns `ESP_ERR_INVALID_STATE`; the SDK does not abort or silently take them over.

NVS core, esp-netif core and the default event loop are shared services: AirNgin may initialize them but never erases/deletes/deinitializes them.

## Credentials

In managed mode `config.cloud_credentials` must be `NULL`. Project, broker, username, password and ClientId come from the provisioned NVS profile.

```c
airngin_config_t cfg = AIRNGIN_CONFIG_DEFAULT();
cfg.network_mode = AIRNGIN_NETWORK_MANAGED_WIFI;
ESP_ERROR_CHECK(airngin_init(&cfg));
ESP_ERROR_CHECK(airngin_start());
```

If no usable profile exists, the provisioning panel opens.

`ready=true` requires RUNNING, an IP address, trusted clock, MQTT connection and the personal command-topic SUBACK.
