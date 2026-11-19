#pragma once

#include "airngin.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * DEPRECATED - temporary source-compatibility shim, to be removed before v1.x
 * is declared stable.
 *
 * Starts AirNgin with the build-time defaults. It does NOT preserve the old
 * behaviour: the old implementation reached application GPIO code through a
 * hidden `airngin_bridge_dispatch()` symbol, which no longer exists, and this
 * shim has no way to register a command handler. Every inbound command is
 * therefore ignored. Use airngin_init() + airngin_start() with a
 * command_handler instead (see MIGRATION.md).
 */
#if defined(__GNUC__)
__attribute__((deprecated("use airngin_init() + airngin_start(); this shim has no command handler")))
#endif
esp_err_t airngin_native_start(void);

#ifdef __cplusplus
}
#endif
