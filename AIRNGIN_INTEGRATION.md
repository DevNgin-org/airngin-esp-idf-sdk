# AirNgin SDK refactor engineering notes

## Goal

The original sample integrated AirNgin through `airngin_native_start()` and contained a reverse link from reusable MQTT code to `main/airngin_bridge.c`. The refactor removes that reverse dependency and turns AirNgin into a self-contained ESP-IDF component while preserving the existing wire/provisioning behavior.

## Dependency direction

```text
Application (`main`)
        |
        v
public `airngin.h`
        |
        v
AirNgin lifecycle / runtime configuration
        |
        +--> provisioning / managed Wi-Fi / NVS profile
        +--> trusted clock
        +--> MQTT/TLS transport
        +--> protocol parser
                    |
                    v
            application command callback
```

There are no references from `components/airngin` to `main`, `output.c`, GPIO, or a required application symbol.

## Component packaging

`components/airngin` is the distributable component. Identity and trusted-clock code that previously lived in separate project components are now private implementation files of the same distributable component, so copying/installing AirNgin does not leave unresolved sibling-component dependencies.

`components/airngin_native` is only a local compatibility wrapper for the former component name.

## Public/private boundary

Public:

- `airngin.h`
- `airngin_version.h`

Private:

- profile storage representation
- transport API
- protocol API
- identity validation
- trusted-clock API
- provisioning internals
- MQTT internals

The application no longer includes transport/profile implementation headers.

## Lifecycle

The owner loop has an explicit stop request and a park-then-delete join: the owner quiesces (SNTP, MQTT, HTTP/Wi-Fi) and parks; `airngin_stop()` then deletes it and runs an ordered, failure-aware cleanup (HTTP, MQTT, SNTP, handlers, Wi-Fi stop, Wi-Fi deinit, netifs, event group). A timeout or cleanup error leaves the state STOPPING and the call can be repeated. The default event loop is shared and never deleted.

NVS and `esp_netif` are treated as shared process facilities: AirNgin may initialize them but never erases/deinitializes them.

## Runtime configuration

`airngin_init()` validates and copies:

- serial
- producer code
- managed-network mode
- provisioning label
- provisioning WPA2 password
- command callback
- event callback
- callback context

Runtime transport/provisioning logic uses that copied configuration instead of reading `CONFIG_AIRNGIN_SERIAL` directly. Kconfig remains the source for convenient defaults.

## Generic command boundary

The old MQTT implementation directly accepted only `output` with `on/off` and called `airngin_bridge_dispatch()`.

Now:

1. MQTT validates topic/fragments and queues the complete message.
2. `airngin_protocol_process()` performs the strict AirNgin envelope parsing.
3. `key` and `value` are copied into bounded SDK-owned buffers.
4. The application callback executes on the AirNgin owner task, outside the MQTT SDK callback and outside critical sections.
5. A bounded result value is JSON-escaped with cJSON and published using the same DeviceToServer array format.

The GPIO sample implements the former `output/on|off` behavior, including returning the logical observed state even if its hardware guard rejects a write.

## Concurrency

The MQTT event callback retains ownership of fragment assembly and small transport-state updates. Completed MQTT messages still cross a FreeRTOS queue before parsing/application dispatch.

Application command callbacks never run from the MQTT callback. Runtime event callbacks are emitted outside AirNgin critical sections. Runtime callbacks execute on the owner task and therefore must not call `airngin_stop()`/`airngin_deinit()`; both return `ESP_ERR_INVALID_STATE` on the owner task.

## Transport behavior intentionally preserved

- MQTT over TLS port 8883
- embedded CA and normal hostname/certificate verification
- MQTT 3.1.1
- automatic reconnect disabled
- SUBACK correlation/refusal checks
- 20-second connect/subscription deadline
- bounded 4096-byte fragmented ingress
- exact inbound topic match
- strict JSON end-of-input checks
- escaped NUL rejection
- CONNACK 4/5 credential-recovery classification
- ordinary 60-second retry delay
- 60-second delay after Wi-Fi restoration
- trusted SNTP clock required before TLS

## Provisioning behavior intentionally preserved

- AP-only panel
- fixed AP IP 192.168.1.1
- WPA2 provisioning password is now configuration-driven; the default remains `00000000` for compatibility
- `/health`
- GET and POST `/set`
- 4096-byte decoded JSON bound
- AP socket-local-address enforcement
- NVS readback/rollback behavior
- successful request claims session
- 3-second success restart
- 120-second panel timeout
- rejected MQTT credentials set persistent recovery and reopen provisioning

The provisioning SSID product label is now runtime-configurable; the GPIO example still uses `GpioSwitch`, preserving the sample's visible SSID format.

## Resource ownership

### Shared/not deinitialized

- NVS flash subsystem
- esp-netif core

### Conditionally owned

- default event loop: shared, created if absent, never deleted by AirNgin

### AirNgin-owned in managed-network mode

- Wi-Fi driver instance initialized by AirNgin
- default Wi-Fi AP/STA netifs created by AirNgin
- AirNgin Wi-Fi/IP event handler instances
- HTTP provisioning server
- MQTT client
- MQTT receive queue
- AirNgin owner task/event group

## Remaining validation before production

This package still requires an ESP-IDF 5.5 build in the target toolchain and hardware tests covering:

