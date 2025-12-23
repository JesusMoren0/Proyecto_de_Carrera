#include <stdio.h>
#include <string.h>
#include <esp_log.h>
#include <esp_http_client.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "driver/gpio.h"
#include "wifi_config.h"

static const char *TAG = "Control de registro salidas";
#define SERVER_URL "http://192.168.0.221/registro_salida.php"

#define WIEGAND_D0_GPIO   34
#define WIEGAND_D1_GPIO   32

#define READER_LED_GPIO   21

static volatile uint32_t wiegand_data = 0;
static volatile uint8_t wiegand_bit_count = 0;
static volatile uint32_t last_wiegand_time = 0;
static QueueHandle_t card_queue;

#define WIEGAND_TIMEOUT_MS  50
#define WIEGAND_26BIT       26

void reader_led_on() {
    gpio_set_level(READER_LED_GPIO, 1);
}

void reader_led_off() {
    gpio_set_level(READER_LED_GPIO, 0);
}

static void IRAM_ATTR wiegand_d0_isr_handler(void* arg) {
    uint32_t now = xTaskGetTickCountFromISR() * portTICK_PERIOD_MS;
    
    if (now - last_wiegand_time > WIEGAND_TIMEOUT_MS) {
        wiegand_bit_count = 0;
        wiegand_data = 0;
    }
    
    wiegand_data <<= 1;
    wiegand_bit_count++;
    last_wiegand_time = now;
}

static void IRAM_ATTR wiegand_d1_isr_handler(void* arg) {
    uint32_t now = xTaskGetTickCountFromISR() * portTICK_PERIOD_MS;
    
    if (now - last_wiegand_time > WIEGAND_TIMEOUT_MS) {
        wiegand_bit_count = 0;
        wiegand_data = 0;
    }
    
    wiegand_data <<= 1;
    wiegand_data |= 1;
    wiegand_bit_count++;
    last_wiegand_time = now;
}

void wiegand_init() {
    gpio_reset_pin(READER_LED_GPIO);
    gpio_set_direction(READER_LED_GPIO, GPIO_MODE_OUTPUT);
    gpio_set_level(READER_LED_GPIO, 0);
    
    vTaskDelay(pdMS_TO_TICKS(200));
    
    gpio_config_t d0_conf = {
        .pin_bit_mask = (1ULL << WIEGAND_D0_GPIO),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_NEGEDGE,
    };
    gpio_config(&d0_conf);
    
    gpio_config_t d1_conf = {
        .pin_bit_mask = (1ULL << WIEGAND_D1_GPIO),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_NEGEDGE,
    };
    gpio_config(&d1_conf);
    
    gpio_install_isr_service(0);
    gpio_isr_handler_add(WIEGAND_D0_GPIO, wiegand_d0_isr_handler, NULL);
    gpio_isr_handler_add(WIEGAND_D1_GPIO, wiegand_d1_isr_handler, NULL);
    
    card_queue = xQueueCreate(5, sizeof(uint32_t));
}

uint32_t extract_card_number(uint32_t raw_data) {
    uint32_t card_number = (raw_data >> 1) & 0xFFFFFF;
    return card_number;
}

