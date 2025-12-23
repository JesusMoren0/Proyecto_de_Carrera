#include <stdio.h>
#include <string.h>
#include <esp_log.h>
#include <esp_http_client.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "rc522.h"
#include "driver/rc522_spi.h"
#include "rc522_picc.h"
#include "wifi_config.h"
#include "nvs_flash.h"
#include "leds.h"
#include "storage.h"
#include "validacion.h"

static const char *TAG = "RFID";

#define SERVER_URL "http://192.168.0.221/registro_entrada.php"

#define RC522_SPI_MISO     19
#define RC522_SPI_MOSI     23
#define RC522_SPI_SCLK     18
#define RC522_SPI_SDA      5
#define RC522_RST          (-1)

static rc522_driver_handle_t driver;
static rc522_handle_t scanner;

int enviar_acceso(uint64_t uid) {
    char post_data[64];
    snprintf(post_data, sizeof(post_data), "uid=%llu", uid);

    esp_http_client_config_t config = {
        .url = SERVER_URL,
        .method = HTTP_METHOD_POST,
        .timeout_ms = 5000,
    };

    esp_http_client_handle_t client = esp_http_client_init(&config);
    esp_http_client_set_header(client, "Content-Type", "application/x-www-form-urlencoded");
    esp_http_client_set_post_field(client, post_data, strlen(post_data));

    esp_err_t err = esp_http_client_open(client, strlen(post_data));
    if (err != ESP_OK) {
        esp_http_client_cleanup(client);
        return -1;
    }

    esp_http_client_write(client, post_data, strlen(post_data));
    int content_length = esp_http_client_fetch_headers(client);
    int status = esp_http_client_get_status_code(client);

    char response[64] = {0};
    if (content_length > 0 && content_length < sizeof(response)) {
        int read_len = esp_http_client_read(client, response, content_length);
        if (read_len > 0) {
            response[read_len] = '\0';
        }
    }

    esp_http_client_close(client);
    esp_http_client_cleanup(client);

    if (status == 200) {
        if (strncmp(response, "OK", 2) == 0) {
            return 1;
        } else if (strncmp(response, "FULL", 4) == 0) {
            ESP_LOGW(TAG, "Cupo lleno");
            return 0;
        } else {
            return 0;
        }
    }

    return -1;
}

static void on_picc_state_changed(void *arg, esp_event_base_t base, int32_t event_id, void *data) {
    rc522_picc_state_changed_event_t *event = (rc522_picc_state_changed_event_t *)data;
    rc522_picc_t *picc = event->picc;

    if (picc->state == RC522_PICC_STATE_ACTIVE) {
        uint64_t uid = 0;
        for (int i = 0; i < picc->uid.length; i++) {
            uid = (uid << 8) | picc->uid.value[i];
        }

        ESP_LOGI(TAG, "TAG: %llu", uid);

        led_amarillo();
        vTaskDelay(pdMS_TO_TICKS(200));

        bool permitido = false;
        int res = enviar_acceso(uid);

        if(res == 1) {
            permitido = true;
            ESP_LOGI(TAG, "Acceso permitido");
        }
        else if (res == 0) {
            permitido = false;
            ESP_LOGI(TAG, "Acceso denegado");
        }
        else {
            ESP_LOGW(TAG, "Modo offline");
            permitido = validar_offline(uid);
            if(permitido) {
                ESP_LOGI(TAG, "Acceso permitido");
            } else {
                ESP_LOGI(TAG, "Acceso denegado");
            }
        }

        if(permitido) {
            led_verde();
        } else {
            led_rojo();
        }
        
        vTaskDelay(pdMS_TO_TICKS(2000));
        leds_off();
    }
}

