#include <string.h>
#include <stdlib.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "tasks_common.h"
#include "esp_log.h"
#include "esp_timer.h"

#include "platform_led.h"

#include "app_config.h"
#include "app_state.h"
#include "app_hex.h"
#include "app_effects.h"

#define COLOR_UPDATE_STEP 10

static const char* tag = "APP_HEX";

static uint8_t target_colors[APP_HEX_COUNT * 3];
static uint8_t current_colors[APP_HEX_COUNT * 3];
static bool hex_enabled = true;

static SemaphoreHandle_t colors_mutex;

static void app_hex_task(void* arg);
static void app_hex_update(uint32_t delta_ms);
static void color_update(uint8_t current[3], const uint8_t target[3]);

void app_hex_init(void) {
    colors_mutex = xSemaphoreCreateMutex();
    if (colors_mutex == NULL) {
        ESP_LOGE(tag, "Could not create colors_mutex");
        return;
    }

    BaseType_t ret = xTaskCreate(app_hex_task, "HEX_TASK", APP_HEX_TASK_STACK_SIZE, NULL,
                                 APP_HEX_TASK_PRIORITY, NULL);

    if (ret != pdPASS) {
        ESP_LOGE(tag, "Could not create HEX_TASK");
    }
}

bool app_hex_colors_set(const uint8_t colors[APP_HEX_COUNT * 3U]) {
    if (colors == NULL) {
        return false;
    }
    if (colors_mutex == NULL) {
        return false;
    }
    if (xSemaphoreTake(colors_mutex, portMAX_DELAY) != pdTRUE) {
        return false;
    }

    bool changed = memcmp(target_colors, colors, sizeof(target_colors)) != 0;
    if (changed) {
        memcpy(target_colors, colors, sizeof(target_colors));
    }

    xSemaphoreGive(colors_mutex);

    if (changed) {
        app_state_notify();
    }
    return true;
}

bool app_hex_colors_get(uint8_t colors[APP_HEX_COUNT * 3U]) {
    if (colors == NULL) {
        return false;
    }
    if (colors_mutex == NULL) {
        return false;
    }
    if (xSemaphoreTake(colors_mutex, portMAX_DELAY) != pdTRUE) {
        return false;
    }

    memcpy(colors, target_colors, sizeof(target_colors));

    xSemaphoreGive(colors_mutex);

    return true;
}

bool app_hex_color_set(size_t index, const uint8_t color[3]) {
    if (index >= APP_HEX_COUNT || color == NULL) {
        return false;
    }
    if (colors_mutex == NULL) {
        return false;
    }
    if (xSemaphoreTake(colors_mutex, portMAX_DELAY) != pdTRUE) {
        return false;
    }

    uint8_t* current_color = &target_colors[index * 3U];
    bool changed = memcmp(current_color, color, 3U) != 0;
    if (changed) {
        memcpy(current_color, color, 3);
    }

    xSemaphoreGive(colors_mutex);

    if (changed) {
        app_state_notify();
    }
    return true;
}

bool app_hex_color_get(size_t index, uint8_t color[3]) {
    if (index >= APP_HEX_COUNT || color == NULL) {
        return false;
    }
    if (colors_mutex == NULL) {
        return false;
    }
    if (xSemaphoreTake(colors_mutex, portMAX_DELAY) != pdTRUE) {
        return false;
    }

    memcpy(color, &target_colors[index * 3U], 3U);
    xSemaphoreGive(colors_mutex);
    return true;
}

void app_hex_enabled_set(bool enabled) {
    if (colors_mutex == NULL) {
        return;
    }
    if (xSemaphoreTake(colors_mutex, portMAX_DELAY) != pdTRUE) {
        return;
    }

    bool changed = (hex_enabled != enabled);
    if (changed) {
        hex_enabled = enabled;
    }

    xSemaphoreGive(colors_mutex);

    if (changed) {
        app_state_notify();
    }
}

