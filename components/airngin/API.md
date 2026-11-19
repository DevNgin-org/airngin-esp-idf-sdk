# AirNgin public API notes (SDK 1.6.0)

Single process-wide instance. See `include/airngin.h` for the authoritative contract.

> Human-friendly guides: [Persian](../../docs/fa/README.md) · [English](../../docs/en/README.md).
> `include/airngin.h` remains the authoritative public contract.

## Lifecycle state machine

| From | Call | Result | To |
|---|---|---|---|
| UNINITIALIZED | `airngin_init()` ok | `ESP_OK` | INITIALIZED |
| INITIALIZED | `airngin_start()` ok | `ESP_OK` (STARTED delivered, owner released) | STARTING → RUNNING |
| INITIALIZED | `airngin_start()` fails | error | INITIALIZED (retry allowed) |
| RUNNING | `airngin_stop()` ok | `ESP_OK`, STOPPED delivered | STOPPING → INITIALIZED |
| RUNNING / STOPPING | `airngin_stop()` times out or cleanup fails | `ESP_ERR_TIMEOUT` / error, **no** STOPPED | STOPPING (call stop again) |
| INITIALIZED | `airngin_deinit()` | `ESP_OK` | UNINITIALIZED |
| any other combination | any lifecycle call | `ESP_ERR_INVALID_STATE` | unchanged |
| any state, **owner task** | `airngin_stop()` / `airngin_deinit()` | `ESP_ERR_INVALID_STATE` | unchanged |

`airngin_get_state()` is safe from every context.

## `airngin_config_t`

Always start from `AIRNGIN_CONFIG_DEFAULT()`. `struct_size`/`api_version` let fields be appended later.
`airngin_init()` returns `ESP_ERR_INVALID_SIZE` (struct too small), `ESP_ERR_NOT_SUPPORTED` (unknown
`api_version`/`network_mode`) or `ESP_ERR_INVALID_ARG` (identity, label, password). Strings are copied;
`user_ctx` and the callbacks must stay valid until `airngin_stop()` has returned `ESP_OK` (including after a
failed/timed-out stop while the state is still STOPPING).

## Callback contexts

| Callback / event | Task | Notes |
|---|---|---|
| command handler | owner task | one command at a time; must not call `airngin_stop()`/`airngin_deinit()` |
| `STARTED` | task that called `airngin_start()` | always before any runtime event; state reads STARTING |
| `STOPPED` | task that called `airngin_stop()` | only after a complete shutdown |
| all other events | owner task | |

`airngin_event_handler_t` is `void (*)(const airngin_event_data_t *event, void *user_ctx)`; the event is valid only during the call.
No callback is invoked while an AirNgin spinlock is held. Event handlers may run on two tasks (lifecycle caller vs owner).

### What may be called from callbacks

| API | command callback | event callback (owner) | `STARTED` | `STOPPED` |
|---|---|---|---|---|
| `airngin_get_state/get_status/is_ready` | yes | yes | yes | yes |
| `airngin_publish/report` | yes (enqueue only) | yes | refused (not ready yet) | refused |
| `airngin_request_provisioning` | yes | yes | refused (state STARTING) | refused |
| `airngin_cancel_provisioning` | yes | yes | refused (state STARTING) | refused |
| `airngin_stop/deinit` | **no** (`INVALID_STATE`) | **no** | no | `deinit` yes |
| `airngin_start` | no | no | no | yes |

Never call anything from the ESP-MQTT event callback (AirNgin has no such user code) or from an ISR.

## Events

| Event | Meaning | `data` |
|---|---|---|
| `STARTED` / `STOPPED` | lifecycle (see contexts) | – |
| `PROVISIONING_STARTED` | panel opened (boot, credential recovery or manual request) | – |
| `PROVISIONING_SUCCESS` | new profile saved + read back; restart follows after 3 s | – |
| `PROVISIONING_TIMEOUT` | 120 s session expired | – |
| `PROVISIONING_CANCELLED` | panel closed by `airngin_cancel_provisioning()`; always right before `STOPPED` | – |
| `PROVISIONING_STOPPED` | panel closed without a new profile; always right after `TIMEOUT` or `CANCELLED` | – |
| `PROVISIONING_FAILED` | panel could not be opened | `error` |
| `NETWORK_CONNECTED` / `NETWORK_DISCONNECTED` | usable IP connectivity appeared / was lost (managed: STA IP; external: host report). Deprecated aliases: `WIFI_CONNECTED/DISCONNECTED` | `network.source`, `network.reason` (managed disconnect reason; 0 external) |
| `MQTT_READY` (= `MQTT_CONNECTED`) | connected **and** subscription acknowledged | – |
| `MQTT_DISCONNECTED` | session ended | `mqtt.reason`, `mqtt.tx_discarded` |
| `CREDENTIALS_REJECTED` | CONNACK 4/5; device enters credential recovery | `mqtt.reason` (return code) |

