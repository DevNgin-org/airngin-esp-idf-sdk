# AirNgin diagnostic logging

Development aid: the serial monitor shows what AirNgin is doing and why. **Nothing here changes behaviour** (timing,
protocol, TLS, queues, priorities, lifecycle). Verified by a differential test of the profile layer against the previous implementation.

## Kconfig

| Option | Default (library) | Hardware-test project | Effect |
|---|---|---|---|
| `CONFIG_AIRNGIN_DIAGNOSTIC_LOGS` | n | y | Master switch. `n` compiles every diagnostic out (strings, helpers, SHA-256 fingerprint code). Warnings/errors stay. |
| `CONFIG_AIRNGIN_DIAGNOSTIC_VERBOSE` | n | y | Payload text of ordinary MQTT commands/telemetry, queue details, heap/stack snapshots, hex dumps (with secrets). |
| `CONFIG_AIRNGIN_DIAGNOSTIC_LOG_SECRETS` | n | y | **DANGEROUS.** Plain-text credentials (see below). Needs `DIAGNOSTIC_LOGS`. Prints a boot warning. |

The hardware-test project sets all three in `sdkconfig.defaults`. **For production delete those lines (or set `n`) and run `idf.py reconfigure`.**
No source edit is needed.

## Secret policy

* **Never printed (default):** Wi-Fi password, MQTT password, MQTT username. Only `<hidden> len=N fp=XXXXXXXX` where `fp` is the first 4 bytes of
  SHA-256 as 8 hex characters - a comparison aid, never stored, never used for authentication.
* **Never printed, even with `LOG_SECRETS`:** the provisioning SoftAP password (only `configured, length=N`).
* **`LOG_SECRETS=y` additionally prints** (exactly the bytes AirNgin saw, control characters escaped as `\r \n \t \xNN`, never raw):
  1. `PROVISIONING RAW RX` - the exact HTTP body (POST) or the raw encoded query *and* the URL-decoded data (GET), **before** any parsing;
  2. `PROVISIONING PARSED` - each field with `len=`;
  3. `PROVISIONING FINAL PROFILE` - what is written to NVS (there is no normalization step: parsed == final);
  4. `NVS PROFILE READBACK` and the stored profile when loaded at boot;
  5. `MQTT EFFECTIVE CREDENTIALS` - what AirNgin hands to esp-mqtt, when the client is created and before every connect attempt;
  6. with `VERBOSE` also a bounded hex dump of SSID, Wi-Fi password, username and MQTT password.
  This proves `HTTP -> parsed -> stored -> NVS readback -> MQTT` carry the same bytes (trailing spaces, CR/LF, truncation, case changes become visible).
* esp-mqtt keeps its own copy of the credentials while a client exists; that is outside AirNgin's control.

## Tags

`AG_LIFE` lifecycle/ready/events/config - `AG_NET` network state - `AG_WIFI` Wi-Fi events (reason names from `wifi_err_reason_t`) - `AG_TIME` SNTP / clock trust -
`AG_PROV` provisioning AP/HTTP/validation - `AG_NVS` profile storage - `AG_MQTT` connect/subscribe/errors - `AG_PROTO` payload parsing - `AG_RX` inbound commands/queue -
`AG_TX` responses/publish - `AG_CMD` command dispatch - `AG_EXT` external-network mode - `AG_TIME_MQTT` AirNgin time feed - `AG_NOTIFY` notifications - `AG_DB` Cloud Database - `AG_AES` AES-256-GCM application layer (AES builds only) - `AG_DIAG` heap/stack/warning - `PROV_BTN` the application's GPIO input.

Logs are state-change based (the status watcher in the owner task prints only *changes*; connect attempts, retries and events print once each).

## Example 1 - boot to READY (managed Wi-Fi, profile stored) - illustrative format