bool app_hex_enabled_get(void) {
    if (colors_mutex == NULL) {
        return false;
    }
    if (xSemaphoreTake(colors_mutex, portMAX_DELAY) != pdTRUE) {
        return false;
    }

    bool enabled = hex_enabled;
    xSemaphoreGive(colors_mutex);
    return enabled;
}

bool app_hex_state_get(app_config_hex_t* state) {
    if (state == NULL) {
        return false;
    }
    if (colors_mutex == NULL) {
        return false;
    }
    if (xSemaphoreTake(colors_mutex, portMAX_DELAY) != pdTRUE) {
        return false;
    }

    memcpy(state->colors, target_colors, sizeof(target_colors));
    state->enabled = hex_enabled;
    xSemaphoreGive(colors_mutex);

    state->mode = app_effects_mode_get();
    state->speed = app_effects_speed_get();
    state->version = CONFIG_VERSION;
    state->valid = true;
    return true;
}

bool app_hex_state_set(const app_config_hex_t* state) {
    if (state == NULL || !state->valid || state->version != CONFIG_VERSION) {
        return false;
    }
    if (state->mode < APP_EFFECTS_STATIC || state->mode > APP_EFFECTS_STARLIGHT) {
        return false;
    }
    if (colors_mutex == NULL) {
        return false;
    }
    if (xSemaphoreTake(colors_mutex, portMAX_DELAY) != pdTRUE) {
        return false;
    }
    memcpy(target_colors, state->colors, sizeof(state->colors));
    hex_enabled = state->enabled;
    xSemaphoreGive(colors_mutex);
    app_effects_mode_set(state->mode);
    app_effects_speed_set(state->speed);

    return true;
}

static void app_hex_task(void* arg) {
    TickType_t last_wake = xTaskGetTickCount();
    int64_t last_ms = esp_timer_get_time() / 1000;

    while (1) {
        int64_t now_ms = esp_timer_get_time() / 1000;
        uint32_t delta_ms = (uint32_t)(now_ms - last_ms);

        last_ms = now_ms;

        app_hex_update(delta_ms);

        vTaskDelayUntil(&last_wake, pdMS_TO_TICKS(20));
    }
}

static void app_hex_update(uint32_t delta_ms) {
    if (colors_mutex == NULL) {
        return;
    }
    if (xSemaphoreTake(colors_mutex, portMAX_DELAY) != pdTRUE) {
        return;
    }
    bool enabled = hex_enabled;
    uint8_t target[APP_HEX_COUNT * 3U] = {0};
    memcpy(target, target_colors, sizeof(target_colors));
    xSemaphoreGive(colors_mutex);

    uint8_t brightness[APP_HEX_COUNT] = {0};
    app_effects_update(delta_ms, brightness);

    for (size_t i = 0; i < APP_HEX_COUNT; ++i) {
        size_t offset = i * 3U;
        if (enabled) {
            for (size_t j = 0; j < 3; ++j) {
                target[offset + j] =
                    (uint8_t)(((uint32_t)target[offset + j] * (uint32_t)brightness[i]) /
                              APP_EFFECTS_MAX_BRIGHTNESS);
            }
        } else {
            for (size_t j = 0; j < 3; ++j) {
                target[offset + j] = 0;
            }
        }

        color_update(&current_colors[offset], &target[offset]);
        platform_led_set_pixel(i, current_colors[offset], current_colors[offset + 1U],
                               current_colors[offset + 2U]);
    }
    platform_led_refresh();
}

static void color_update(uint8_t current[3], const uint8_t target[3]) {
    for (uint8_t i = 0; i < 3; ++i) {
        int16_t diff = (int16_t)target[i] - (int16_t)current[i];
        if (diff > COLOR_UPDATE_STEP) {
            current[i] += COLOR_UPDATE_STEP;
        } else if (diff < -(int16_t)COLOR_UPDATE_STEP) {
            current[i] -= COLOR_UPDATE_STEP;
        } else {
            current[i] = target[i];
        }
    }
}
