# Changelog

## 1.6.0

AirNgin Cloud Database (optional, off by default). Additive: with `CONFIG_AIRNGIN_ENABLE_CLOUD_DATABASE=n` (default) behavior is exactly 1.5.0 and the three functions return `ESP_ERR_NOT_SUPPORTED`.

- **It is an HTTPS API, not an MQTT feature** (docs `tutorial-database`, canonical spec section 43 "NOT an MQTT topic", and the backend `DeviceCloudController`): so there are no database MQTT topics, no `/AES` forms, no MQTT QoS and no database subscription.
  `airngin_database_set()` (AddNewData: create **or update**), `airngin_database_get()` (GetDeviceCloud), `airngin_database_delete()` (DeleteData). No list/query operation exists, so none is offered.
- Requests go to `https://app.airngin.com/api/v1.0/DeviceCloud/...` with the device's own MQTT user name / password, serial and project code. TLS is verified with ESP-IDF's certificate bundle (selected by the option) and the standard host-name check;
  redirects are not followed. The request runs on a short-lived worker task, so neither the caller nor the MQTT owner task waits. The result arrives as `AIRNGIN_EVENT_DATABASE_RESULT` (`data.database`) on the owner task.
- One request at a time (the HTTP exchange is its own correlation; the `request_id` is local). Writes are never retried: a timeout or transport error leaves the outcome of a SET/DELETE unknown (read the key to check). Total time per request: `CONFIG_AIRNGIN_DATABASE_TIMEOUT_MS` (15 s).
- Limits: key 1..20 letters/digits and a non-empty value are the server's rules; project code 16 and serial 14 characters are required by the server. The SDK value limit (`CONFIG_AIRNGIN_DATABASE_VALUE_MAX`, default 4096 bytes) is an SDK memory bound, not an official limit (the backend source configures 10240 bytes and 10 records; the documentation says 5 records).
- Works in MANAGED_WIFI and EXTERNAL mode, needs network + trusted clock + credentials but not MQTT readiness, and never changes `ready`/`MQTT_READY`.
- AES builds: the Cloud Database has no application-layer AES form, so the functions return `ESP_ERR_NOT_SUPPORTED` unless `CONFIG_AIRNGIN_DATABASE_ALLOW_IN_AES_BUILD=y` (explicit acceptance that values and credentials then travel over TLS only).
- **Cost**: the backend charges database use to the project owner's wallet (write and read services) and refuses requests without credit. The SDK never sends anything by itself and no example calls these functions.
- Tests: exact request bytes for the three operations, encoding, reply fixtures in the server's envelope, validation, gating, busy, failures without retry, cancel during stop, AES variants, feature-off variant, transport integration, structural cost-safety check.

## 1.5.0

Two official AirNgin services: the server time feed and SMS / push notifications. Additive; PLAIN and AES wire formats of existing messages are unchanged.
(Also fixes `AIRNGIN_VERSION_STRING`, which had stayed `"1.3.0"` in the 1.4.0 release.)

- **Time feed** (subscription, not a request): `airngin_time_subscribe(AIRNGIN_TIME_SOURCE_UTC | _TEHRAN)`, `airngin_time_unsubscribe()`, `airngin_time_get_latest()`, event `AIRNGIN_EVENT_TIME_RECEIVED` with `data.time` (`airngin_time_info_t`).
  Topics `<project>/Time` and `<project>/Time/Tehran` (public: never `/AES`, also in AES builds), QoS 0. The server publishes about every 5 minutes. Payload `{"time","date","dayOfWeek","dayOfYear","weekNumber"}`; numeric fields may be strings or numbers
  and may use ASCII, Persian (U+06F0-06F9) or Arabic-Indic (U+0660-0669) digits (normalized only for parsing). The wish is allowed in INITIALIZED/STARTING/RUNNING, survives reconnects (re-applied by the owner task) and stop/start, and is forgotten by deinit.
  Switching UTC <-> Tehran is sequential (unsubscribe, wait for UNSUBACK, subscribe). It is NOT the TLS bootstrap clock.