```text
I (412) gpio_switch: Starting AirNgin in MANAGED_WIFI mode
I (420) AG_LIFE: state UNINITIALIZED -> INITIALIZED
W (421) AG_DIAG: ################################################################
W (421) AG_DIAG: WARNING: AIRNGIN SECRET DIAGNOSTIC LOGGING IS ENABLED
W (421) AG_DIAG: Wi-Fi and MQTT credentials are printed in PLAIN TEXT.
W (421) AG_DIAG: DO NOT USE THIS BUILD IN PRODUCTION
W (421) AG_DIAG: ################################################################
I (425) AG_LIFE: ========== AirNgin Configuration ==========
I (425) AG_LIFE: SDK version        : 1.2.1
I (425) AG_LIFE: Network mode       : MANAGED_WIFI
I (425) AG_LIFE: Device serial      : VTRA0007617394
I (425) AG_LIFE: Producer code      : VTRA
I (425) AG_LIFE: Provision label    : GpioSwitch
I (425) AG_LIFE: Provision AP pass  : configured, len=8 (never printed)
I (425) AG_LIFE: Credential source  : Managed NVS profile (read when the runtime starts)
I (425) AG_LIFE: Task stack         : 16384 bytes
I (425) AG_LIFE: RX queue depth     : 8
I (425) AG_LIFE: TX queue depth     : 8
I (425) AG_LIFE: MQTT port          : 8883
I (425) AG_LIFE: TLS                : enabled (certificate + hostname verification)
I (425) AG_LIFE: Root CA            : embedded
I (425) AG_LIFE: Diagnostics        : enabled, verbose, SECRET LOGGING
I (425) AG_LIFE: ============================================
I (430) AG_LIFE: state INITIALIZED -> STARTING
I (431) AG_NET: managed Wi-Fi runtime starting
I (445) AG_NVS: nvs_flash_init OK
I (450) AG_NVS: opening namespace "airngin" (read-only)
I (450) AG_NVS: reading profile blob "profile"
I (452) AG_NVS: profile length=294 (expected 294)
I (452) AG_NVS: parse OK; profile validation = OK
I (452) AG_NVS: profile found
I (453) AG_NVS: ========== Stored Profile ==========
I (453) AG_NVS: modemSsid      = "Razhman" len=7
I (453) AG_NVS: modemPass      = "example-wifi-pw" len=15
I (453) AG_NVS: projectCode    = "76679376543724XN" len=16
I (453) AG_NVS: mqttBroker     = "mqtt.airngin.com" len=16
I (453) AG_NVS: mqttUser       = "example-user" len=12
I (453) AG_NVS: mqttPass       = "example-mqtt-pw" len=15
I (453) AG_NVS: clientId       = "DVC-76679376543724XN-VTRA0007617394-10" len=38
I (453) AG_NVS: recovery       = false
I (454) AG_NVS: Wi-Fi SSID="Razhman" Wi-Fi password length=15
I (455) AG_NVS: profile loaded: stored=YES recovery_flag=NO
I (470) AG_WIFI: STA netif created
I (470) AG_WIFI: AP netif created
I (520) AG_WIFI: Wi-Fi driver init
I (522) AG_WIFI: Wi-Fi mode=STA; stored profile will be used (ssid="Razhman")
I (530) AG_MQTT: client created: host=mqtt.airngin.com port=8883 TLS=1 (certificate + hostname verification)
I (530) AG_MQTT: publish topic   = 76679376543724XN/DeviceToServer
I (530) AG_MQTT: subscribe topic = 76679376543724XN/ServerToDevice/VTRA0007617394
I (535) AG_LIFE: owner task created (stack 16384 bytes), gated until STARTED is delivered
I (536) AG_LIFE: event STARTED
I (537) AG_LIFE: state STARTING -> RUNNING (owner task released)
I (640) AG_WIFI: STA_START
I (645) AG_WIFI: connecting ssid="Razhman": esp_wifi_connect ESP_OK (0x0) (next attempt in 60 s if still offline)
I (2210) AG_WIFI: STA_CONNECTED ssid="Razhman" channel=6 authmode=3
I (3400) AG_WIFI: GOT_IP ip=192.168.1.23 mask=255.255.255.0 gw=192.168.1.1
I (3500) AG_LIFE: event NETWORK_CONNECTED
I (3500) AG_NET: network_connected 0 -> 1 source=MANAGED_WIFI
I (3510) AG_TIME: SNTP started (server time.cloudflare.com)
I (3510) AG_TIME: waiting for trusted clock (up to 20 s per attempt)
I (4300) AG_TIME: system time=2026-11-09 14:03:12 UTC
I (4300) AG_TIME: clock trusted
I (4400) AG_MQTT: ========== MQTT Connect Attempt ==========
I (4400) AG_MQTT: Attempt             : 1
I (4400) AG_MQTT: Host                : mqtt.airngin.com
...
I (4400) AG_MQTT: Password fingerprint: 7A91C2E4
W (4400) AG_MQTT: ========== MQTT EFFECTIVE CREDENTIALS (about to connect) ==========
I (4400) AG_MQTT: project_code = 76679376543724XN
I (4400) AG_MQTT: password     = "example-mqtt-pw" len=15
W (4400) AG_MQTT: =====================================================
I (4420) AG_MQTT: BEFORE_CONNECT (TLS handshake + CONNECT starting)
I (5100) AG_MQTT: CONNECTED (CONNACK accepted)
I (5100) AG_MQTT: SUBSCRIBE request topic=76679376543724XN/ServerToDevice/VTRA0007617394 qos=1 msg_id=7
I (5160) AG_MQTT: SUBACK received msg_id=7
I (5160) AG_MQTT: MQTT READY (publish topic=76679376543724XN/DeviceToServer)
I (5200) AG_LIFE: ready 0 -> 1
I (5200) AG_LIFE: network=1 clock=1 mqtt_connected=1 mqtt_ready=1
```

