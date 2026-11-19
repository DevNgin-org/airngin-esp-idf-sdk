#include "airngin.h"
#include "esp_log.h"

static esp_err_t on_command(const airngin_command_t *command, airngin_command_result_t *result, void *ctx)
{
    (void)ctx;
    ESP_LOGI("minimal", "command key=%s", command->key);
    return airngin_command_result_set(result, "ok");
}

static void on_event(const airngin_event_data_t *event, void *ctx)
{
    (void)ctx;
    if (event->type == AIRNGIN_EVENT_MQTT_READY) (void)airngin_report("boot", "ready");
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