- **Separate subscription tracking**: the Time SUBACK/UNSUBACK is matched by its own message id and state; it never changes `ready`/`MQTT_READY`, and a refused or lost Time subscription (retry after 60 s) never affects the core session.
- **Notifications**: `airngin_send_notification_to_center(code)` -> `<project>/SendNotificationToCenter` `{"code":"..."}`; `airngin_send_notification_to_user(code, AIRNGIN_NOTIFICATION_SMS|PUSH)` -> `<project>/SendNotificationToUser`
  `{"code":"...","type":20|30}` (numeric; `CONFIG_AIRNGIN_NOTIFICATION_TYPE_AS_STRING` switches to `"20"`/`"30"`); wrappers `airngin_send_sms_to_center/_user`, `airngin_send_push_to_user`.
  Asynchronous through the existing bounded TX queue, QoS 1, requires MQTT ready (no offline storage). `ESP_OK` means "accepted for transmission", not delivered. Code limit 64 bytes is an SDK limit.
  **Cost**: these services can be charged to the AirNgin wallet; the SDK never sends by itself and no example does.
- **AES builds**: notification topics with `/AES` are not confirmed by the backend, so the notification APIs return `ESP_ERR_NOT_SUPPORTED` unless `CONFIG_AIRNGIN_NOTIFICATION_AES_CONFIRMED=y` (then the same JSON is sealed with the 1.4.0 envelope on `.../SendNotificationTo...` + `/AES`). No plaintext downgrade ever.
- Internals: topic registry in `airngin_topic.h` (DeviceToServer, ServerToDevice, Time, Time/Tehran, SendNotificationToCenter/User), `airngin_time.c` (pure parser), `airngin_notify.c` (payload builder), TX kinds in the owner task, `AG_TIME_MQTT` / `AG_NOTIFY` diagnostics.
- Tests: topics, parser (digit scripts, malformed, ranges), time-feed lifecycle on the real transport (before start, offline, READY, reconnect, switch, unsubscribe, refusal, separate SUBACK), notification payload bytes / queue full / publish failure / escaping / AES sealing,
  public API gating in PLAIN, AES and AES-confirmed builds, structural cost-safety check, mutation checks.

## 1.4.0

Compile-time application protocol: PLAIN (unchanged default) or AES. Additive; with `CONFIG_AIRNGIN_USE_AES=n` the SDK behaves exactly like 1.3.0.

- New Kconfig `CONFIG_AIRNGIN_USE_AES` (bool, default **n**), independent of every `AIRNGIN_DIAGNOSTIC_*` option and of the network mode (managed and external). A firmware build is PLAIN or AES for its whole life; there is no runtime toggle.
  MQTT is TLS (port 8883) in BOTH modes: PLAIN means "no application-layer AES", not "no transport encryption".
- AES mode uses the AirNgin AES-256-GCM envelope (12-byte random nonce, 16-byte tag, no AAD, Base64 JSON `{nonce, ciphertext, tag, version:"1.0", timestamp, deviceSerial, more}`, +-60 s timestamp window, nonce replay cache) on
  `<project>/DeviceToServer/AES` and `<project>/ServerToDevice/<serial>/AES`. The sealed payload is the very message PLAIN mode would have sent; the existing parser, command handler, `airngin_publish()` and `airngin_report()` are unchanged.
- Key: provisioning field `encryptionKey` (Base64 of exactly 32 bytes) in MANAGED_WIFI; new `airngin_cloud_credentials_t.encryption_key` in EXTERNAL mode (ignored in PLAIN builds). The compile-time flag is authoritative: an AES build refuses a payload without a valid key or with `isUseEncrypted:false`
  and never falls back to plaintext; a PLAIN build still rejects `isUseEncrypted:true` and ignores `encryptionKey`/`encryptionKeyProject`.
