#include "mock_runtime.h"
#include "sdkconfig.h"
#include <stdio.h>
#include <string.h>

esp_err_t mock_start_result;
esp_err_t mock_stop_results[8];
int mock_stop_calls, mock_start_calls, mock_release_calls;
bool mock_in_owner;
int (*mock_stop_hook)(void);

airngin_runtime_status_t mock_status;
esp_err_t mock_publish_result;
int mock_publish_calls, mock_request_calls, mock_cancel_calls;
esp_err_t mock_cancel_result = ESP_OK;
char mock_last_key[80], mock_last_value[600];
static airngin_effective_cloud_credentials_t mock_effective_credentials;
static bool mock_effective_credentials_valid;

void mock_reset(void)
{
    memset(&mock_status, 0, sizeof(mock_status));
    mock_publish_result = ESP_OK;
    mock_publish_calls = mock_request_calls = mock_cancel_calls = 0;
    mock_cancel_result = ESP_OK;
    mock_notify_calls = 0; mock_notify_result = ESP_OK; mock_notify_code[0] = 0;
    mock_last_key[0] = mock_last_value[0] = 0;
    mock_start_result = ESP_OK;
    memset(mock_stop_results, 0, sizeof(mock_stop_results));
    mock_stop_calls = mock_start_calls = mock_release_calls = 0;
    mock_in_owner = false;
    mock_stop_hook = NULL;
    airngin_secure_zero(&mock_effective_credentials, sizeof(mock_effective_credentials));
    mock_effective_credentials_valid = false;
}

void mock_set_effective_cloud_credentials(const char *project, const char *username, const char *password)
{
    airngin_secure_zero(&mock_effective_credentials, sizeof(mock_effective_credentials));
    mock_effective_credentials_valid = project && username && password;
    if (!mock_effective_credentials_valid) return;
    mock_effective_credentials.source = AIRNGIN_EFFECTIVE_CREDENTIALS_MANAGED_NVS_PROFILE;
    snprintf(mock_effective_credentials.project_code, sizeof(mock_effective_credentials.project_code), "%s", project);
    snprintf(mock_effective_credentials.username, sizeof(mock_effective_credentials.username), "%s", username);
    snprintf(mock_effective_credentials.password, sizeof(mock_effective_credentials.password), "%s", password);
    snprintf(mock_effective_credentials.client_id, sizeof(mock_effective_credentials.client_id), "mock-client");
    snprintf(mock_effective_credentials.broker_host, sizeof(mock_effective_credentials.broker_host), "broker.example.com");
    snprintf(mock_effective_credentials.device_serial, sizeof(mock_effective_credentials.device_serial), "%s", CONFIG_AIRNGIN_SERIAL);
}

esp_err_t airngin_runtime_get_effective_cloud_credentials(airngin_effective_cloud_credentials_t *out)
{
    if (!out) return ESP_ERR_INVALID_ARG;
    if (!mock_effective_credentials_valid) {
        memset(out, 0, sizeof(*out));
        return ESP_ERR_INVALID_STATE;
    }
    *out = mock_effective_credentials;
    return ESP_OK;
}

void airngin_runtime_get_status(airngin_runtime_status_t *out) { *out = mock_status; }
esp_err_t airngin_runtime_publish(const char *k, size_t kl, const char *v, size_t vl)
{
    mock_publish_calls++;
    memcpy(mock_last_key, k, kl); mock_last_key[kl] = 0;
    memcpy(mock_last_value, v, vl); mock_last_value[vl] = 0;
    return mock_publish_result;
}
esp_err_t airngin_runtime_request_provisioning(void) { mock_request_calls++; return ESP_OK; }
int mock_notify_calls; bool mock_notify_user; int mock_notify_channel; char mock_notify_code[80]; esp_err_t mock_notify_result = ESP_OK;
esp_err_t airngin_runtime_notify(bool to_user, int channel, const char *code, size_t code_len)
{ mock_notify_calls++; mock_notify_user = to_user; mock_notify_channel = channel; memcpy(mock_notify_code, code, code_len); mock_notify_code[code_len] = 0; return mock_notify_result; }
esp_err_t airngin_runtime_cancel_provisioning(void) { mock_cancel_calls++; return mock_cancel_result; }
esp_err_t airngin_runtime_start(void) { mock_start_calls++; return mock_start_result; }
void airngin_runtime_release_owner(void) { mock_release_calls++; }
bool airngin_runtime_in_owner_task(void) { return mock_in_owner; }
esp_err_t airngin_runtime_stop(void)
{
    if (mock_stop_hook) (void)mock_stop_hook();
    return mock_stop_results[mock_stop_calls < 8 ? mock_stop_calls++ : 7];
}