void wiegand_monitor_task(void *pvParameters) {
    while (1) {
        uint32_t now = xTaskGetTickCount() * portTICK_PERIOD_MS;
        
        if (wiegand_bit_count > 0 && 
            (now - last_wiegand_time) > WIEGAND_TIMEOUT_MS) {
            
            if (wiegand_bit_count == WIEGAND_26BIT) {
                uint32_t card_number = extract_card_number(wiegand_data);
                ESP_LOGI(TAG, "UID TAG: %lu", card_number);
                xQueueSend(card_queue, &card_number, 0);
            }
            
            wiegand_bit_count = 0;
            wiegand_data = 0;
        }
        
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

bool registrar_salida(uint32_t card_number) {
    char post_data[64];
    snprintf(post_data, sizeof(post_data), "tarjeta=%lu", card_number);
    
    esp_http_client_config_t config = {
        .url = SERVER_URL,
        .method = HTTP_METHOD_POST,
        .timeout_ms = 10000,
        .buffer_size = 512,
        .buffer_size_tx = 512,
    };

    esp_http_client_handle_t client = esp_http_client_init(&config);
    
    if (client == NULL) {
        ESP_LOGE(TAG, "Error de conexion con servidor");
        return false;
    }
    
    esp_http_client_set_header(client, "Content-Type", "application/x-www-form-urlencoded");
    esp_http_client_set_post_field(client, post_data, strlen(post_data));
    
    esp_err_t err = esp_http_client_open(client, strlen(post_data));
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Error al abrir conexion");
        esp_http_client_cleanup(client);
        return false;
    }
    
    // Escribir los datos POST
    int wlen = esp_http_client_write(client, post_data, strlen(post_data));
    if (wlen < 0) {
        ESP_LOGE(TAG, "Error al enviar datos");
        esp_http_client_cleanup(client);
        return false;
    }
    
    int content_length = esp_http_client_fetch_headers(client);
    int status = esp_http_client_get_status_code(client);
    
    char response[128] = {0};
    int total_read = 0;
    
    if (content_length > 0) {
        int read_len = esp_http_client_read(client, response, sizeof(response) - 1);
        if (read_len > 0) {
            response[read_len] = '\0';
            total_read = read_len;
        }
    }
    
    esp_http_client_close(client);
    esp_http_client_cleanup(client);
    
    bool success = false;
    if (status == 200) {
        if (strncmp(response, "OK", 2) == 0) {
            success = true;
            ESP_LOGI(TAG, "Salida registrada correctamente");
        } else if (strncmp(response, "VACIO", 5) == 0) {
            ESP_LOGW(TAG, "Error: Salida no registrada (Cupo en 0)");
        } else if (strncmp(response, "ERROR_INSERT", 12) == 0) {
            ESP_LOGE(TAG, "Error: No se pudo registrar en base de datos");
        } else if (strncmp(response, "ERROR", 5) == 0) {
            ESP_LOGE(TAG, "Error: Salida no registrada (Sin registro de entrada)");
        } else if (strncmp(response, "ERROR_DB", 8) == 0) {
            ESP_LOGE(TAG, "Error de base de datos");
        } else if (strncmp(response, "ERROR_PARAMS", 12) == 0) {
            ESP_LOGE(TAG, "Error de parametros");
        } else if (strlen(response) == 0) {
            ESP_LOGW(TAG, "Respuesta vacia del servidor");
        } else {
            ESP_LOGW(TAG, "Respuesta desconocida: '%s'", response);
        }
    } else {
        ESP_LOGE(TAG, "Error HTTP Status: %d", status);
    }
    
    return success;
}

void card_processing_task(void *pvParameters) {
    uint32_t card_number;
    
    while (1) {
        if (xQueueReceive(card_queue, &card_number, portMAX_DELAY)) {
            reader_led_on();
            
            registrar_salida(card_number);
            
            vTaskDelay(pdMS_TO_TICKS(2000));
            reader_led_off();
        }
    }
}

void heartbeat_task(void *pvParameters) {
    while (1) {
        vTaskDelay(pdMS_TO_TICKS(30000));

        char post_data[32];
        snprintf(post_data, sizeof(post_data), "device=salida");

        esp_http_client_config_t config = {
            .url = "http://192.168.0.221/alertas.php",
            .method = HTTP_METHOD_POST,
            .timeout_ms = 3000,
        };

        esp_http_client_handle_t client = esp_http_client_init(&config);
        esp_http_client_set_header(client, "Content-Type", "application/x-www-form-urlencoded");
        esp_http_client_set_post_field(client, post_data, strlen(post_data));
        esp_http_client_perform(client);
        esp_http_client_cleanup(client);
    }
}

void app_main(void) {
    
    nvs_flash_init();
    wifi_init_sta();
    ESP_LOGI(TAG, "WiFi conectado");
    
    wiegand_init();
    
    xTaskCreate(wiegand_monitor_task, "wiegand_monitor", 2048, NULL, 5, NULL);
    xTaskCreate(card_processing_task, "card_processing", 4096, NULL, 5, NULL);
    xTaskCreate(heartbeat_task, "heartbeat", 2048, NULL, 3, NULL);
}