# External network mode

[Documentation index](README.md) · [فارسی](../fa/external-network.md)


Use `AIRNGIN_NETWORK_EXTERNAL` when your application already owns connectivity: custom Wi-Fi, Ethernet, PPP, etc.

```text
Application: network + netifs + reconnect + system time
                         │
                         ▼
AirNgin: MQTT + TLS + protocol + queues + callbacks
```

AirNgin external mode does not own Wi-Fi, provisioning, NVS profile or SNTP.

## Credentials

```c
static const airngin_cloud_credentials_t cloud = {
    .project_code = "YOUR_PROJECT_CODE",
    .broker_host = "mqtt.airngin.com",
    .username = "YOUR_MQTT_USERNAME",
    .password = "YOUR_MQTT_PASSWORD",
    .client_id = "YOUR_CLIENT_ID",
    .encryption_key = NULL, // PLAIN build
};

airngin_config_t cfg = AIRNGIN_CONFIG_DEFAULT();
cfg.network_mode = AIRNGIN_NETWORK_EXTERNAL;
cfg.cloud_credentials = &cloud;
```

`airngin_init()` copies all credential strings.

## Report host connectivity

```c
airngin_external_network_set_connected(true);  // usable IP
airngin_external_network_set_connected(false); // IP lost
```

The call is non-blocking; the owner task performs MQTT transitions.

## System clock

The host must keep the system clock trustworthy before TLS can connect. AirNgin's MQTT time feed cannot bootstrap TLS because the feed itself requires MQTT.

## Runtime credential rotation

```c
airngin_external_set_cloud_credentials(&new_credentials);
```

The SDK copies the new identity, tears down/rebuilds MQTT on the owner task and reconnects without a full SDK restart. Credentials are RAM-only and are wiped on `airngin_deinit()`.

See the complete [`examples/external_network_consumer`](../../examples/external_network_consumer/).