Ordering: `STARTED` first; `PROVISIONING_STARTED` precedes the `SUCCESS`/`TIMEOUT` of the same panel; `TIMEOUT` and `CANCELLED` are
each immediately followed by `STOPPED`(provisioning) and never both for one panel; `SUCCESS` is never followed by provisioning `STOPPED` (the device restarts);
`MQTT_DISCONNECTED` precedes `CREDENTIALS_REJECTED`; lifecycle `STOPPED` last.

## Status and "ready"

`airngin_get_status()` fills `airngin_status_t` (set `struct_size`, or use `AIRNGIN_STATUS_INIT`). Non-blocking, no network calls.

| Field | Meaning |
|---|---|
| `lifecycle` | same as `airngin_get_state()` |
| `network_mode` | `AIRNGIN_NETWORK_MANAGED_WIFI` or `AIRNGIN_NETWORK_EXTERNAL` |
| `network_connected` | managed: STA holds an IP (false in provisioning-AP mode); external: what the host last reported |
| `mqtt_connected` | CONNACK received |
| `mqtt_ready` | connected **and** SUBACK for the AirNgin command topic received |
| `credentials_available` | managed: a valid profile is stored; external: always true after init (validated) |
| `provisioning_active` | the provisioning panel is open (always false in external mode) |
| `clock_trusted` | SNTP-verified clock (required before TLS) |
| `ready` | `lifecycle==RUNNING && network_connected && clock_trusted && mqtt_ready` (identical in both modes) |
| `rx_dropped` / `tx_rejected` / `tx_failed` | saturating counters: inbound commands dropped (queue full); publishes refused (queue full / no memory); queued publishes that failed to send |

Each field is read atomically on its own; `ready` is derived from the other fields of the same snapshot. Counters reset when
the transport is created (each start with a stored profile) and stay readable after stop.

## Publish / report

`airngin_publish(key, value)` and `airngin_report(key, value)` (identical wire behaviour today; the name reserves a
future protocol distinction). Both emit `[{"key":..,"value":..}]` on `<projectCode>/DeviceToServer`, QoS 1 - exactly like command
responses (the AirNgin protocol has one device->server topic, so responses and unsolicited reports share it). The same
serializer (`airngin_protocol_build_report`) is used for both.

Flow: `application -> airngin_publish() [validate, copy] -> bounded TX queue -> owner task -> esp_mqtt_client_publish()`.

- key 1..64 bytes, value 0..512 bytes, valid UTF-8. Copied before return; caller may free/modify immediately.
- Never blocks; success means *accepted for transmission*. Only while `ready`; otherwise `ESP_ERR_INVALID_STATE` (no offline buffering).
- `ESP_ERR_NO_MEM`: queue full (`CONFIG_AIRNGIN_TX_QUEUE_DEPTH`) or allocation failed; counted in `tx_rejected`; never silently dropped.
- Queued but unsent messages are **discarded** when the MQTT session ends (reported in `MQTT_DISCONNECTED.mqtt.tx_discarded`); they are never sent after a reconnect.
- A publish error while sending is logged and counted in `tx_failed` (no retry queue).

## Network modes

| | `AIRNGIN_NETWORK_MANAGED_WIFI` (default, = 1.1.0 behaviour) | `AIRNGIN_NETWORK_EXTERNAL` |
|---|---|---|
| Wi-Fi driver, default STA/AP netifs | AirNgin | **host** (none required; Ethernet/PPP fine) |
| Reconnects, provisioning AP/HTTP | AirNgin | **host** (no panel; `airngin_request_provisioning()` -> `ESP_ERR_NOT_SUPPORTED`) |
| Time acquisition (SNTP) | AirNgin | **host** (any source); AirNgin only checks the clock is plausible |
| MQTT/TLS, protocol, queues, callbacks | AirNgin | AirNgin |
| Cloud credentials | profile in NVS (written by provisioning) | `airngin_config_t.cloud_credentials`, copied at init; **no NVS** |
| Network state | internal Wi-Fi/IP events | `airngin_external_network_set_connected()` |

