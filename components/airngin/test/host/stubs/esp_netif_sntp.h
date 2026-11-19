#pragma once
#include <stdbool.h>
#include <sys/time.h>
#include "esp_err.h"
/* Host stub: the managed clock's time ACQUISITION API. Calls are counted by the tests. */
typedef struct { bool wait_for_sync; void (*sync_cb)(struct timeval *); } esp_sntp_config_t;
#define ESP_NETIF_SNTP_DEFAULT_CONFIG(server) { .wait_for_sync = true, .sync_cb = 0 }
esp_err_t esp_netif_sntp_init(const esp_sntp_config_t *config);
void esp_netif_sntp_deinit(void);
