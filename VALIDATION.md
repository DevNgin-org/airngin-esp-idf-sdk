# Validation report - AirNgin SDK 1.2.1

Two clearly separated parts: **host/build verified** (executed) and **hardware verified** (nothing yet).

## Baseline

Judged against `Archive.zip`. MQTT wire format, topics, TLS and command handling are unchanged. Managed Wi-Fi behaviour - including its 60 s restoration delay - is unchanged
(the transport function it uses, `airngin_transport_wifi_recovered()`, is asserted to still arm exactly 60 s in `test_mqtt_queue`). 1.0.1 / 1.1.0 / 1.2.0 suites were kept; external timing
assertions that encoded the old 60 s behaviour were intentionally migrated to the new policy.

## Host tests (`components/airngin/test/host/run_tests.sh`) - all pass (8 suites + static `nm` check)

| Suite | New in 1.2.1 |
|---|---|
| lifecycle | credential API gating: UNINITIALIZED / STOPPING `INVALID_STATE`, managed `NOT_SUPPORTED`, NULL/invalid `INVALID_ARG` (generation unchanged), INITIALIZED / STARTING (from the `STARTED` callback) / RUNNING accepted; copy + wipe of the old password; generation +1 per success; stale rejection verdict ignored, valid update and READY clear the flag; config API v2 (default delay) and v3 (delay validated, > 60 s rejected) |
| mqtt_queue | managed 60 s restoration timer unchanged; `hold_until` is a plain override |
| external | see below |

External suite (`test_external.c`, real `airngin.c` + dispatcher + external runtime + MQTT transport + clock on fake FreeRTOS/ESP-MQTT/time):

| Area | Result |
|---|---|
| reconnect policy | host "up" -> MQTT starts after 2.8-3.3 s (not 60 s); delay 500 ms and 0 ms configurable; untrusted clock: still no TLS after the delay, starts in the same step the clock becomes trusted (no second delay) |
| broker failure with the network up | `MQTT_DISCONNECTED` only, host flag/edge counter untouched, restart held for the 60 s MQTT back-off (none before 25 s, restart within the next 40 s) |
| stale reconnects | UP, DOWN, UP: the reconnect of the first "up" does not fire; only the latest does; quick down/up drops the session (no stale READY, late SUBACK ignored) |
| rejected credentials | `CREDENTIALS_REJECTED` once, `status.credentials_rejected`, no start across 130 s, no provisioning events |
| recovery | new credentials -> new client with the new password, 3 s delay, `MQTT_READY`, flag cleared, no second `CREDENTIALS_REJECTED` |
| update while READY | status/publish refuse immediately; 8 queued TX discarded and reported (`tx_discarded`=8), none sent; no `NETWORK_*` event; counters kept (`tx_rejected`=1) |
| project / broker / client / user / password change | topics rebuilt (`proj2/ServerToDevice/<serial>` subscribe, `proj2/DeviceToServer` publish), client created with the new host/user/pass/client id, `mt_broker` replaced |
| update while network down / clock untrusted | applied (new client) but no connection attempt for 40 s (network down) / 90 s (clock untrusted); starts with the new credentials when the condition clears |
| rapid updates | A, B, C collapse into one new client with C; invalid replacement leaves C in force; generation advanced by exactly the 3 valid calls |
| stale generation | session of generation C reaching SUBACK after D was installed is never READY (status, publish and transport) |
| lifecycle | credentials survive stop/start, replacement accepted in INITIALIZED, rejected after deinit; deinit wipes |
| managed | credential API returns `ESP_ERR_NOT_SUPPORTED`; managed routing intact |

### Stress: 100 credential rotations while READY (each with 2 queued publishes)

Result: all 100 rotations reached READY with the new client id; after the loop `live clients = 1 (same as before), TX/RX queues = 2 (same), event groups = 1 (same), outstanding TX blocks = 0`;
after stop everything is 0. The diagnostic counter `tx_rejected` survived all rotations. Output: `rotations: 100 done, clients=0 queues=0 event_groups=0 tx_blocks=0` (after the final stop).