## Example 2 - provisioning from GPIO16 - illustrative format

```text
I (80210) PROV_BTN: GPIO16 hold started
I (81210) PROV_BTN: hold 1/10 s          (progress lines only with diagnostics on)
I (89210) PROV_BTN: hold 9/10 s
I (90212) PROV_BTN: GPIO16 held for 10.0 s
I (90212) PROV_BTN: Lifecycle: RUNNING | Network mode: MANAGED_WIFI | Provisioning active: NO | Credentials available: YES | Ready: YES
I (90213) PROV_BTN: action=ENTER_PROVISIONING
I (90263) PROV_BTN: airngin_request_provisioning = ESP_OK
I (90263) PROV_BTN: waiting for release before rearming
I (90370) AG_MQTT: client stopped (session closed, queued publishes discarded)
I (90372) AG_PROV: ========== Provisioning Begin ==========
I (90372) AG_PROV: Reason              : application request (airngin_request_provisioning(); the SDK does not know which input triggered it)
I (90372) AG_PROV: Current state       : RUNNING
I (90372) AG_PROV: Stored profile      : yes
I (90372) AG_PROV: Network mode        : MANAGED_WIFI
I (90373) AG_WIFI: stopping the running Wi-Fi (STA) to open the provisioning AP
I (90420) AG_WIFI: STA_STOP
I (90421) AG_PROV: SoftAP starting
I (90560) AG_PROV: SSID=VTRA0007617394_GpioSwitch
I (90560) AG_PROV: channel=1 auth=WPA2 max_connections=4
I (90560) AG_PROV: AP password: configured, length=8 (never printed)
I (90560) AG_PROV: AP IP=192.168.1.1
I (90580) AG_PROV: HTTP server started (max 4 sockets, LRU purge on)
I (90581) AG_PROV: GET /health available
I (90581) AG_PROV: GET/POST /set available
I (90582) AG_PROV: provisioning timeout=120 s
I (90600) AG_LIFE: event PROVISIONING_STARTED
...
I (101200) AG_PROV: HTTP POST /set (socket fd=54)
I (101200) AG_PROV: client accepted from AP interface
I (101200) AG_PROV: content_length=253 (limit 4096)
I (101230) AG_PROV: ========== PROVISIONING RAW RX ==========
I (101230) AG_PROV: Method       : POST
I (101230) AG_PROV: URI          : /set
I (101230) AG_PROV: Content len  : 253
I (101230) AG_PROV: Raw payload (253 bytes):
I (101230) AG_PROV: {"modemSsid":"Razhman","modemPass":"example-wifi-pw","projectCode":"76679376543724XN",...}
I (101231) AG_PROV: =========================================
I (101233) AG_PROV: validate Wi-Fi SSID     PASS (len=7/32)
I (101233) AG_PROV: validate Wi-Fi password PASS (len=15/64)
...
I (101233) AG_PROV: payload parse OK, all 7 required fields valid
I (101234) AG_PROV: ========== PROVISIONING PARSED ==========
...  (same field listing: modemSsid ... clientId, with "escaped" text and len=N)
I (101240) AG_PROV: ========== PROVISIONING FINAL PROFILE ==========
I (101241) AG_NVS: opening namespace "airngin" (read/write)
I (101242) AG_NVS: writing new profile (294 bytes, previous profile exists)
I (101260) AG_NVS: commit result=ESP_OK (0x0)
I (101261) AG_NVS: readback verification begin
I (101263) AG_NVS: readback verification PASS
I (101263) AG_NVS: ========== NVS PROFILE READBACK ==========
I (101270) AG_PROV: ========== Provisioning Success ==========
I (101270) AG_PROV: Restart scheduled     : 3000 ms
I (101300) AG_LIFE: event PROVISIONING_SUCCESS
I (101300) AG_PROV: new profile saved: device restarts in 3000 ms
I (104300) AG_PROV: restarting device after successful provisioning
```