void actualizar_usuarios() {
    esp_http_client_config_t config = {
        .url = "http://192.168.0.221/usuarios_esp32.json",
        .timeout_ms = 10000,
        .method = HTTP_METHOD_GET,
    };

    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (!client) return;

    esp_err_t err = esp_http_client_open(client, 0);
    if (err != ESP_OK) {
        esp_http_client_cleanup(client);
        return;
    }

    int content_length = esp_http_client_fetch_headers(client);
    int status = esp_http_client_get_status_code(client);

    if (status != 200 || content_length <= 0 || content_length > 50000) {
        esp_http_client_close(client);
        esp_http_client_cleanup(client);
        return;
    }

    char *buffer = malloc(content_length + 1);
    if (!buffer) {
        esp_http_client_close(client);
        esp_http_client_cleanup(client);
        return;
    }

    int total_read = 0;
    while (total_read < content_length) {
        int read_len = esp_http_client_read(client, buffer + total_read, content_length - total_read);
        if (read_len <= 0) break;
        total_read += read_len;
    }
    buffer[total_read] = '\0';

    esp_http_client_close(client);
    esp_http_client_cleanup(client);

    if (total_read <= 0) {
        free(buffer);
        return;
    }

    cJSON *json = cJSON_Parse(buffer);
    if (!json) {
        free(buffer);
        return;
    }

    cJSON *usuarios = cJSON_GetObjectItem(json, "usuarios");
    if (!usuarios || !cJSON_IsArray(usuarios)) {
        cJSON_Delete(json);
        free(buffer);
        return;
    }

    int num_usuarios = cJSON_GetArraySize(usuarios);
    cJSON_Delete(json);

    FILE *f = fopen("/spiffs/usuarios.json", "w");
    if (!f) {
        free(buffer);
        return;
    }

    fwrite(buffer, 1, total_read, f);
    fclose(f);
    free(buffer);

    ESP_LOGI(TAG, "BD actualizada: %d usuarios", num_usuarios);
}

void heartbeat_task(void *pvParameters) {
    uint32_t contador = 0;
    
    while(1) {
        vTaskDelay(pdMS_TO_TICKS(15000));  // Cada 15 segundos
        contador++;

        char post_data[32];
        snprintf(post_data, sizeof(post_data), "device=entrada");

        esp_http_client_config_t config = {
            .url = "http://192.168.0.221/alertas.php",
            .method = HTTP_METHOD_POST,
            .timeout_ms = 3000,
        };

        esp_http_client_handle_t client = esp_http_client_init(&config);
        if (client) {
            esp_http_client_set_header(client, "Content-Type", "application/x-www-form-urlencoded");
            esp_http_client_set_post_field(client, post_data, strlen(post_data));
            esp_http_client_perform(client);
            esp_http_client_cleanup(client);
        }

        if(contador % 8 == 0) {
            actualizar_usuarios();
        }
    }
}

void app_main(void) {
    esp_log_level_set("esp-tls", ESP_LOG_NONE);
    esp_log_level_set("transport_base", ESP_LOG_NONE);
    esp_log_level_set("HTTP_CLIENT", ESP_LOG_NONE);
    esp_log_level_set("wifi", ESP_LOG_WARN);
    
    leds_init();
    led_amarillo();

    nvs_flash_init();
    init_spiffs();
    wifi_init_sta();
    
    vTaskDelay(pdMS_TO_TICKS(2000));
    actualizar_usuarios();
    leds_off();

    rc522_spi_config_t driver_config = {
        .host_id = SPI2_HOST,
        .bus_config = &(spi_bus_config_t){
            .miso_io_num = RC522_SPI_MISO,
            .mosi_io_num = RC522_SPI_MOSI,
            .sclk_io_num = RC522_SPI_SCLK,
        },
        .dev_config = {
            .spics_io_num = RC522_SPI_SDA,
        },
        .rst_io_num = RC522_RST,
    };

    rc522_spi_create(&driver_config, &driver);
    rc522_driver_install(driver);

    rc522_config_t scanner_config = {
        .driver = driver,
    };

    rc522_create(&scanner_config, &scanner);
    rc522_register_events(scanner, RC522_EVENT_PICC_STATE_CHANGED, on_picc_state_changed, NULL);
    rc522_start(scanner);

    xTaskCreate(heartbeat_task, "Heart Beat", 4096, NULL, 3, NULL);
}