#pragma once
/* Scriptable stand-in for the ESP-IDF runtime (provision) module, used to test the
 * real lifecycle code in airngin.c on a host. */
#include "airngin_internal.h"
extern esp_err_t mock_start_result;
extern esp_err_t mock_stop_results[8];   /* consumed one per airngin_runtime_stop() call */
extern int mock_stop_calls, mock_start_calls, mock_release_calls;
extern bool mock_in_owner;
extern int (*mock_stop_hook)(void);      /* optional: runs inside airngin_runtime_stop() */
extern airngin_runtime_status_t mock_status;
extern esp_err_t mock_publish_result;
extern int mock_publish_calls, mock_request_calls, mock_cancel_calls;
extern esp_err_t mock_cancel_result;
extern char mock_last_key[80], mock_last_value[600];
extern int mock_notify_calls; extern bool mock_notify_user; extern int mock_notify_channel; extern char mock_notify_code[80]; extern esp_err_t mock_notify_result;
void mock_reset(void);
void mock_set_effective_cloud_credentials(const char *project, const char *username, const char *password);