### External ownership isolation (re-run)

```text
esp_wifi_init=0 esp_wifi_start=0 esp_wifi_stop=0 esp_wifi_deinit=0 esp_netif_create_default_wifi_sta/ap=0/0 esp_netif_destroy_default_wifi=0
esp_netif_sntp_init=0 esp_netif_sntp_deinit=0 httpd_start=0 httpd_stop=0 nvs_flash_init=0 esp_netif_init=0 esp_event_loop_create_default=0 managed_runtime_calls=0
```
`nm -u` on `airngin_external.o`, `airngin_cloud.o`, `airngin_mqtt.o`, `airngin_protocol.o`: no reference to any of those APIs.

Mutation checks (each makes the suite fail): external uses the 60 s hold; status shows a stale-generation session as ready; publish allowed while a replacement is pending; stale rejection verdict applied;
update does not clear the rejected flag; rejected latch not cleared by new credentials; `hold_until` that never shortens (stale timer survives); client/topics not rebuilt.

## ESP-IDF builds - success, 0 warnings in AirNgin / example code

ESP-IDF v5.5.4, GCC 14.2, ESP32-S3, `set-target`, `fullclean`, `build`: (1) full managed sample, (2) `examples/minimal_consumer`, (3) `examples/external_network_consumer` (with the credential-recovery sketch, managed Wi-Fi compiled out).

## AirNgin-owned memory change (nm / size, `-Og`)

| | 1.2.0 | 1.2.1 |
|---|---|---|
| managed: code+rodata / static bss | 26587 B / 13425 B | 28258 B / 13438 B |
| external (managed compiled out): code+rodata / static bss | 14224 B / 13049 B | 15888 B / 13062 B |

Additional dynamic memory: none persistent. During a replacement about 340 B of owner-task stack (one temporary profile copy, zeroed afterwards) and, for the API call, ~340 B of caller stack.
The old MQTT client is destroyed before the new one is created, so two clients never coexist.

## NOT hardware verified

Real Ethernet/PPP/Wi-Fi hosts and their event timing; real TLS handshakes and broker CONNACK behaviour for rotated credentials and a changed broker host/CA path; heap behaviour across
repeated rotations on a device (the host test counts only AirNgin allocations); the ~100 ms owner-task reaction time; esp-mqtt's handling of a destroy/recreate while TLS is mid-handshake; owner-task stack high-water mark.
Everything from the 1.1.0 / 1.2.0 hardware lists still applies.


---

# Addendum - diagnostic logging (SDK 1.2.1, hardware-debug phase)

See `components/airngin/DIAGNOSTICS.md` for policy, tags and sample logs.

**Verified (build / host):**
- ESP-IDF 5.5.4, ESP32-S3, `fullclean` + `build`, 0 warnings in AirNgin / app code, for: ON (`LOGS=y VERBOSE=y LOG_SECRETS=y`, the hardware-test defaults), OFF (production, options absent), SAFE (`LOGS=y VERBOSE=n LOG_SECRETS=n`).
- Binary size (`gpio_switch.bin`): OFF 975,376 B, SAFE 1,036,624 B (+61,248 B), ON 1,038,640 B (+63,264 B).
- `strings` on the ELFs: OFF contains none of the diagnostic text (no `AG_LIFE/MQTT/PROV/NVS/...` tags, boxes or reason names; the only `AG_RX` string is the intentionally kept queue-overflow warning); SAFE has no `MQTT EFFECTIVE CREDENTIALS`, no secret-logging warning and no plain-text raw payload dump code; ON has all of them.
- Profile / NVS layer rewritten for readability: differential test against the previous implementation - 60,037 parse inputs (targeted + 60,000 fuzzed), 200,000 validation structs and 24 NVS fault-injection sequences (open/commit failure, corrupted readback, rollback) gave identical return codes, parsed structs and stored bytes.
- Host suites: all pass with diagnostics compiled out, plus a new test of the escape/hex helpers (CR/LF, NUL, ESC sequences, UTF-8, backslash, bounded output, chunking).

