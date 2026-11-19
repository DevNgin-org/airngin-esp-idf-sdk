# Cloud Database

[فهرست مستندات](README.md) · [English](../en/cloud-database.md)


Cloud Database در SDK 1.6.0 **MQTT نیست**؛ یک HTTPS API جداگانه روی `app.airngin.com` است.

## فعال‌سازی

```text
CONFIG_AIRNGIN_ENABLE_CLOUD_DATABASE=y
```

این گزینه certificate bundle موردنیاز HTTPS را هم فعال می‌کند.

## عملیات موجود

فقط سه عملیات رسمی وجود دارد:

```c
airngin_database_set(key, value, &request_id);
airngin_database_get(key, &request_id);
airngin_database_delete(key, &request_id);
```

`SET` اگر key وجود داشته باشد آن را update می‌کند.

## Set

```c
uint32_t id;
esp_err_t err = airngin_database_set("counter1", "42", &id);
```

Endpoint SDK:

```text
POST https://app.airngin.com/api/v1.0/DeviceCloud/AddNewData
application/x-www-form-urlencoded
```

پارامترهای platform: `Username`, `Password`, `DeviceSerial`, `ProjectCode`, `Key`, `Value`. Username/Password همان credential دستگاه هستند و SDK آن‌ها را از effective profile/credentials می‌گیرد؛ application لازم نیست آن‌ها را به API بدهد.

## Get

```c
airngin_database_get("counter1", &id);
```

SDK از endpoint `GetDeviceCloud` استفاده می‌کند. نتیجه async است.

## Delete

```c
airngin_database_delete("counter1", &id);
```

Delete از query parameters استفاده می‌کند.

## نتیجه Async

`ESP_OK` از API یعنی request پذیرفته شده، نه اینکه سرور موفق بوده است. نتیجه در:

```c
AIRNGIN_EVENT_DATABASE_RESULT
```

می‌آید:

```c
case AIRNGIN_EVENT_DATABASE_RESULT: {
    const airngin_database_event_t *db = &event->data.database;
    ESP_LOGI(TAG, "op=%d id=%lu status=%s http=%d success=%d",
             db->operation, (unsigned long)db->request_id,
             esp_err_to_name(db->status), db->http_status, db->server_success);
    if (db->value) ESP_LOGI(TAG, "value=%.*s", (int)db->value_len, db->value);
    break;
}
```

### Lifetime

`key`, `value` و `message` فقط هنگام event callback معتبرند. اگر بعداً نیاز دارید، همان‌جا copy کنید.

## Preconditions

Database به MQTT_READY وابسته نیست. API به `RUNNING`، network، clock معتبر و credential موجود نیاز دارد.

## همزمانی و Retry

- فقط یک درخواست Database در هر لحظه؛ درخواست دوم تا تحویل event قبلی با `ESP_ERR_NO_MEM` رد می‌شود.
- worker HTTPS جداست؛ owner task و caller منتظر network نمی‌مانند.
- mutationها خودکار retry نمی‌شوند. Timeout در SET/DELETE ممکن است outcome نامشخص ایجاد کند؛ با GET وضعیت را بررسی کنید.

## محدودیت‌ها

- Key: 1..20 کاراکتر و فقط حروف انگلیسی/عدد (قانون platform).
- `CONFIG_AIRNGIN_DATABASE_VALUE_MAX` یک limit حافظه‌ای SDK است؛ پیش‌فرض 4096.
- مستند رسمی فعلی AirNgin «تا 5 رکورد برای هر ابزار» را ذکر می‌کند؛ این سیاست platform است، نه محدودیت صف/حافظه SDK.

## AES build

Cloud Database application-layer AES ندارد؛ HTTPS/TLS مستقل است. برای جلوگیری از برداشت اشتباه، SDK در build AES به‌صورت پیش‌فرض Database را `ESP_ERR_NOT_SUPPORTED` می‌کند تا زمانی که آگاهانه این گزینه را فعال کنید:

```text
CONFIG_AIRNGIN_DATABASE_ALLOW_IN_AES_BUILD=y
```

این گزینه یعنی قبول می‌کنید Database فقط با HTTPS/TLS محافظت شود.

مستند رسمی: [دیتابیس ابری برای ابزارها](https://docs.airngin.com/fa/docs/tutorial-database/getting-started/)