Config rules: external requires valid `cloud_credentials` (`ESP_ERR_INVALID_ARG` otherwise); managed rejects `cloud_credentials`
(contradictory); unknown mode -> `ESP_ERR_INVALID_ARG`. `AIRNGIN_CONFIG_DEFAULT()` is managed.

### `airngin_external_network_set_connected(bool)`

External mode only (`ESP_ERR_NOT_SUPPORTED` otherwise, `ESP_ERR_INVALID_STATE` before init). Accepted in INITIALIZED / STARTING / RUNNING / STOPPING.
Non-blocking flag update from any task or ESP event-loop callback (not an ISR). The owner task (<= ~100 ms) emits `NETWORK_*` events and starts/stops MQTT; no user
callback runs inside the call. `ready` and `airngin_publish()` react immediately. Duplicates are idempotent. Every real edge increments a counter, so a quick
down/up pair is still seen: the MQTT session is torn down and queued TX discarded. MQTT starts again `external_reconnect_delay_ms` after the **latest** "up" (default 3 s,
`CONFIG_AIRNGIN_EXTERNAL_RECONNECT_DELAY_MS`), and only while the clock is trusted - never the 60 s managed delay.
The last value survives `airngin_stop()`/`airngin_start()`; `airngin_deinit()` forgets it. A session that is up when the host reports "down" is stopped and its queued
publishes are discarded; command responses in flight are lost.

### Credentials (external) - exactly what the transport needs

`airngin_cloud_credentials_t { project_code (<=20), broker_host (<=100), username (<=16), password (<=16), client_id (<=38) }`. Port 8883, TLS, root CA, MQTT 3.1.1 and topics
are fixed by the protocol. Strings are copied; never logged; never in status/events; wiped on deinit.

### Clock (external)

AirNgin never starts/stops SNTP. The owner task only evaluates whether `time()` is plausible (>= 2024-01-01, the same floor managed mode uses). Network up + clock not
trusted -> `clock_trusted=false`, MQTT/TLS not started, `ready=false`; it proceeds as soon as the host has set the time.

### Reconnect policy (managed vs external)

| Situation | Managed Wi-Fi (unchanged) | External |
|---|---|---|
| IP regained after loss | 60 s after the IP returned | `external_reconnect_delay_ms` (3 s) after the latest host "up"; waits for a trusted clock, then starts at once |
| Broker failure / MQTT error while the network is up | 60 s MQTT back-off | the same 60 s MQTT back-off; the host never has to toggle the network state |
| Quick up/down/up | one restoration timer | the newest "up" replaces the hold; the dropped session cannot return |
| Credentials replaced | n/a | the same external delay, no fake network edge needed |

The external delay only avoids starting TLS in the same instant as the notification; it is not a network-stabilization delay.

### Replacing cloud credentials at run time: `airngin_external_set_cloud_credentials()`

```c
esp_err_t airngin_external_set_cloud_credentials(const airngin_cloud_credentials_t *credentials);
```

| Call state | Result |
|---|---|
| UNINITIALIZED, STOPPING | `ESP_ERR_INVALID_STATE` |
| managed mode | `ESP_ERR_NOT_SUPPORTED` (the stored profile is never touched) |
| NULL or invalid fields | `ESP_ERR_INVALID_ARG`, previous credentials stay in force |
| INITIALIZED, STARTING, RUNNING | `ESP_OK` |

Same validation as the `cloud_credentials` in `airngin_init()` (one validator). Non-blocking; safe from any task, ESP event-loop callbacks and AirNgin event/command callbacks (it needs about 350 bytes
of free caller stack); not ISR safe. The credentials are copied; the previous copy is wiped (optimization-resistant) first; nothing is written to NVS; they survive stop/start and are wiped by deinit.
Passwords and user names are never logged and never appear in status or events (esp-mqtt keeps its own copy while a client exists; it is released when the client is destroyed).

Rotation flow:

```text
host: airngin_external_set_cloud_credentials(new)
  -> validate + copy, wipe old, credential generation N -> N+1, return                 (caller task)
  -> status.ready / mqtt_ready are false and airngin_publish() refuses immediately     (pending replacement)
owner task (<= ~100 ms): stop the old MQTT session (no network edge, no NETWORK_* event)
  -> queued unsent TX is DISCARDED (counted: MQTT_DISCONNECTED.mqtt.tx_discarded)       (accepted under the old identity)
  -> destroy the old client, rebuild topics from the NEW project_code, create a client with the NEW
     broker_host / username / password / client_id (counters rx_dropped / tx_rejected / tx_failed kept)
  -> network up AND clock trusted: start after the external delay -> SUBACK -> MQTT_READY
  -> network down or clock untrusted: nothing is attempted until that changes
```