- Storage: the legacy 294-byte NVS `profile` blob is unchanged (existing PLAIN profiles stay valid). AES builds keep the key in a separate NVS entry `aeskey`, written in the same commit with the same readback/rollback; a PLAIN profile has no key and is therefore ignored by an AES build (provisioning opens). A PLAIN save removes a stale `aeskey`.
- Topics are built in one place (`airngin_topic.h`). Crypto is in `airngin_crypto.c` (mbedTLS GCM, `esp_fill_random`), compiled only in AES builds. Inbound AES is opened on the owner task (never in the MQTT callback); outbound is sealed at the single publish site.
- Memory (AES only, static): 3,073 B decrypted-message buffer + 5,638 B envelope buffer + 2,048 B replay cache (10,759 B static in total); no extra stack. Inbound limit is unchanged: 4096 bytes is the complete MQTT payload (= the envelope), which carries at most 2,952 plaintext bytes; outbound plaintext is limited to 4096 bytes (envelope <= 5,631 B).
- Diagnostics: tag `AG_AES` (lengths, timestamp, PASS/FAIL, never keys, plaintext only with `_LOG_SECRETS`); boot summary shows protocol mode and topics; key is shown only as length + fingerprint.
- `airngin_cloud_credentials_t` gained a trailing member: designated initializers are unaffected, positional initializers must append `NULL` (see MIGRATION.md).
- Tests: crypto known-answer tests (NIST GCM test case 15 and a Node.js/OpenSSL-produced envelope compared byte for byte), tamper/wrong-key/replay/timestamp/format rejections, transport tests of the real `airngin_mqtt.c` in both modes, profile/NVS tests in both modes, topic tests, symbol-isolation checks.

## 1.3.0

Manual cancel of provisioning + GPIO16 long-press toggle in the hardware-test app. Additive; nothing on the wire, in NVS or in the provisioning HTTP payload changed.

- New `esp_err_t airngin_cancel_provisioning(void)` (MANAGED_WIFI only): non-blocking; only signals the owner task (same architecture as `airngin_request_provisioning()`).
  `ESP_OK` = a panel is open/opening and the cancel was recorded (coalesced); `ESP_ERR_INVALID_STATE` = nothing active to cancel (or lifecycle not RUNNING);
  `ESP_ERR_NOT_SUPPORTED` = external mode.
- New event `AIRNGIN_EVENT_PROVISIONING_CANCELLED`: `STARTED ... CANCELLED, STOPPED`. Timeout stays `TIMEOUT, STOPPED`; success stays `SUCCESS` then restart.
- Provisioning ends in exactly one of three ways: SUCCESS, 120 s TIMEOUT, MANUAL CANCEL. Priority SUCCESS > cancel/timeout: once a profile is committed and verified
  (or the restart is pending) a cancel is ignored and nothing is rolled back. A cancel that arrives while a save is in flight is deferred until the save resolves.
  Timeout and cancel share one closing path: the panel (HTTP + SoftAP) is closed, the STA is restored and the events are emitted exactly once.
- Stored profile: cancel -> panel closed -> STA restored with the stored profile -> normal managed recovery (MQTT only ~60 s after the restored IP; the 1.2.2 start gate stays closed until then).
- No stored profile: cancel -> panel closed, the SDK stays RUNNING and idle (`network_connected=false`, `mqtt_ready=false`, `provisioning_active=false`); it does NOT reopen by itself and does not reboot.
  Another `airngin_request_provisioning()` (or a restart) opens it again.
- Hardware-test app (`main/`): GPIO16 is a 10 s long-press toggle (monotonic `esp_timer_get_time()`, 50 ms debounce): normal operation -> `airngin_request_provisioning()`,
  provisioning active -> `airngin_cancel_provisioning()`. Short presses do nothing; one action per hold; the pin must return to stable HIGH before it re-arms; releasing after entering does
  not close provisioning; a pin already LOW at boot still needs the full 10 s. Kconfig: `PROVISIONING_BUTTON_GPIO` (16; -1 disables), `PROVISIONING_BUTTON_HOLD_MS` (10000), `PROVISIONING_BUTTON_DEBOUNCE_MS` (50).
  The button logic lives in `main/`, not in the reusable SDK.
- Tests: FSM cancel scenarios, lifecycle/API gating, MQTT-gate restore scenarios (stored profile / no profile / cancel racing success), fake-time button tests.

