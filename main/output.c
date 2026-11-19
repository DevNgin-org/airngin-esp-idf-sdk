#include "output.h"
#include "driver/gpio.h"
#include "sdkconfig.h"

static bool logical_on = false;
static bool ready = false;

static bool pin_allowed(int pin)
{
    // N16R8 module flash/PSRAM pins must never be used as application outputs.
    return pin >= 0 && GPIO_IS_VALID_OUTPUT_GPIO(pin) && !(pin >= 26 && pin <= 37);
}

/* Shift only for a valid pin: CONFIG_SWITCH_GPIO=-1 (disabled) must not form 1ULL << -1. */
static uint64_t pin_mask(int pin)
{
    return (pin >= 0 && pin < 64) ? (1ULL << pin) : 0ULL;
}

static int level_for(bool on)
{
#ifdef CONFIG_SWITCH_ACTIVE_LOW
    return on ? 0 : 1;
#else
    return on ? 1 : 0;
#endif
}

esp_err_t output_initialize(void)
{
    if (ready) return ESP_OK;
    logical_on = false;
    const int pin = CONFIG_SWITCH_GPIO;
    if (!pin_allowed(pin)) return ESP_ERR_INVALID_ARG;

    // Load the inactive latch before enabling output direction.
    esp_err_t result = gpio_set_level((gpio_num_t)pin, level_for(false));
    if (result != ESP_OK) return result;
    const gpio_config_t config = {
        .pin_bit_mask = pin_mask(pin),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE
    };
    result = gpio_config(&config);
    ready = result == ESP_OK;
    return result;
}

static esp_err_t change_output(bool on)
{
    if (!ready || !pin_allowed(CONFIG_SWITCH_GPIO)) return ESP_ERR_INVALID_STATE;
    esp_err_t result = gpio_set_level((gpio_num_t)CONFIG_SWITCH_GPIO, level_for(on));
    if (result == ESP_OK) logical_on = on;
    return result;
}

esp_err_t output_on(void) { return change_output(true); }
esp_err_t output_off(void) { return change_output(false); }
bool output_is_on(void) { return logical_on; }