Several quick calls collapse: only the latest valid generation is applied. A session started under generation N can never become READY once N+1 is installed.

### Credential rejection and recovery (external)

`CONNACK 4/5 -> CREDENTIALS_REJECTED` (once); `status.credentials_rejected = true`; the transport stays suspended - **no retry storm** - for that credential generation. Recovery without any restart:

```text
bad credentials -> CREDENTIALS_REJECTED -> (suspended) -> host: airngin_external_set_cloud_credentials(good)
  -> status.credentials_rejected = false -> new client -> external delay -> SUBACK -> MQTT_READY
```
The flag also clears at the next `MQTT_READY`. A verdict for an older generation is ignored. A full stop/deinit/init also works, but is no longer required.

## Manual re-provisioning (managed mode only)

`airngin_request_provisioning()` (RUNNING only; non-blocking; coalescing; `ESP_ERR_NOT_SUPPORTED` in external mode):

```text
app task: airngin_request_provisioning()  -> sets a request flag, returns ESP_OK
owner   : stop MQTT (drops queued TX)  [if it cannot stop, retry in 1 s; the radio is never switched under a live client]
        : STA stopped -> SoftAP + HTTP panel (120 s)             event PROVISIONING_STARTED   (or PROVISIONING_FAILED + STA restored)
 save   : validate -> write -> read back -> 3 s grace -> restart  event PROVISIONING_SUCCESS (unchanged behaviour)
 timeout: panel closed, STA restarted with the STORED profile     events PROVISIONING_TIMEOUT, PROVISIONING_STOPPED
          (MQTT reconnects after the usual 60 s restoration delay - managed mode only, unchanged; resume is retried every 5 s on failure)
```

The stored profile is untouched until a new one is fully validated, written and verified. A device with no valid profile or in
credential recovery just gets its panel (re)opened (after a timeout it stays idle until the next request or reboot, as before).

## Cancelling provisioning (managed mode only, 1.3.0)

`esp_err_t airngin_cancel_provisioning(void)` - non-blocking, only signals the owner task.

| Result | Meaning |
|---|---|
| `ESP_OK` | a panel is open or a request is still waiting to open it; the cancel was recorded (duplicates coalesce) |
| `ESP_ERR_INVALID_STATE` | lifecycle is not RUNNING, no panel is active/opening, or a new profile was already committed (success wins) |
| `ESP_ERR_NOT_SUPPORTED` | `AIRNGIN_NETWORK_EXTERNAL` |

Provisioning ends in exactly one way per panel: **SUCCESS** (profile committed + verified, then restart), **TIMEOUT** (120 s) or **CANCELLED**. Priority: SUCCESS > cancel/timeout.
A cancel that arrives while a save is in flight is deferred until the save resolves (saved -> success; not saved -> cancel proceeds). Cleanup (close HTTP + SoftAP, restore STA, events) runs once.

```text
cancel, stored profile : close HTTP + SoftAP -> STA restarted with the stored profile -> events CANCELLED, STOPPED
                         -> GOT_IP -> normal managed recovery: MQTT ~60 s after the restored IP (1.2.2 start gate unchanged)
cancel, no profile     : close HTTP + SoftAP -> events CANCELLED, STOPPED -> stays RUNNING and idle
                         (network_connected=false, mqtt_ready=false, provisioning_active=false), NO automatic reopen, NO reboot;
                         airngin_request_provisioning() (or a restart) opens it again
cancel, request pending: the pending request is dropped, the panel never opens, no event
```

## Application protocol: PLAIN or AES (compile-time, 1.4.0)

`CONFIG_AIRNGIN_USE_AES` (default **n**) selects the protocol for the whole firmware. It is independent of diagnostics and of `network_mode`. **TLS (MQTT over port 8883) is always on**; AES is an extra application layer.

| | PLAIN (`n`) | AES (`y`) |
|---|---|---|
| publish | `<project>/DeviceToServer` | `<project>/DeviceToServer/AES` |
| subscribe | `<project>/ServerToDevice/<serial>` | `<project>/ServerToDevice/<serial>/AES` |
| payload | `[{"key":..,"value":..}]` / command JSON (unchanged) | the same JSON sealed in the envelope below |
| key | none | `encryptionKey`: Base64 of exactly 32 bytes |
| clock | trusted clock before MQTT (unchanged) | trusted UTC clock (envelope timestamp); nothing is sealed/opened without it |

