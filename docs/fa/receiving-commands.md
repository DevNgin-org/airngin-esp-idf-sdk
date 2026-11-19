# دریافت فرمان از AirNgin

[فهرست مستندات](README.md) · [English](../en/receiving-commands.md)


SDK پیام MQTT خام را از برنامه مخفی می‌کند و به application یک `key/value` ساده می‌دهد.

## جریان دریافت

```text
ServerToDevice MQTT
      ↓
fragment reassembly / validation
      ↓
AES decrypt (در build AES)
      ↓
AirNgin protocol parser
      ↓
owner task
      ↓
command_handler
```

مثلاً Cloud ممکن است داده‌ای شبیه این بفرستد:

```json
{"data":"{"key":"ch1","value":"on"}","deviceSerial":"YOUR_SERIAL"}
```

application callback فقط این را می‌بیند:

```text
key   = ch1
value = on
```

## Callback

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

برای override کردن response key:

```c
airngin_command_result_set_key(result, "output");
airngin_command_result_set(result, "on");
```

## Context و محدودیت مهم

command handler روی `airngin_owner` اجرا می‌شود و فرمان‌ها یکی‌یکی پردازش می‌شوند. callback باید سریع باشد.

از داخل command handler:

- queryهای سبک مثل status مجازند.
- `airngin_stop()` و `airngin_deinit()` مجاز نیستند و `ESP_ERR_INVALID_STATE` می‌دهند، چون owner task نمی‌تواند منتظر پایان خودش بماند.

برای کار سنگین، درخواست را به task خودتان منتقل کنید.

## Diagnostics

با Diagnostics روشن، PLAIN RX هم payload خام و هم command parse‌شده را نشان می‌دهد. در AES، plaintext فقط با secret diagnostics قابل مشاهده است.