**Not verified (needs hardware):** the actual serial output on a device, the real disconnect/CONNACK/TLS error values, heap/stack figures, and that the log volume does not disturb real-time behaviour on the console UART. The sample logs in DIAGNOSTICS.md are produced from the code's format strings, not captured from a device.

---

# Addendum - SDK 1.2.2: MQTT start during managed provisioning (field-reported race)

**Root cause (from the source, confirmed against the hardware log):** the managed owner loop snapshots `ip` once per iteration. In the iteration that handles
`airngin_request_provisioning()` the FSM stops MQTT, stops the STA and opens the SoftAP; the same iteration then called `airngin_transport_tick(ip /* stale true */)`.
`!started && ip && trusted && now >= next` held (stopping a session arms no timer), so MQTT started against a Wi-Fi interface that was already gone.

**Fix:** a provisioning gate at the single MQTT start site (`airngin_transport_set_start_gate()`), computed from the FSM state by `airngin_prov_transport_tick()`; no delay.

**Host tests** (`test_prov_gate.c`, real `airngin_mqtt.c` + real FSM, owner-loop order as in `pv_task`): MQTT READY -> request; retry timer due exactly as provisioning starts (also with the request deferred);
clock becoming trusted while the panel is open; network flapping while the panel is open; timeout -> failed/successful STA restore -> `wifi_recovered` -> start only after the 60 s restoration delay;
success -> restart (before and after the panel closes); plus "the gate does not stop a running session or arm a timer". Mutation-proven: disabling the whole gate fails at the exact assertion of the
field race; disabling each gate term individually (panel open, request pending, resume pending, saved/restart) or the transport check fails a specific scenario. A structural check in `run_tests.sh`
fails if `pv_task` calls `airngin_transport_tick()` directly. All other host suites unchanged and passing.

**Builds** (ESP-IDF 5.5.4, ESP32-S3, fullclean + build, 0 warnings in AirNgin/app code): root project with diagnostics ON and OFF, minimal managed consumer, and the external-only component build.
(`examples/external_network_consumer` as currently edited does not build: its `main.c` was replaced by a managed sample that includes `output.h`; unrelated to this change.)

**Not verified:** on hardware. Expect no `BEFORE_CONNECT` between `PROVISIONING_STARTED` and the end of provisioning; after a timeout, MQTT returns ~60 s after the STA regains its IP.


# Addendum - SDK 1.3.0: airngin_cancel_provisioning() + GPIO16 10 s toggle

**Changed:** `airngin_prov_fsm.h` (cancel as a third way to end provisioning; shared closing path with the timeout), `airngin_prov_mqtt_gate.h` (`cancel_pending` joins the gate),
`airngin_provision.c` (`pv_cancel_request`, wiring, Cancelled box), `airngin.c` / `airngin_runtime.c` (API + dispatch), `main/provisioning_button*` (10 s hold, monotonic time).
**Not changed:** MQTT topics/TLS/credential format, the 1.2.2 start gate, external ownership isolation, publish/report/command protocol, provisioning HTTP payload, NVS format, success restart, 120 s timeout.

**Host tests** (`components/airngin/test/host/run_tests.sh`, `main/test/host/test_button_logic.c`): FSM cancel scenarios (stored profile, no profile, pending request, duplicate, cancel+timeout same step,
latched timeout, success wins by provisioned bit / claimed session / restart pending, save in flight deferred then saved/not saved, close failure retried once-only), API gating (uninitialized, not running,
STOPPING, external NOT_SUPPORTED, coalescing), gate scenarios 8-10 (stored-profile restore through GOT_IP + 60 s, no-profile idle without reopen and re-request, cancel racing success), button scenarios (9.9 s then
HIGH, >=10 s one action, 30 s hold one action, release then second hold, 6 s/100 ms HIGH/6 s, boot LOW, glitch, slow sampling, not-RUNNING at 10 s).
Note: removing `cancel_pending` from the gate is not caught by a test because `panel_open` already gates while a failed close is retried; the term is defence in depth.

