# Refactor summary (1.2.1)

- `components/airngin` is the self-contained distributable component; `main` is the GPIO-switch example only (command + event + report demo).
- `components/airngin_native` is a **deprecated** compatibility shim (no command or event handler).
- 1.0.1: lifecycle / ownership / stack / provisioning hardening (retryable stop, owner-task guards, ordered cleanup, UTF-8, counted drops).
- 1.1.0: `airngin_publish/report` (bounded TX queue via the owner task), `airngin_get_status/is_ready`, `airngin_request_provisioning`
  (owner-task state machine, profile preserved, station resumed after timeout), richer events (`airngin_event_data_t`, **breaking** handler signature),
  shared protocol serializer, new Kconfig `CONFIG_AIRNGIN_TX_QUEUE_DEPTH`.
- 1.2.0: **external network mode** (`AIRNGIN_NETWORK_EXTERNAL`): host owns network and time; `airngin_external_network_set_connected()`;
  cloud credentials via config (no NVS); generic `NETWORK_*` events; status `network_connected`/`credentials_available`;
  optional compile-out of managed Wi-Fi (`CONFIG_AIRNGIN_ENABLE_MANAGED_WIFI`); new example `examples/external_network_consumer`.
- 1.2.1: stabilization - external reconnect delay (3 s, separate from managed 60 s), stale-reconnect cancellation, runtime credential replacement
  (`airngin_external_set_cloud_credentials`), rejected-credential recovery without restart, `status.credentials_rejected`.
- Not done by design: external MQTT client/transport, host provisioning adapters, persistent/offline queue, OTA, protocol/topic changes, production-readiness claim.
See `VALIDATION.md`, `MIGRATION.md`, `components/airngin/CHANGELOG.md`.

- 1.2.1 diagnostics addendum: `CONFIG_AIRNGIN_DIAGNOSTIC_LOGS/_VERBOSE/_LOG_SECRETS`, readable state-machine logging across all subsystems, strict secret policy, compile-out when off.
