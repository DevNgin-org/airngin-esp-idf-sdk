# Provisioning

[Documentation index](README.md) · [فارسی](../fa/provisioning.md)


Provisioning exists only in managed Wi-Fi mode.

It opens when no valid profile is available, credential recovery requires it, or the application explicitly calls `airngin_request_provisioning()`.

The SoftAP SSID is:

```text
<serial>_<provisioning_label>
```

The current panel session timeout is 120 seconds.

## Open manually

```c
airngin_request_provisioning();
```

The call is asynchronous. The owner task stops MQTT and opens SoftAP + HTTP.

## Cancel manually

```c
airngin_cancel_provisioning();
```

With an old valid profile, station mode is restored. Without a stored profile the SDK stays RUNNING but offline until a new request or reboot.

## Session endings

```text
SUCCESS → save/readback → ~3 s grace → restart
TIMEOUT → close → restore old profile if available
CANCEL  → CANCELLED + STOPPED → restore old profile if available
```

Success wins a race with cancel/timeout.

## GPIO16 in the root hardware app

This is sample/application behavior, not core SDK behavior:

- active LOW + internal pull-up
- 10-second continuous hold opens provisioning
- releasing the pin leaves provisioning open
- another 10-second hold cancels it
- 50 ms default debounce
- one action per hold until release
