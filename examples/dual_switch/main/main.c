#include "airngin.h"
#include "esp_log.h"
#include <string.h>

static esp_err_t on_command(const airngin_command_t *command, airngin_command_result_t *result, void *ctx)
{
    (void)ctx;
    static bool states[2];
    if (strcmp(command->key,"ch1") && strcmp(command->key,"ch2")) return ESP_ERR_NOT_SUPPORTED;
    if (strcmp(command->value,"on") && strcmp(command->value,"off")) return ESP_ERR_INVALID_ARG;
    int index = command->key[2] - '1';
    states[index] = !strcmp(command->value,"on");
    ESP_LOGI("dual", "ch1=%d ch2=%d", states[0], states[1]);
    return airngin_command_result_set(result, states[index] ? "on" : "off");
}

static void on_event(const airngin_event_data_t *event, void *ctx)
{
    (void)ctx;
    if (event->type == AIRNGIN_EVENT_MQTT_READY) ESP_LOGI("dual", "MQTT ready");
}

void app_main(void)
{
    airngin_config_t config = AIRNGIN_CONFIG_DEFAULT();
    config.command_handler = on_command;
    config.event_handler = on_event;
    esp_err_t err = airngin_init(&config);
    if (err == ESP_OK) err = airngin_start();
    if (err != ESP_OK) ESP_LOGE("minimal", "AirNgin start failed: %s", esp_err_to_name(err));
}
