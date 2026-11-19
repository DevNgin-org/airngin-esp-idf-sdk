# Receiving commands

[Documentation index](README.md) · [فارسی](../fa/receiving-commands.md)


The SDK hides raw MQTT framing from your product logic and delivers validated `key/value` commands.

```text
ServerToDevice MQTT
→ reassembly/validation
→ AES decrypt (AES build)
→ AirNgin protocol parser
→ owner task
→ command_handler
```

A cloud message may contain an envelope such as:

```json
{"data":"{"key":"ch1","value":"on"}","deviceSerial":"YOUR_SERIAL"}
```

Your callback receives only `ch1` / `on`.

```c
static esp_err_t on_command(const airngin_command_t *command,
                            airngin_command_result_t *result,
                            void *ctx)
{
    (void)ctx;
    if (strcmp(command->key, "ch1") == 0) {
        bool on = strcmp(command->value, "on") == 0;
        // hardware_set_ch1(on);
        return airngin_command_result_set(result, on ? "on" : "off");
    }
    return ESP_ERR_NOT_SUPPORTED;
}
```

You may override the response key with `airngin_command_result_set_key()`.

The command callback runs synchronously on `airngin_owner`; keep it short. Do not call `airngin_stop()` or `airngin_deinit()` from that owner-task callback. Offload slow work to your own task.

With diagnostics enabled, PLAIN mode can show both raw incoming data and the parsed command; AES plaintext remains hidden unless secret diagnostics are explicitly enabled.
