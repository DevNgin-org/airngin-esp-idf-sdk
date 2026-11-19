# Configuration and Kconfig

[Documentation index](README.md) · [فارسی](../fa/configuration.md)


## Runtime configuration

Always start with `AIRNGIN_CONFIG_DEFAULT()` and override only what you need.

```c
airngin_config_t cfg = AIRNGIN_CONFIG_DEFAULT();
cfg.command_handler = on_command;
cfg.event_handler = on_event;
```

## Important SDK options

| Option | Default | Purpose | Production guidance |
|---|---:|---|---|
| `CONFIG_AIRNGIN_PRODUCER` | `VTRA` | 4-character producer code | Set for your product |
| `CONFIG_AIRNGIN_SERIAL` | empty | default 14-character serial | provision during manufacturing |
| `CONFIG_AIRNGIN_PROVISIONING_PASSWORD` | `00000000` | SoftAP password | change it |
| `CONFIG_AIRNGIN_USE_AES` | `n` | PLAIN/AES application protocol | per project contract |
| `CONFIG_AIRNGIN_ENABLE_MANAGED_WIFI` | `y` | compile managed runtime | set `n` for external-only apps |
| `CONFIG_AIRNGIN_EXTERNAL_RECONNECT_DELAY_MS` | `3000` | external network-up delay | usually keep default |
| `CONFIG_AIRNGIN_TASK_STACK_SIZE` | `16384` | owner task stack | reduce only after measurement |
| `CONFIG_AIRNGIN_COMMAND_QUEUE_DEPTH` | `8` | inbound queue | tune for RAM/load |
| `CONFIG_AIRNGIN_TX_QUEUE_DEPTH` | `8` | outbound queue | tune for RAM/load |
| `CONFIG_AIRNGIN_ENABLE_CLOUD_DATABASE` | `n` | HTTPS Cloud Database | enable only when needed |
| `CONFIG_AIRNGIN_DIAGNOSTIC_LOGS` | `n` | diagnostics | normally off in production |
| `CONFIG_AIRNGIN_DIAGNOSTIC_VERBOSE` | `n` | verbose diagnostics | development |
| `CONFIG_AIRNGIN_DIAGNOSTIC_LOG_SECRETS` | `n` | plaintext secrets | **never production** |

With Cloud Database enabled, `CONFIG_AIRNGIN_DATABASE_VALUE_MAX` defaults to 4096 bytes (an SDK memory bound), timeout to 15 seconds, and worker stack to 8192 bytes.

## Managed provisioning HTTP settings

Managed mode requires:

```text
CONFIG_HTTPD_MAX_URI_LEN >= 12298
# CONFIG_HTTPD_LOG_PURGE_DATA is not set
```

## Root test-app options

`main/Kconfig.projbuild` defines application-only options such as GPIO output, the GPIO16 long-press provisioning button, `CONFIG_AIRNGIN_SERIAL_TEST_CONSOLE`, and the insecure-MQTT test compile switch. These are not part of the reusable library API.
