#include "airngin_native.h"

esp_err_t airngin_native_start(void)
{
    airngin_state_t state = airngin_get_state();
    if (state == AIRNGIN_STATE_UNINITIALIZED) {
        airngin_config_t config = AIRNGIN_CONFIG_DEFAULT();
        /* Preserve the original sample's provisioning SSID suffix. */
        config.provisioning_label = "GpioSwitch";
        esp_err_t err = airngin_init(&config);
        if (err != ESP_OK) return err;
        state = AIRNGIN_STATE_INITIALIZED;
    }
    return state == AIRNGIN_STATE_INITIALIZED ? airngin_start() : ESP_ERR_INVALID_STATE;
}