**Not verified:** on hardware.


# Addendum - SDK 1.4.0: compile-time PLAIN / AES application protocol

**Changed:** new `CONFIG_AIRNGIN_USE_AES` (default n); `airngin_topic.h` (single topic builder), `airngin_crypto.{h,c}` (AES-256-GCM envelope, AES builds only), `airngin_mqtt.c` (key lifetime, open on the owner task, seal at the single publish site),
`airngin_config.c` / `airngin_profile.h` (key parsing, separate NVS entry `aeskey`, legacy 294-byte blob unchanged), `airngin_cloud.c` + `airngin_cloud_credentials_t.encryption_key`, diagnostics tag `AG_AES`.
**Not changed:** TLS/port 8883/MQTT 3.1.1/credentials, PLAIN wire format, lifecycle, queue architecture, ownership isolation, GPIO16 toggle, provisioning FSM/gate/timeout/restart, NVS rollback semantics.

**Contract evidence.** No standalone specification and no server-side crypto source were available. The contract was taken from two independent, existing client implementations that agree on every detail
(`SixGangManual/airngin_connectivity_owned.h` "canonical sections 19-24" and `AirNginEdge/src/adapters/Esp32MbedTlsCrypto.cpp`): AES-256-GCM, 12-byte random nonce, 16-byte tag, no AAD, key = Base64 of 32 bytes (`encryptionKey`),
envelope `{nonce, ciphertext, tag, version:"1.0", timestamp, deviceSerial, more}` (all binary Base64), +-60 s window, nonce replay cache, `/AES` topic suffix. Details where the two differ are listed in the 1.4.0 report (`more`: `""` vs `null`; version `"1.0"` only).

**Known-answer tests** (`test_crypto.c`): (1) NIST/McGrew-Viega GCM test case 15 through `airngin_aes_seal`; (2) a complete envelope produced by Node.js `crypto` (OpenSSL) with a fixed key/nonce/timestamp is reproduced byte for byte by the ESP code and opened by it.
These prove interoperability with an independent AES-GCM implementation and the exact framing; they are NOT a fixture from the AirNgin backend (not available here).

**Host tests**: crypto (KAT, tamper of ciphertext/tag/nonce, wrong key, replay, stale/future timestamp, no clock, wrong version/serial, malformed envelopes, oversize, NUL, replay-cache full/expiry, exact size bounds), topics (both layouts, capacity),
profile/NVS in both builds (payload rules, legacy blob, AES key entry, rollback on commit failure and readback mismatch, stale key removal), transport (real `airngin_mqtt.c` + `airngin_protocol.c` in both builds: topics, command -> handler -> response, report,
no plaintext on the AES topic, rejections never reach the handler, replay, credential replacement, key wipe), symbol isolation (PLAIN objects reference no AES/GCM; AES variants of the external path reference no Wi-Fi/HTTP/NVS/SNTP). 12 mutations of the new code are each killed by an assertion.

**Not verified:** against the real AirNgin server/broker, and on hardware.


# Addendum - SDK 1.5.0: AirNgin time feed + SMS / push notifications

**Added:** `airngin_time_subscribe/unsubscribe/get_latest`, event `AIRNGIN_EVENT_TIME_RECEIVED`; `airngin_send_notification_to_center/_user` (+ sms/push wrappers); topic registry (`airngin_topic.h`), `airngin_time.c`, `airngin_notify.c`; separate Time SUBACK/UNSUBACK tracking and TX kinds in `airngin_mqtt.c`. Fixed `AIRNGIN_VERSION_STRING` (had stayed "1.3.0" in 1.4.0).
**Not changed:** TLS/8883, credentials, DeviceToServer bytes, AES contract, GPIO16, provisioning FSM/gate, lifecycle, ownership, NVS format, command callback semantics.