## 1.2.2

Fix (managed mode): MQTT could start while the provisioning panel was opening.

- Root cause: `pv_task` snapshots `ip` once per iteration. In the iteration that handled `airngin_request_provisioning()` the FSM stopped MQTT
  and the STA and opened the SoftAP, and then `airngin_transport_tick(ip /* stale true */, now)` ran in the same iteration: `!started && ip && trusted &&
  now >= next` held (stopping a session arms no timer), so MQTT started against a Wi-Fi interface that was already gone (DNS failure).
- Fix: an explicit provisioning gate at the single MQTT start site. `airngin_transport_set_start_gate()`; the owner sets it from the provisioning FSM state
  (`panel open | request recorded | credential-recovery marking | saved/restart | panel closing | station restore pending`) through the shared helper
  `airngin_prov_transport_tick()`. No delay is involved. A running session is not touched and no timer is changed: when the gate opens the normal
  rules apply (trusted clock, IP, back-off, the 60 s managed restoration delay). External mode never sets the gate.
- Tests: `test_prov_gate.c` (six scenarios from the field log + mutation-proven gate components) and a structural check that `pv_task` only uses the gated helper.


## 1.2.1 (diagnostics addendum)

- New development-only diagnostics: `CONFIG_AIRNGIN_DIAGNOSTIC_LOGS`, `_VERBOSE`, `_LOG_SECRETS` (all default n; fully compiled out when off). Tags AG_LIFE/AG_NET/AG_WIFI/AG_TIME/AG_PROV/AG_NVS/AG_MQTT/AG_PROTO/AG_RX/AG_TX/AG_CMD/AG_EXT/AG_DIAG.
  Wi-Fi disconnect and MQTT CONNACK/error details, provisioning RAW/PARSED/FINAL/NVS-readback/MQTT-effective credential stages (secrets only with `_LOG_SECRETS`), password/username fingerprints.
  `airngin_config.c` was rewritten step by step with identical behaviour (differentially tested). `main.c` of the sample prints status boxes.

## 1.2.1

Stabilization before hardware validation. Managed Wi-Fi behaviour (including its 60 s restoration delay) is unchanged.

- EXTERNAL mode no longer inherits the 60 s Wi-Fi restoration delay: MQTT starts `external_reconnect_delay_ms` after the latest host "up"
  (`CONFIG_AIRNGIN_EXTERNAL_RECONNECT_DELAY_MS`, default 3000; `airngin_config_t.external_reconnect_delay_ms`, `AIRNGIN_API_VERSION` 3, older config sizes still accepted).
  A newer "up" replaces any pending hold, so stale reconnects cannot start. A broker failure with the network up keeps the 60 s MQTT back-off.
- New `airngin_external_set_cloud_credentials()`: non-blocking runtime credential replacement (copy, wipe old, generation counter); owner task rotates the MQTT session,
  discards queued TX, rebuilds topics/client; recovers from `CREDENTIALS_REJECTED` without a restart (still no retry storm for an unchanged generation).
- New `airngin_status_t.credentials_rejected`.
- Internals: `airngin_transport_hold_until/drop_session/replace_credentials`; shared `mt_open_client()`; an undelivered `MQTT_READY` of a dropped external session is discarded.

## 1.2.0

External network mode. Default behaviour (`AIRNGIN_NETWORK_MANAGED_WIFI`) is unchanged from 1.1.0.

- `airngin_network_mode_t`: `AIRNGIN_NETWORK_MANAGED_WIFI` (default; `AIRNGIN_NETWORK_MANAGED` kept as alias) and `AIRNGIN_NETWORK_EXTERNAL`.
- `airngin_external_network_set_connected()`; generic `NETWORK_CONNECTED/DISCONNECTED` events (`WIFI_*` kept as deprecated aliases),
  `airngin_event_data_t.data.network` (`source`, `reason`) replaces `data.wifi`.