Only the personal topic of the selected mode is subscribed (never both).

Envelope (AES-256-GCM, 96-bit random nonce from `esp_fill_random`, 128-bit tag, no AAD; all binary values Base64):
`{"nonce":"<16 chars>","ciphertext":"<b64>","tag":"<24 chars>","version":"1.0","timestamp":<UTC s>,"deviceSerial":"<serial>","more":""}`.

Receive order: JSON object -> required fields -> `version=="1.0"` -> `deviceSerial` (if present and non-empty it must be this device) -> trusted clock and `|now - timestamp| <= 60 s` -> nonce not seen in the last 130 s (64-entry cache; a full cache rejects, never forgets) ->
Base64 and exact nonce/tag sizes -> authenticate + decrypt -> only then the nonce is remembered and the plaintext is handed to the normal parser. Any failure drops the message: no command handler call, no response, a rejection counter and an `AG_AES` diagnostic line (never key material).

Keys: MANAGED_WIFI - the provisioning payload must contain `encryptionKey` (and `isUseEncrypted:true` if the flag is present). EXTERNAL - set `airngin_cloud_credentials_t.encryption_key`. `encryptionKeyProject` (project-wide topics) is accepted but not used by Direct Device.
An AES build never uses plaintext when the key is missing or the payload says `isUseEncrypted:false`; a PLAIN build rejects `isUseEncrypted:true` and ignores the key fields. Public `airngin_publish()` / `airngin_report()` / command handlers are identical in both modes.

Limits: inbound MQTT payload <= 4096 bytes (in AES mode that is the whole envelope, so <= 2,952 plaintext bytes in practice); outbound plaintext <= 4096 bytes (envelope <= 5,631 bytes).

## AirNgin time feed (1.5.0)

```c
airngin_time_subscribe(AIRNGIN_TIME_SOURCE_TEHRAN);          // before or after airngin_start(); non-blocking

static void on_event(const airngin_event_data_t *event, void *ctx)
{
    if (event->type == AIRNGIN_EVENT_TIME_RECEIVED) {
        ESP_LOGI("app", "%04u-%02u-%02u %02u:%02u:%02u dow=%u doy=%u week=%u",
                 event->data.time.year, event->data.time.month, event->data.time.day,
                 event->data.time.hour, event->data.time.minute, event->data.time.second,
                 event->data.time.day_of_week, event->data.time.day_of_year, event->data.time.week_number);
    }
}
airngin_time_info_t latest;
if (airngin_time_get_latest(&latest) == ESP_OK) { /* a copy; ESP_ERR_NOT_FOUND until the first packet */ }
```

A subscription, not a request: the server broadcasts about every 5 minutes (`<project>/Time` = UTC, `<project>/Time/Tehran`), so the first packet can take that long. Values are exactly what the server sent
(`date` is `YYYY/MM/DD` and is NOT converted between calendars). The SDK only checks structural ranges: hour 0-23, minute/second 0-59, month 1-12, day 1-31, `dayOfWeek` 0-7, `dayOfYear` 1-366, `weekNumber` 0-54; seconds are optional (`HH:MM`).
`received_at_ms` is the device's own monotonic clock, not server time. The feed does not influence `ready`/`MQTT_READY` and is not the TLS bootstrap clock (the SDK still needs a trusted system clock before MQTT can connect). Time topics are public: no `/AES` in any build.

| call | rules |
|---|---|
| `airngin_time_subscribe(src)` | INITIALIZED/STARTING/RUNNING, else `ESP_ERR_INVALID_STATE`; unknown `src` -> `ESP_ERR_INVALID_ARG`; replaces any previous source |
| `airngin_time_unsubscribe()` | same states; idempotent; the latest packet stays readable |
| `airngin_time_get_latest(out)` | `ESP_ERR_NOT_FOUND` before the first packet; `ESP_ERR_INVALID_STATE` when UNINITIALIZED |

## Notifications: SMS / push (1.5.0)

```c
airngin_send_notification_to_center("ERROR_01");                                   // product owner / center
airngin_send_notification_to_user("POOL_FULL", AIRNGIN_NOTIFICATION_SMS);          // device owner, SMS (20)
airngin_send_notification_to_user("POOL_FULL", AIRNGIN_NOTIFICATION_PUSH);         // device owner, AirNgin push (30)
```