Timeout instead of a new profile:

```text
I (210600) AG_PROV: ========== Provisioning Timeout ==========
I (210600) AG_PROV: New profile saved   : NO
I (210600) AG_PROV: Previous profile    : retained
I (210600) AG_PROV: Returning to STA    : YES
I (210601) AG_LIFE: event PROVISIONING_TIMEOUT
I (210605) AG_WIFI: restoring previous STA profile ssid="Razhman"
I (210700) AG_WIFI: STA restored; reconnecting
```

## Example 3 - broker rejects the credentials - illustrative format

```text
W (6100) AG_MQTT: ========== MQTT Error ==========
W (6100) AG_MQTT: error_type            : 2 CONNECTION_REFUSED (broker CONNACK)
W (6100) AG_MQTT: tls_last_esp_err      : 0x0 (ESP_OK)
W (6100) AG_MQTT: tls_stack_err         : 0x0
W (6100) AG_MQTT: cert_verify_flags     : 0x0
W (6100) AG_MQTT: socket_errno          : 0
W (6100) AG_MQTT: connection_return_code: 4 (BAD_USERNAME_PASSWORD)
W (6100) AG_MQTT: ================================
E (6100) AG_MQTT: ========== Credentials Rejected ==========
E (6100) AG_MQTT: Project code        : 76679376543724XN
E (6100) AG_MQTT: Device serial       : VTRA0007617394
E (6100) AG_MQTT: Client ID           : DVC-76679376543724XN-VTRA0007617394-10
E (6100) AG_MQTT: Username length     : 12
E (6100) AG_MQTT: Password length     : 15
E (6100) AG_MQTT: Password fingerprint: 7A91C2E4
E (6100) AG_MQTT: Broker response     : BAD_USERNAME_PASSWORD (code 4)
E (6100) AG_MQTT: Recovery action     : OPEN PROVISIONING (profile flagged for recovery)
E (6100) AG_MQTT: ==========================================
```

Compare `Password fingerprint` here with the one printed in the provisioning payload and the NVS readback: equal fingerprints mean the same password bytes.

## AES protocol mode (`CONFIG_AIRNGIN_USE_AES=y`) - illustrative format

