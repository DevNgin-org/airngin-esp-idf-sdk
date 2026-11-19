# Troubleshooting

[Documentation index](README.md) · [فارسی](../fa/troubleshooting.md)


## Publish returns `ESP_ERR_INVALID_STATE`

Publish/report require `ready=true`. Check lifecycle, network, clock trust, MQTT ready and credential rejection with `airngin_get_status()` or the test console `status` command.

## Clock is not trusted

TLS certificate validation needs correct system time. Managed mode uses its SNTP path; external mode requires the host to provide a trustworthy clock.

## Device immediately opens provisioning

No usable profile may exist, or managed credential-recovery state may be active. Inspect `AG_PROV` and `credentials_rejected`.

## GPIO16 does not open provisioning

GPIO16 behavior belongs to the root hardware app. Check `CONFIG_PROVISIONING_BUTTON_GPIO`, hold/debounce settings, and keep the pin continuously LOW for the configured hold duration (10 seconds by default).

## Firmware does not fit the 1 MB app partition

AES, Cloud Database/certificate bundle and diagnostics increase flash usage. Use a suitable partition table (the root test app uses Single App Large) or disable unused features for production.

## Cloud Database errors

- enable `CONFIG_AIRNGIN_ENABLE_CLOUD_DATABASE`
- require RUNNING + network + trusted clock + credentials
- MQTT_READY is not required
- inspect `AIRNGIN_EVENT_DATABASE_RESULT`; API `ESP_OK` is not server success

`CONFIG_AIRNGIN_DATABASE_LOG_REQUEST_PARAMS` prints credentials in plaintext. Use it only for short-lived private debugging and disable it immediately afterward.

## Serial console cannot accept commands

Use 115200 baud, **LF** line ending and text mode. If the prompt appears but commands never execute, line ending is the first thing to check.

## Serial port is busy on macOS

Only one process can own `/dev/cu.usbmodem...`. Do not run VS Code Serial Monitor, `idf_monitor` and miniterm at the same time. `lsof /dev/cu.usbmodem...` shows the process holding the port.

## `waiting for download`

`DOWNLOAD(USB/UART0)` means the ESP32-S3 ROM bootloader is waiting for firmware over USB/UART; it is not downloading from the Internet. Release BOOT/GPIO0 and reset, or flash the device.

## SDK Configuration Editor Python mismatch

If the build cache references a different ESP-IDF Python environment:

```bash
rm -rf build
idf.py reconfigure
```

Do not delete `sdkconfig` unless you intentionally want to reset project configuration.