- `airngin_cloud_credentials_t` + `airngin_config_t.cloud_credentials` (`AIRNGIN_API_VERSION` 2; older, smaller configs still accepted). External mode needs no NVS, Wi-Fi, SNTP or HTTP server.
- **Breaking (status):** `wifi_connected` -> `network_connected`, `provisioned` -> `credentials_available`; new `network_mode`.
- Clock split into trust detection (external) and acquisition (managed).
- New Kconfig `CONFIG_AIRNGIN_ENABLE_MANAGED_WIFI` (default y): `n` compiles out the Wi-Fi/provisioning/NVS-profile/SNTP code.
- Internals: runtime dispatcher (`airngin_runtime.c`), `airngin_external.c`, `airngin_cloud.c`; `airngin_mqtt.c` now includes `<stdlib.h>`.
- `airngin_request_provisioning()` returns `ESP_ERR_NOT_SUPPORTED` in external mode.

## 1.1.0

First runtime APIs. No MQTT wire-format, topic, TLS or command-handling change.

- `airngin_publish()` / `airngin_report()`: validated, copied, bounded TX queue drained by the owner task.
  New `CONFIG_AIRNGIN_TX_QUEUE_DEPTH` (8).
- `airngin_get_status()` / `airngin_is_ready()`: non-blocking snapshot (`airngin_status_t`), precise "ready" definition, counters
  `rx_dropped`, `tx_rejected`, `tx_failed`.
- `airngin_request_provisioning()`: asynchronous manual re-provisioning; stored profile preserved; station mode resumed after a timeout.
- **Breaking:** `airngin_event_handler_t` is now `void (*)(const airngin_event_data_t *, void *)`. Events renamed/added:
  `PROVISIONING_SAVED` -> `PROVISIONING_SUCCESS`; new `PROVISIONING_STOPPED/TIMEOUT/FAILED`; `AIRNGIN_EVENT_MQTT_CONNECTED` alias of `MQTT_READY`.
- Command responses and public publishes share one serializer (`airngin_protocol_build_report`).
- Fix: `MQTT_DISCONNECTED` now reports the discarded TX count after draining.

## 1.0.1

Lifecycle / ownership / transport hardening. No wire-protocol, topic, TLS or
provisioning-protocol change.

- Owner task stack is now `CONFIG_AIRNGIN_TASK_STACK_SIZE` (default 16384, was 8192). The ~8 KB
  receive/response work buffers moved off the stack (static, owner-task-only).
- `airngin_stop()` is retryable: a timeout or cleanup error leaves the state `STOPPING`
  (no `STOPPED` event) and a later call finishes the shutdown. Owner termination now uses a
  park-then-delete join, so synchronization objects are deleted only after the owner stopped using them.
- `airngin_stop()` / `airngin_deinit()` return `ESP_ERR_INVALID_STATE` when called from the owner task.
- Cleanup is failure-aware and ordered (HTTP, MQTT, SNTP, handlers, Wi-Fi stop, Wi-Fi deinit,
  netifs, event group); netifs are never destroyed while the Wi-Fi driver is live.
- The default event loop is no longer deleted by AirNgin (process-lifetime shared service).
- `airngin_start()` refuses (`ESP_ERR_INVALID_STATE`) if the Wi-Fi driver or a default Wi-Fi netif
  already exists, instead of aborting.
- `STARTED` is delivered before the owner task is released.
- `airngin_config_t` gained `struct_size` / `api_version` (**source-incompatible with 1.0.0 only for
  code that builds the struct without `AIRNGIN_CONFIG_DEFAULT()`**).
- Optional response key: `airngin_command_result_set_key()`; default wire output unchanged.
- Provisioning: claim held only around the save, deadline enforced at admission, HTTP server
  `lru_purge_enable` and `max_open_sockets = 4`, build error if `CONFIG_HTTPD_LOG_PURGE_DATA` is on.
- MQTT: inbound payload UTF-8 validation; command queue depth configurable (`CONFIG_AIRNGIN_COMMAND_QUEUE_DEPTH`,
  default 8) with counted, logged drops; publish result checked; honest stop/destroy.
- `airngin_native_start()` marked deprecated.

## 1.0.0

- Introduced the reusable component and public API.
- Added explicit init/start/stop/deinit lifecycle.
