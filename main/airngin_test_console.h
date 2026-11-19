#pragma once

#include "airngin.h"
#include "esp_err.h"

// DEVELOPMENT-ONLY AIRNGIN SDK TEST CONSOLE.
// MAY INVOKE PAID SERVICES. NEVER ENABLE IN PRODUCTION.

esp_err_t airngin_test_console_start(void);

/** Forward from the application's one existing AirNgin event callback. */
void airngin_test_console_handle_event(const airngin_event_data_t *event);
