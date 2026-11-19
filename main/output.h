#pragma once

#include <stdbool.h>
#include "esp_err.h"

esp_err_t output_initialize(void);
esp_err_t output_on(void);
esp_err_t output_off(void);
bool output_is_on(void);
