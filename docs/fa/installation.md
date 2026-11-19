# نصب و ساختار پروژه

[فهرست مستندات](README.md) · [English](../en/installation.md)


## استفاده به‌عنوان Local Component

پوشه زیر را داخل `components/` پروژه ESP-IDF خود قرار دهید:

```text
components/
└── airngin/
```

و در `main/CMakeLists.txt` کامپوننت را require کنید:

```cmake
idf_component_register(
    SRCS "main.c"
    INCLUDE_DIRS "."
    REQUIRES airngin
)
```

سپس در C:

```c
#include "airngin.h"
```

## وابستگی ESP-IDF

`components/airngin/idf_component.yml` برای SDK 1.6.0 این بازه را مشخص کرده است:

```text
ESP-IDF >= 5.5, < 6.0
```

## ساختار این مخزن

```text
components/airngin/               SDK اصلی
components/airngin_native/        wrapper قدیمی و deprecated
examples/minimal_consumer/        نمونه کوچک Managed
examples/external_network_consumer/ نمونه External
main/                             برنامه تست سخت‌افزار کامل
docs/fa/                          مستند فارسی
docs/en/                          مستند انگلیسی
```

### `airngin_native` لازم است؟

برای پروژه جدید خیر. این پوشه فقط `airngin_native_start()` را برای سورس‌های قدیمی نگه داشته است و command/event handler مدرن را پشتیبانی نمی‌کند. پروژه جدید باید مستقیماً از `airngin.h` استفاده کند.

## Partition

ترکیب Diagnostics + Cloud Database + AES ممکن است از partition پیش‌فرض 1MB عبور کند. پروژه تست ریشه از `Single App Large` استفاده می‌کند. برای محصول واقعی اندازه باینری خودتان را اندازه‌گیری و partition مناسب را انتخاب کنید.

## Build

```bash
source $IDF_PATH/export.sh
idf.py build
```

اگر `sdkconfig` با Python/ESP-IDF دیگری تولید شده و خطای environment می‌گیرید، پاک‌کردن `build/` و `idf.py reconfigure` معمولاً کافی است؛ `sdkconfig` را فقط زمانی حذف کنید که عمداً می‌خواهید همه تنظیمات را از defaults بازسازی کنید.
