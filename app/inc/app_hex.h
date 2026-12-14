/*
 *  app_effects.h
 *
 *  Created on: 05 Nov 2026
 *  Author: jochman03
 */

#ifndef APP_HEX_H
#define APP_HEX_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

#include "app_config.h"

#define APP_HEX_COUNT 15

void app_hex_init(void);

bool app_hex_colors_set(const uint8_t colors[APP_HEX_COUNT * 3U]);
bool app_hex_colors_get(uint8_t colors[APP_HEX_COUNT * 3U]);

bool app_hex_color_set(size_t index, const uint8_t color[3]);
bool app_hex_color_get(size_t index, uint8_t color[3]);

void app_hex_enabled_set(bool enabled);
bool app_hex_enabled_get(void);

bool app_hex_state_get(app_config_hex_t* state);
bool app_hex_state_set(const app_config_hex_t* state);

#endif // APP_HEX_H
