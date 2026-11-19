#pragma once
/* In-memory multi-key NVS with one pending transaction and fault injection (profile + AES key tests). */
#include <string.h>
#include "nvs.h"
#define FK_MAX 4
typedef struct { char key[16]; unsigned char data[512]; size_t len; int present; } fk_entry;
static fk_entry fk_store[FK_MAX], fk_pend[FK_MAX]; static int fk_pend_dirty[FK_MAX], fk_pend_erase[FK_MAX];
static int fk_fail_commit, fk_corrupt_profile, fk_commits;
static void fk_reset(void) { memset(fk_store, 0, sizeof fk_store); memset(fk_pend, 0, sizeof fk_pend); memset(fk_pend_dirty, 0, sizeof fk_pend_dirty); memset(fk_pend_erase, 0, sizeof fk_pend_erase); fk_fail_commit = fk_corrupt_profile = fk_commits = 0; }
static int fk_find(const char *k) { for (int i = 0; i < FK_MAX; i++) if (fk_store[i].key[0] && !strcmp(fk_store[i].key, k)) return i; return -1; }
static int fk_slot(const char *k) { int i = fk_find(k); if (i >= 0) return i; for (i = 0; i < FK_MAX; i++) if (!fk_store[i].key[0]) { strcpy(fk_store[i].key, k); strcpy(fk_pend[i].key, k); return i; } return -1; }
esp_err_t nvs_open(const char *ns, nvs_open_mode_t mode, nvs_handle_t *h) { (void)ns; if (mode == NVS_READONLY && fk_find("profile") < 0) return ESP_ERR_NVS_NOT_FOUND; *h = 1; return ESP_OK; }
esp_err_t nvs_get_blob(nvs_handle_t h, const char *key, void *out, size_t *len) { (void)h; int i = fk_find(key); if (i < 0 || !fk_store[i].present) return ESP_ERR_NVS_NOT_FOUND; size_t n = fk_store[i].len < *len ? fk_store[i].len : *len; memcpy(out, fk_store[i].data, n); *len = fk_store[i].len; return ESP_OK; }
esp_err_t nvs_set_blob(nvs_handle_t h, const char *key, const void *data, size_t len) { (void)h; int i = fk_slot(key); if (i < 0) return ESP_FAIL; memcpy(fk_pend[i].data, data, len); fk_pend[i].len = len; fk_pend_dirty[i] = 1; fk_pend_erase[i] = 0; return ESP_OK; }
esp_err_t nvs_erase_key(nvs_handle_t h, const char *key) { (void)h; int i = fk_find(key); if (i < 0 || !fk_store[i].present) return ESP_ERR_NVS_NOT_FOUND; fk_pend_erase[i] = 1; fk_pend_dirty[i] = 0; return ESP_OK; }
esp_err_t nvs_commit(nvs_handle_t h) { (void)h; fk_commits++; if (fk_fail_commit) return ESP_FAIL;
    for (int i = 0; i < FK_MAX; i++) {
        if (fk_pend_dirty[i]) { memcpy(fk_store[i].data, fk_pend[i].data, fk_pend[i].len); fk_store[i].len = fk_pend[i].len; fk_store[i].present = 1; if (fk_corrupt_profile && !strcmp(fk_store[i].key, "profile")) fk_store[i].data[5] ^= 1; }
        if (fk_pend_erase[i]) { fk_store[i].present = 0; fk_store[i].len = 0; }
        fk_pend_dirty[i] = fk_pend_erase[i] = 0; }
    return ESP_OK; }
void nvs_close(nvs_handle_t h) { (void)h; }
