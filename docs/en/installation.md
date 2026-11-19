# Installation and repository layout

[Documentation index](README.md) · [فارسی](../fa/installation.md)


## Local component

Copy the reusable component into your ESP-IDF project:

```text
components/
└── airngin/
```

Require it from your application component:

```cmake
idf_component_register(
    SRCS "main.c"
    INCLUDE_DIRS "."
    REQUIRES airngin
)
```

Then:

```c
#include "airngin.h"
```

## ESP-IDF dependency

`components/airngin/idf_component.yml` declares:

```text
ESP-IDF >= 5.5, < 6.0
```

## Repository layout

```text
components/airngin/                  reusable SDK
components/airngin_native/           deprecated compatibility shim
examples/minimal_consumer/           minimal managed example
examples/external_network_consumer/  host-owned network example
main/                                full hardware-validation application
docs/fa/                             Persian docs
docs/en/                             English docs
```

### Do new projects need `airngin_native`?

No. It only keeps the old `airngin_native_start()` source entry point alive and cannot register the modern command/event handlers. New applications should use `airngin.h` directly.

## Partition size

Debug + Cloud Database + AES combinations can exceed the default 1 MB app partition. The root hardware-test project uses Single App Large. Measure your production image and choose an appropriate partition table.

## Build

```bash
source $IDF_PATH/export.sh
idf.py build
```

If an old build directory was configured with a different ESP-IDF Python environment, remove `build/` and run `idf.py reconfigure`. Do not delete `sdkconfig` unless you intentionally want to regenerate all project settings.
