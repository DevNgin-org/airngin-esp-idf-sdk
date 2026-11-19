# Diagnostics

[Documentation index](README.md) · [فارسی](../fa/diagnostics.md)


Diagnostics are for development and hardware validation; they do not change protocol semantics.

## Kconfig

```text
CONFIG_AIRNGIN_DIAGNOSTIC_LOGS
CONFIG_AIRNGIN_DIAGNOSTIC_VERBOSE
CONFIG_AIRNGIN_DIAGNOSTIC_LOG_SECRETS
CONFIG_AIRNGIN_STACK_DIAGNOSTICS
```

Normal diagnostics show lifecycle, network, MQTT, provisioning, time, database and RX/TX state without plaintext secrets.

Verbose mode adds topic/payload/queue and heap/stack detail.

`CONFIG_AIRNGIN_DIAGNOSTIC_LOG_SECRETS=y` can print Wi-Fi/MQTT credentials and provisioning data. Never ship a production firmware with it enabled.

## Incoming data visibility

With diagnostics enabled the current implementation can show:

- complete PLAIN MQTT topic/payload
- parsed commands
- AES envelope metadata; decrypted plaintext only with secret diagnostics
- raw + parsed time packets
- raw + parsed Cloud Database HTTPS responses
- SUBACK, PUBACK and disconnect events
- reasons for unknown/invalid incoming data

Buffer logging is explicit-length and chunked, so it does not rely on NUL termination.

Common tags include `AG_LIFE`, `AG_NET`, `AG_WIFI`, `AG_TIME`, `AG_PROV`, `AG_NVS`, `AG_MQTT`, `AG_RX`, `AG_TX`, `AG_CMD`, `AG_DB`, `AG_DIAG`.

Engineering-level examples: [`components/airngin/DIAGNOSTICS.md`](../../components/airngin/DIAGNOSTICS.md).
