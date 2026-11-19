# external_network_consumer

AirNgin in **`AIRNGIN_NETWORK_EXTERNAL`** mode: this application owns NVS, `esp_netif`, the default event loop, the Wi-Fi driver,
the STA netif, the Wi-Fi connection/reconnect and SNTP. AirNgin owns only MQTT/TLS, the AirNgin protocol, its queues, command
handling and publish/report. There is **no** AirNgin provisioning here (`airngin_request_provisioning()` is not supported in this mode).

Needs only `components/airngin` and standard ESP-IDF components - no `output.c`, no GPIO sample. Configure with
`idf.py menuconfig` -> "AirNgin external-network example" (Wi-Fi + cloud credentials; defaults contain no secrets), then `idf.py build flash monitor`.

See `../../README.md` for how this differs from the root hardware-test app and from `minimal_consumer`.
