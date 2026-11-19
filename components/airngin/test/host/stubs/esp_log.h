#pragma once
#include <stdio.h>
extern unsigned host_warn_count;
#define ESP_LOGE(tag, fmt, ...) do { (void)(tag); host_warn_count++; fprintf(stderr, "E " fmt "\n", ##__VA_ARGS__); } while (0)
#define ESP_LOGW(tag, fmt, ...) do { (void)(tag); host_warn_count++; fprintf(stderr, "W " fmt "\n", ##__VA_ARGS__); } while (0)
#define ESP_LOGI(tag, fmt, ...) do { (void)(tag); if (0) fprintf(stderr, fmt "\n", ##__VA_ARGS__); } while (0)
