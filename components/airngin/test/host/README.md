# Host tests

Run everything (needs a C compiler and ESP-IDF's cJSON sources; `IDF_PATH` defaults to `~/.espressif/v5.5.4/esp-idf`):

```sh
components/airngin/test/host/run_tests.sh
```

| Test | What it covers |
|---|---|
| test_identity | serial/producer validation |
| test_provision_query | query decoding, limits, `%23`/`#`, malformed input |
| test_session | provisioning claim/deadline/save-slot logic (`airngin_session.h`) |
| test_prov_fsm | owner-task provisioning decisions (`airngin_prov_fsm.h`) vs fake side effects: manual request, coalescing, timeout -> resume, FAILED, MQTT stop failure, SUCCESS-once, event order |
| test_external | **EXTERNAL mode end to end** (also: external reconnect delay, stale-reconnect cancellation, broker-failure back-off, credential rotation/recovery matrix, 100-rotation stress) - (real `airngin.c`, dispatcher, external runtime, MQTT transport, clock; fake FreeRTOS/ESP-MQTT/time): ownership counters for every forbidden API, network up/down/duplicates/rapid flaps, untrusted clock, stale-session, TX discard, stop/start/deinit with the host network up, credentials rejected, managed routing intact |
| test_lifecycle | the **real** `airngin.c` state machine vs. a scripted runtime mock: start/stop sequences, stop timeout + retry, cleanup failure, owner-task rejection, STARTED ordering, config versioning, network-mode/credential validation (copy, wipe, v1-struct compatibility), external notification gating, publish validation/state gating, status/ready, request_provisioning gating, publish from the command callback |
| test_protocol | the **real** `airngin_protocol.c`: valid/invalid JSON, NUL, `\u0000`, invalid UTF-8, field validation, size limits, 4096-byte payload, handler outcomes, result key |
| test_mqtt_queue | the **real** `airngin_mqtt.c` on host stubs: queue overflow + drop counter, rate-limited log, fragmentation, publish failure, stop/destroy idempotence, TX queue (ready gating, full queue, send failure, disconnect discard + epoch, cleanup with pending TX, repeated cycles), MQTT event ordering, no leaks |

Not covered on host (needs ESP-IDF / hardware): Wi-Fi/netif/HTTP/SNTP teardown order, real timing, TLS.

`run_tests.sh` also compiles the external-mode and shared objects separately and fails if `nm -u` shows any reference to
`esp_wifi_*`, default-Wi-Fi-netif, `esp_netif_sntp_*`, `httpd_*`, `nvs_flash*`, `esp_netif_init` or `esp_event_loop_create_default`.
