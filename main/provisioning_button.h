#pragma once

#include "esp_err.h"

/*
 * Application-owned provisioning input (GPIO CONFIG_PROVISIONING_BUTTON_GPIO, default 16, active LOW,
 * internal pull-up). Connecting it to GND asks AirNgin to open its provisioning panel via
 * airngin_request_provisioning() (MANAGED_WIFI mode only). Call after airngin_start().
 */
esp_err_t provisioning_button_start(void);