- fresh device provisioning
- saved profile boot
- AP timeout
- Wi-Fi loss/restore
- SNTP loss/resync
- MQTT connect/SUBACK/refusal paths
- fragmented and malformed inbound messages
- command callback success/unsupported/error behavior
- repeated init/start/stop/deinit cycles
- successful provisioning reboot
- actual relay GPIO/polarity on the target PCB

No claim of physical hardware validation is made by this package.


## 1.1.0 runtime additions

- **Outbound path:** `airngin_publish()` -> validate/copy -> bounded TX queue (pointers to exact-size heap blocks) -> owner task -> `esp_mqtt_client_publish()` on `<projectCode>/DeviceToServer`. Command responses use the same topic and the same serializer. The MQTT callback never touches the TX queue.
- **Session end:** `MQTT_DISCONNECTED` drains queued TX (discarded count in the event). A per-session epoch discards blocks queued by a producer that raced the disconnect. `transport_destroy` closes the public path, waits for in-flight producers, drains, then deletes the queue.
- **Manual re-provisioning:** owner-task state machine `private_include/airngin_prov_fsm.h` (pure logic, host tested). The stored profile is never modified by opening the panel; a timeout resumes station mode.
- **Callback rules:** publish/report/status/request are non-blocking and callable from the command and event callbacks; `airngin_stop()/deinit()` remain forbidden on the owner task.


## 1.2.0 external network mode

```text
                    AirNgin Core (lifecycle, config, status, publish, commands)
                         |
          +--------------+--------------+
          |                             |
    MANAGED WIFI                    EXTERNAL
  airngin_provision.c            airngin_external.c
  Wi-Fi/netif/SNTP/provisioning   host network + host time source
          |                             |
          +--------------+--------------+
                         |   airngin_runtime.c dispatches on the mode chosen at airngin_init()
                       MQTT / TLS (airngin_mqtt.c, shared)  -- cloud credentials: NVS profile | config
```

- **Owner task (external):** every 100 ms: read the host-reported flag + edge counter -> emit `NETWORK_*` -> `airngin_clock_tick()` (trust detection only) -> `airngin_transport_tick()`.
  A changed edge counter while the network was up means the old IP session is over (even for a quick down/up): `airngin_transport_wifi_recovered()` stops MQTT, drains queued TX
  (session epoch). In 1.2.1 external mode no longer uses the managed 60 s timer: the owner sets a single hold time (`airngin_transport_hold_until(now + external_delay)`) on every "up",
  which replaces any earlier one; broker failures still use the transport's own 60 s back-off. No parallel reconnect logic exists.
- **Clock:** `airngin_clock_set_external(true)` switches the clock module to detection only (`time()` >= 2024-01-01); managed mode keeps SNTP acquisition and its rules.
- **Credentials:** external config -> `airngin_cloud_to_profile()` (validated, bounded) -> `airngin_profile` layout used by the transport; the working copy is zeroed after `airngin_transport_init()`;
  the stored copy lives in `ag_config` and is zeroed on deinit. NVS is never initialized in external mode.
- **Build:** `CONFIG_AIRNGIN_ENABLE_MANAGED_WIFI=n` removes `airngin_config.c`, `airngin_provision*.c` and the SNTP code from the build (requirements stay declared; ESP-IDF resolves them before sdkconfig exists).
- **Isolation proof:** host test `test_external.c` + `nm -u` on the external/shared objects (see `VALIDATION.md`).


## 1.2.1 credential replacement and races

- **Two generations, one rule.** Network edge counter (host `up/down`, in `airngin.c`) and credential generation (`airngin_external_set_cloud_credentials`, also in `airngin.c`, bumped together with the
  copied credentials under `ag_lock`). The owner (`ex_step`) compares each against what it last applied: a network edge drops the session (`airngin_transport_drop_session`), a credential change
  replaces client + topics (`airngin_transport_replace_credentials`). `ex_applied_generation` = generation of the credentials the transport holds.
- **No stale READY.** While `cloud_generation != ex_applied_generation` the external runtime reports `mqtt_connected/mqtt_ready=false` and refuses publishes; the session is then destroyed before anything can connect.
  A SUBACK from a dropped session is ignored by the transport (`mt_connected` is false); an undelivered READY notice is discarded in `drop_session`.
- **Rejection is per generation.** `mt_rejected` latches until `replace_credentials` clears it. A verdict is recorded only if its generation is still current.
- **Replacement order.** stop session (TX drained) -> destroy client -> rebuild topics + host -> create client -> hold until `now + external_delay`. The old client is never reused; queues and counters are kept;
  at no time do two clients exist. If stopping or recreating fails the owner retries every second and the replacement stays "pending" (reported as not ready).
- **Wiping.** `airngin_secure_zero()` (volatile writes) clears the previous stored copy, every temporary copy and the transport's broker buffer. esp-mqtt's internal copies live until the client is destroyed.


## Diagnostics architecture (1.2.1)

`private_include/airngin_diag.h` defines `AG_DIAG_I/W/E/V`, `AG_DIAG_DECL/DO` and, when enabled, the helpers implemented in `airngin_diag.c`
(names, SHA-256 fingerprint, `airngin_diag_field` obeying the secret policy, raw/hex dumps, heap/stack snapshots, the owner-task status watcher that logs only state *changes*).
`airngin_diag_text.h` holds the pure escape/hex helpers (host tested). With the master switch off the macros expand to `((void)0)` and `airngin_diag.c` compiles to nothing.
Logging never happens inside a spinlock; the status watcher runs on the owner task.
