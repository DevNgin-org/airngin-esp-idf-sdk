#pragma once
/* In-memory single-blob NVS with fault injection, shared by the profile tests. */
#include <string.h>
#include "nvs.h"
static unsigned char fake_blob[512]; static size_t fake_len; static int fake_present;
static int fake_fail_open, fake_fail_commit, fake_corrupt_on_commit, fake_commits, fake_opens_rw;
static unsigned char fake_pending[512]; static size_t fake_pending_len; static int fake_pending_set, fake_pending_erase;
static void fake_reset(void) { memset(fake_blob, 0, sizeof fake_blob); fake_len = 0; fake_present = 0; fake_fail_open = fake_fail_commit = fake_corrupt_on_commit = fake_commits = fake_opens_rw = 0; fake_pending_set = fake_pending_erase = 0; }
esp_err_t nvs_open(const char *ns, nvs_open_mode_t mode, nvs_handle_t *h) { (void)ns; if (fake_fail_open) return ESP_ERR_NVS_NOT_FOUND; if (mode == NVS_READONLY && !fake_present) return ESP_ERR_NVS_NOT_FOUND; if (mode == NVS_READWRITE) fake_opens_rw++; *h = 1; return ESP_OK; }
esp_err_t nvs_get_blob(nvs_handle_t h, const char *key, void *out, size_t *len) { (void)h; (void)key; if (!fake_present) return ESP_ERR_NVS_NOT_FOUND; size_t n = fake_len < *len ? fake_len : *len; memcpy(out, fake_blob, n); *len = fake_len; return ESP_OK; }
esp_err_t nvs_set_blob(nvs_handle_t h, const char *key, const void *data, size_t len) { (void)h; (void)key; memcpy(fake_pending, data, len); fake_pending_len = len; fake_pending_set = 1; fake_pending_erase = 0; return ESP_OK; }
esp_err_t nvs_erase_key(nvs_handle_t h, const char *key) { (void)h; (void)key; fake_pending_erase = 1; fake_pending_set = 0; return ESP_OK; }
esp_err_t nvs_commit(nvs_handle_t h) { (void)h; fake_commits++; if (fake_fail_commit) return ESP_FAIL;
    if (fake_pending_set) { memcpy(fake_blob, fake_pending, fake_pending_len); fake_len = fake_pending_len; fake_present = 1; if (fake_corrupt_on_commit) fake_blob[5] ^= 0x01; }
    if (fake_pending_erase) { fake_present = 0; fake_len = 0; } fake_pending_set = fake_pending_erase = 0; return ESP_OK; }
void nvs_close(nvs_handle_t h) { (void)h; }
