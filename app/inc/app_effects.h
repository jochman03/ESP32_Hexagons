/*
 *  app_effects.h
 *
 *  Created on: 06 Nov 2026
 *  Author: jochman03
 */

#ifndef APP_EFFECTS_H
#define APP_EFFECTS_H

#include <stdint.h>
#include <stdbool.h>
#include "app_hex.h"

#define APP_EFFECTS_MAX_BRIGHTNESS 255

typedef enum app_effects_mode_t {
    APP_EFFECTS_STATIC,
    APP_EFFECTS_FADE,
    APP_EFFECTS_STARLIGHT,
} app_effects_mode_t;

void app_effects_init(void);

void app_effects_update(uint32_t delta_ms, uint8_t brightness[APP_HEX_COUNT]);

void app_effects_mode_set(app_effects_mode_t mode);
app_effects_mode_t app_effects_mode_get(void);

void app_effects_speed_set(uint8_t speed);
uint8_t app_effects_speed_get(void);

#endif // APP_EFFECTS_H
