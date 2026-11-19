# Provisioning

[فهرست مستندات](README.md) · [English](../en/provisioning.md)


Provisioning فقط در `AIRNGIN_NETWORK_MANAGED_WIFI` وجود دارد.

## چه زمانی باز می‌شود؟

- دستگاه پروفایل معتبر ندارد.
- credential-recovery فعال شده است.
- برنامه `airngin_request_provisioning()` را صدا می‌زند.
- در برنامه تست ریشه، GPIO16 به مدت 10 ثانیه LOW نگه داشته می‌شود.

## رفتار پنل

SDK یک SoftAP با SSID زیر می‌سازد:

```text
<serial>_<provisioning_label>
```

و HTTP endpointهای provisioning را باز می‌کند. timeout پیش‌فرض session فعلی 120 ثانیه است.

## API دستی

```c
esp_err_t err = airngin_request_provisioning();
```

این تابع non-blocking است؛ درخواست را ثبت می‌کند و owner task MQTT را می‌بندد و panel را باز می‌کند.

برای خروج دستی:

```c
airngin_cancel_provisioning();
```

اگر پروفایل قبلی معتبر باشد، SDK بعد از بستن panel به STA برمی‌گردد. اگر پروفایل وجود نداشته باشد، SDK RUNNING ولی offline می‌ماند تا درخواست بعدی یا reboot.

## سه پایان طبیعی Session

```text
SUCCESS  → profile save/readback → حدود 3s → restart
TIMEOUT  → close → restore old profile if available
CANCEL   → PROVISIONING_CANCELLED → close → restore old profile if available
```

اگر success با cancel/timeout race کند، success اولویت دارد.

## GPIO16 در نمونه ریشه

این رفتار **بخشی از SDK عمومی نیست**؛ فقط hardware-test app است:

- active LOW + internal pull-up
- debounce پیش‌فرض 50ms
- نگه‌داشتن 10s در حالت عادی → Provisioning
- رهاکردن → پنل باز می‌ماند
- نگه‌داشتن دوباره 10s در حالت Provisioning → Cancel
- نگه‌داشتن طولانی‌تر → فقط یک action تا زمان release

گزینه‌ها در `main/Kconfig.projbuild` هستند.