**Evidence (no backend source was available):** time topics/field names and QoS 0 from AirNginEdge (`<project>/Time`, `<project>/Time/Tehran` are public, never `/AES`); older libraries subscribed an unprefixed `Time/Tehran` that no code consumed.
Notification `type`: older libraries send a string (`"30"`), the newest pool-controller bridge and AirNginEdge send a number (`30`); the SDK sends a number (documented values) with `CONFIG_AIRNGIN_NOTIFICATION_TYPE_AS_STRING` as a one-line fallback. Center payload `{"code":..}` (AirNginEdge/docs; the old libraries also added `"type":"20"`).
`/AES` notification topics appear only in AirNginEdge (a client): unconfirmed, so AES builds return `ESP_ERR_NOT_SUPPORTED` unless `CONFIG_AIRNGIN_NOTIFICATION_AES_CONFIRMED=y`.
dayOfWeek/dayOfYear/weekNumber conventions and the real digit script of the server are not documented in the sources: the parser accepts strings or numbers in ASCII/Persian/Arabic-Indic digits and checks structural ranges only.

**Host tests:** topic registry, parser, real-transport time-feed lifecycle and notification publishing (PLAIN, AES, string-type variants), public API gating (PLAIN / AES / AES-confirmed), structural cost-safety check. Mutation checks: 11 of 14 killed by assertions; the other 3 are equivalent or redundant by construction.
**Not verified:** against the real AirNgin server, and on hardware (first time packet, SMS/push delivery, `type` representation, QoS 1 duplicate behaviour).


# Addendum - SDK 1.6.0: AirNgin Cloud Database

**Premise correction.** The task assumed MQTT topics. The sources say otherwise: `docs/tutorial-database/getting-started.md`, canonical spec section 43 ("Cloud Database ... is NOT an MQTT topic") and the backend (`IOT.App DeviceCloudController`, validators, handlers) define an HTTPS API:
`POST /api/v1.0/DeviceCloud/AddNewData` (form: Username, Password, DeviceSerial, ProjectCode, Key, Value; create or update), `POST .../GetDeviceCloud` and `DELETE .../DeleteData` (query string). Reply envelope `{isSuccess, message, returnType, requestId, data}`, GET value in `data.value`.
Therefore MQTT topics, `/AES` forms, QoS, subscriptions and SUBACK tracking do not apply; they were not invented.

**Verified against the sources:** routes and binding (form for AddNewData, query for GetDeviceCloud / DeleteData), validators (key <= 20 letters/digits, non-empty value, serial exactly 14, project exactly 16), authentication (MQTT user + SHA-256-compared password), billing hooks (write and read services, wallet credit check),
value limit and record limit come from backend configuration (10240 bytes / 10 records there, "5" in the documentation), and the TLS chain of `app.airngin.com` (Let's Encrypt YE2 -> Root YE -> ISRG Root X2) verifies against ESP-IDF's certificate bundle for the host name.
The older Arduino client implements the same calls (GetDeviceCloud with query + empty POST). AirNginEdge sends GetDeviceCloud's credentials in the form body, which the controller's `[FromQuery]` binding would not read; this SDK follows the controller.

**Host tests:** exact requests for the three operations (bytes), percent-encoding, key/value validation, reply fixtures in the server's envelope (including PascalCase tolerance, missing `data.value`, HTTP errors, truncated messages), events (one per request, exactly once, strings valid in callback), busy rule,
submit failure, timeout / transport / oversize / malformed reply (one attempt, never retried), cancel during stop, credentials wiped, gating (state, network, clock, credentials, lengths), AES builds (blocked and explicitly allowed), feature compiled out,
and the real transport (credentials follow the client, owner-tick delivery while MQTT is down, destroy with a request in flight, credential replacement). The structural cost-safety check now also covers `airngin_database_*`.

**Not verified:** against the live server (the SDK never wrote, read or deleted a record of any account), and on hardware. The first real call also confirms the real value limit, the record limit, the reply casing and the message texts.