```text
I (210) AG_LIFE: AirNgin protocol mode : AES
I (210) AG_LIFE: AES application layer : enabled (AES-256-GCM envelope on top of TLS; needs a valid encryptionKey)
I (210) AG_LIFE: Publish topic         : <projectCode>/DeviceToServer/AES
I (210) AG_LIFE: Subscribe topic       : <projectCode>/ServerToDevice/VTRA0007617394/AES
I (4210) AG_PROV: Application protocol : AES (compile-time CONFIG_AIRNGIN_USE_AES=y)
I (4210) AG_PROV: AES key material      : present
I (4210) AG_PROV: AES key validation    : PASS (Base64 -> 32 bytes, text length=44 fp=9F3A21C0; key is never printed)
I (4530) AG_MQTT: publish topic   = 76679376543724XN/DeviceToServer/AES
I (4530) AG_MQTT: subscribe topic = 76679376543724XN/ServerToDevice/VTRA0007617394/AES
I (4530) AG_AES: application layer AES-256-GCM enabled; key source=provisioning/credentials, length=32 bytes, fp=9F3A21C0 (key never printed)
I (9120) AG_AES: RX AES envelope len=262
I (9120) AG_AES: version=1.0 ciphertext_len=60 nonce_len=12 tag_len=16 timestamp=1790000123
I (9121) AG_AES: authentication PASS
I (9121) AG_AES: decrypted_len=72
I (9125) AG_AES: encrypt plain_len=33
I (9125) AG_AES: envelope_len=229
I (9125) AG_AES: publish topic=76679376543724XN/DeviceToServer/AES
W (9300) AG_AES: RX rejected: AUTHENTICATION_FAILED (total rejected=1); command handler NOT called, no response
```

PLAIN mode prints `AirNgin protocol mode : PLAIN`, `AES application layer : disabled`, the plain topics and `AG_PROTO: application encryption disabled (PLAIN); MQTT is still TLS-protected`; no `AG_AES` line ever appears.
In AES builds the decrypted command key/value are shown as `<hidden, N bytes>` unless `CONFIG_AIRNGIN_DIAGNOSTIC_LOG_SECRETS=y`. The AES key itself is never printed, even with secret logging.

## Time feed and notifications (1.5.0) - illustrative format

```text
I (5300) AG_TIME_MQTT: time subscription requested: Tehran (recorded; the owner task subscribes when MQTT is ready)
I (5410) AG_TIME_MQTT: subscribing topic=76679376543724XN/Time/Tehran qos=0 msg_id=8
I (5470) AG_TIME_MQTT: SUBACK msg_id=8
I (300112) AG_TIME_MQTT: RX payload len=104 (Tehran)
I (300112) AG_TIME_MQTT: parsed 2026-11-10 10:15:30
I (300112) AG_TIME_MQTT: day_of_week=3 day_of_year=314 week_number=46
I (400000) AG_NOTIFY: user notification requested (channel=SMS (20))
I (400000) AG_NOTIFY: result: ESP_OK (0x0) (queued; ESP_OK is NOT a delivery confirmation)
I (400010) AG_NOTIFY: topic=76679376543724XN/SendNotificationToUser
I (400040) AG_NOTIFY: MQTT publish msg_id=11 len=33
```

Nothing is logged between packets. The message code itself is printed only with `CONFIG_AIRNGIN_DIAGNOSTIC_VERBOSE`.

## Cloud Database (1.6.0) - illustrative format

```text
I (9000) AG_DB: request operation=SET key="countCar" payload_len=2
I (9000) AG_DB: queued request_id=1
I (9010) AG_DB: HTTP POST app.airngin.com/api/v1.0/DeviceCloud/AddNewData
I (10120) AG_DB: RX response request_id=1
I (10120) AG_DB: operation=SET result=SUCCESS http_status=200 value_len=0
W (11000) AG_DB: request refused: network is down
```

The credentials, the request query / body and the stored value are never logged (the value only with `CONFIG_AIRNGIN_DIAGNOSTIC_LOG_SECRETS`).
