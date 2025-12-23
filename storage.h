#ifndef STORAGE_H
#define STORAGE_H

#include <esp_log.h>
#include "esp_spiffs.h"
#include "esp_vfs.h"

static inline void init_spiffs() {
    esp_vfs_spiffs_conf_t conf = {
        .base_path = "/spiffs",
        .partition_label = "storage",
        .max_files = 5,
        .format_if_mount_failed = true
    };

    esp_err_t ret = esp_vfs_spiffs_register(&conf);
    if (ret != ESP_OK) {
        ESP_LOGE("STORAGE", "Error montando SPIFFS");
    }
}

#endif