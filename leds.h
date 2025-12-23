#ifndef LEDS_H
#define LEDS_H

#include "driver/gpio.h"

#define LED_VERDE_GPIO     27
#define LED_AMARILLO_GPIO  26
#define LED_ROJO_GPIO      25

static inline void leds_init() {
    gpio_reset_pin(LED_VERDE_GPIO);
    gpio_reset_pin(LED_AMARILLO_GPIO);
    gpio_reset_pin(LED_ROJO_GPIO);

    gpio_set_direction(LED_VERDE_GPIO, GPIO_MODE_OUTPUT);
    gpio_set_direction(LED_AMARILLO_GPIO, GPIO_MODE_OUTPUT);
    gpio_set_direction(LED_ROJO_GPIO, GPIO_MODE_OUTPUT);

    gpio_set_level(LED_VERDE_GPIO, 0);
    gpio_set_level(LED_AMARILLO_GPIO, 0);
    gpio_set_level(LED_ROJO_GPIO, 0);
}

static inline void led_verde() {
    gpio_set_level(LED_VERDE_GPIO, 1);
    gpio_set_level(LED_AMARILLO_GPIO, 0);
    gpio_set_level(LED_ROJO_GPIO, 0);
}

static inline void led_rojo() {
    gpio_set_level(LED_VERDE_GPIO, 0);
    gpio_set_level(LED_AMARILLO_GPIO, 0);
    gpio_set_level(LED_ROJO_GPIO, 1);
}

static inline void led_amarillo() {
    gpio_set_level(LED_VERDE_GPIO, 0);
    gpio_set_level(LED_AMARILLO_GPIO, 1);
    gpio_set_level(LED_ROJO_GPIO, 0);
}

static inline void leds_off() {
    gpio_set_level(LED_VERDE_GPIO, 0);
    gpio_set_level(LED_AMARILLO_GPIO, 0);
    gpio_set_level(LED_ROJO_GPIO, 0);
}

#endif