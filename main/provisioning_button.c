#include "provisioning_button.h"
#include "provisioning_button_logic.h"

#include "airngin.h"
#include "sdkconfig.h"

#include "driver/gpio.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define BUTTON_GPIO       CONFIG_PROVISIONING_BUTTON_GPIO
#define POLL_MS           20
#define HOLD_MS           CONFIG_PROVISIONING_BUTTON_HOLD_MS
#define DEBOUNCE_MS       CONFIG_PROVISIONING_BUTTON_DEBOUNCE_MS
#define TASK_STACK_BYTES  4096
#define TASK_PRIORITY     5

#if CONFIG_PROVISIONING_BUTTON_GPIO >= 0 && CONFIG_PROVISIONING_BUTTON_GPIO == CONFIG_SWITCH_GPIO
#error "CONFIG_PROVISIONING_BUTTON_GPIO must differ from CONFIG_SWITCH_GPIO (two subsystems on one pin)"
#endif

static const char *TAG = "PROV_BTN";
static bool s_started;

static const char *state_name(airngin_state_t state)
{
    switch (state) {
    case AIRNGIN_STATE_UNINITIALIZED: return "UNINITIALIZED";
    case AIRNGIN_STATE_INITIALIZED:   return "INITIALIZED";
    case AIRNGIN_STATE_STARTING:      return "STARTING";
    case AIRNGIN_STATE_RUNNING:       return "RUNNING";
    case AIRNGIN_STATE_STOPPING:      return "STOPPING";
    default:                          return "?";
    }
}

static void log_status_at_trigger(void)
{
    airngin_status_t st = AIRNGIN_STATUS_INIT;
    if (airngin_get_status(&st) != ESP_OK) {
        ESP_LOGW(TAG, "airngin_get_status failed");
        return;
    }
    ESP_LOGI(TAG, "Lifecycle: %s | Network mode: %s | Provisioning active: %s | Credentials available: %s | Ready: %s",
             state_name(st.lifecycle), st.network_mode == AIRNGIN_NETWORK_EXTERNAL ? "EXTERNAL" : "MANAGED_WIFI",
             st.provisioning_active ? "YES" : "NO", st.credentials_available ? "YES" : "NO", st.ready ? "YES" : "NO");
}

/* Decide at TRIGGER time from the public status: panel active -> cancel it, otherwise open it. */
static void run_action(void)
{
    ESP_LOGI(TAG, "GPIO%d held for %.1f s", BUTTON_GPIO, (double)HOLD_MS / 1000.0);
    airngin_status_t st = AIRNGIN_STATUS_INIT;
    const bool known = airngin_get_status(&st) == ESP_OK;
    log_status_at_trigger();
    if (known && st.provisioning_active) {
        ESP_LOGI(TAG, "action=EXIT_PROVISIONING");
        const esp_err_t err = airngin_cancel_provisioning();
        ESP_LOGI(TAG, "airngin_cancel_provisioning = %s", esp_err_to_name(err));
        if (err == ESP_ERR_INVALID_STATE) {
            ESP_LOGW(TAG, "nothing to cancel (already closed or a new profile was just committed)");
        }
    } else {
        ESP_LOGI(TAG, "action=ENTER_PROVISIONING");
        const esp_err_t err = airngin_request_provisioning();
        ESP_LOGI(TAG, "airngin_request_provisioning = %s", esp_err_to_name(err));
        if (err == ESP_ERR_NOT_SUPPORTED) {
            ESP_LOGE(TAG, "not supported: AirNgin is configured for EXTERNAL network mode");
        } else if (err == ESP_ERR_INVALID_STATE) {
            ESP_LOGE(TAG, "invalid state: AirNgin is not RUNNING (state=%s)", state_name(airngin_get_state()));
        }
    }
    ESP_LOGI(TAG, "waiting for release before rearming");
}

static void provisioning_button_task(void *arg)
{
    (void)arg;
    ESP_LOGI(TAG, "task started: hold GPIO%d LOW for %d ms to toggle provisioning (debounce %d ms)",
             BUTTON_GPIO, HOLD_MS, DEBOUNCE_MS);

    const pb_cfg_t cfg = pb_cfg_make(HOLD_MS, DEBOUNCE_MS);
    pb_t button = { .phase = PB_IDLE };       /* a pin that is already LOW is only the START of a hold */

    for (;;) {
        const int level = gpio_get_level((gpio_num_t)BUTTON_GPIO);
        const int64_t now_us = esp_timer_get_time();
        pb_out_t out;
        pb_step(&button, &cfg, level, airngin_get_state() == AIRNGIN_STATE_RUNNING, now_us, &out);

        if (out.hold_started) ESP_LOGI(TAG, "GPIO%d hold started", BUTTON_GPIO);
#if CONFIG_AIRNGIN_DIAGNOSTIC_LOGS
        if (out.progress_s) ESP_LOGI(TAG, "hold %d/%d s", (int)out.progress_s, (int)(HOLD_MS / 1000));
        if (out.hold_interrupted) ESP_LOGI(TAG, "GPIO%d released early: hold cancelled, no action", BUTTON_GPIO);
#endif
        if (out.trigger) run_action();
        if (out.rearmed) ESP_LOGI(TAG, "GPIO%d released; button rearmed", BUTTON_GPIO);

        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
    }
}

esp_err_t provisioning_button_start(void)
{
    ESP_LOGI(TAG, "init begin");
    if (s_started) return ESP_ERR_INVALID_STATE;
    if (BUTTON_GPIO < 0) {
        ESP_LOGW(TAG, "disabled (CONFIG_PROVISIONING_BUTTON_GPIO=-1)");
        return ESP_OK;
    }
    if (!GPIO_IS_VALID_GPIO(BUTTON_GPIO) || (BUTTON_GPIO >= 26 && BUTTON_GPIO <= 37)) {
        ESP_LOGE(TAG, "GPIO%d is not usable as an input on this module (flash/PSRAM pins are 26-37)", BUTTON_GPIO);
        return ESP_ERR_INVALID_ARG;
    }

    const gpio_config_t cfg = {
        .pin_bit_mask = 1ULL << BUTTON_GPIO,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    const esp_err_t err = gpio_config(&cfg);
    ESP_LOGI(TAG, "gpio_config result=%s", esp_err_to_name(err));
    if (err != ESP_OK) return err;

    /* Read before FreeRTOS scheduling is involved: proof that the wire is visible to the hardware. */
    ESP_LOGI(TAG, "GPIO%d initial level=%d (1 = open/pulled up, 0 = tied to GND)", BUTTON_GPIO,
             gpio_get_level((gpio_num_t)BUTTON_GPIO));

    if (xTaskCreate(provisioning_button_task, "prov_button", TASK_STACK_BYTES, NULL, TASK_PRIORITY, NULL) != pdPASS) {
        ESP_LOGE(TAG, "unable to create the button task (free heap=%u, min free heap=%u)",
                 (unsigned)esp_get_free_heap_size(), (unsigned)esp_get_minimum_free_heap_size());
        return ESP_ERR_NO_MEM;
    }
    s_started = true;
    ESP_LOGI(TAG, "task created");
    return ESP_OK;
}