`code` is a message code configured and approved in the AirNgin panel (use your own codes; these are examples). **These services can be charged to your AirNgin wallet. The SDK does not check balances, never sends anything by itself, and the repository examples never call these functions.**

| | |
|---|---|
| topics / payload | `<project>/SendNotificationToCenter` `{"code":"ERROR_01"}`; `<project>/SendNotificationToUser` `{"code":"POOL_FULL","type":20}` (number; compat switch `CONFIG_AIRNGIN_NOTIFICATION_TYPE_AS_STRING`) |
| QoS | 1 (the SDK's single publish path); a lost PUBACK can in theory repeat a message |
| code | 1..64 bytes (SDK limit, not a server limit), valid UTF-8, no control characters; quotes/backslashes are JSON-escaped |
| `ESP_OK` | accepted by the SDK for MQTT transmission - not delivered, not charged, not accepted downstream (no acknowledgement exists) |
| `ESP_ERR_INVALID_STATE` | not RUNNING or MQTT not ready; nothing is stored for later |
| `ESP_ERR_NO_MEM` | TX queue full |
| `ESP_ERR_NOT_SUPPORTED` | AES build and `/AES` notification topics not confirmed (`CONFIG_AIRNGIN_NOTIFICATION_AES_CONFIRMED=n`); never downgraded to plaintext |

## Cloud Database (1.6.0, optional: `CONFIG_AIRNGIN_ENABLE_CLOUD_DATABASE=y`)

The AirNgin Cloud Database stores up to a few small string records per device. It is an HTTPS API of `app.airngin.com` - not MQTT - authenticated with the device's MQTT user name and password. **Use can be charged to the project owner's wallet; the SDK never calls it by itself.**

```c
uint32_t id;
airngin_database_set("countCar", "42", &id);          // create or UPDATE; the value is an opaque string (it may be JSON)
airngin_database_get("countCar", &id);
airngin_database_delete("countCar", &id);

// in the event handler (owner task); strings are valid only inside the callback
if (event->type == AIRNGIN_EVENT_DATABASE_RESULT) {
    const airngin_database_event_t *r = &event->data.database;
    if (r->status == ESP_OK && r->operation == AIRNGIN_DATABASE_OP_GET) use(r->value, r->value_len);
}
```

| | |
|---|---|
| operations | `set` (AddNewData), `get` (GetDeviceCloud), `delete` (DeleteData). No list / query |
| key | 1..20 characters, English letters and digits only (server rule) |
| value | non-empty string (server rule); SDK limit `CONFIG_AIRNGIN_DATABASE_VALUE_MAX` (default 4096), valid UTF-8. The SDK never reinterprets it |
| records | documentation: up to 5 per device. Enforced by the server (a SET of an existing key updates it) |
| required | RUNNING, network up, trusted clock (TLS), device credentials, project code of 16 and serial of 14 characters; MQTT readiness NOT required |
| concurrency | one request until its result event was delivered; another call returns `ESP_ERR_NO_MEM` |
| result `status` | `ESP_OK` (server isSuccess), `ESP_FAIL` (server refused: see `message`, e.g. unknown key, no wallet credit, record limit), `ESP_ERR_TIMEOUT`, `ESP_ERR_INVALID_RESPONSE`, `ESP_ERR_NO_MEM`, `ESP_ERR_INVALID_STATE` (SDK stopped), or the esp-tls / esp-http error |
| retries | none. After a timeout / transport error the outcome of a SET or DELETE is unknown |
| call errors | `ESP_ERR_INVALID_ARG` / `_SIZE` (key, value), `_INVALID_STATE` (not ready), `_NO_MEM` (busy / allocation), `_NOT_SUPPORTED` (compiled out; AES build without `CONFIG_AIRNGIN_DATABASE_ALLOW_IN_AES_BUILD`) |
| memory | per request on the heap, freed afterwards: key+value copy (<= 4.1 KB), SET form body (<= 3x value), reply buffer (<= `6 x VALUE_MAX + 1024` = 25.6 KB, normally under 1 KB) and a TLS session beside the MQTT one; worker stack 8 KB. No static buffers, no PSRAM |

The device password is part of the query string of GET / DELETE (the server binds those from the query). It is sent over verified TLS only; do not enable debug logging of `esp_http_client` (it prints URLs).
Redirects are never followed. The SDK logs no credentials, and database values only with `CONFIG_AIRNGIN_DIAGNOSTIC_LOG_SECRETS`.
