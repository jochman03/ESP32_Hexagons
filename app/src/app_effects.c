#include <stdint.h>
#include <stddef.h>
#include <stdatomic.h>

#include "esp_random.h"

#include "app_effects.h"
#include "app_state.h"

#define FADE_HALF_CYCLE_MS 3000U

#define STARLIGHT_START_MIN      (100U * 100U)
#define STARLIGHT_START_MAX      (600U * 100U)
#define STARLIGHT_DURATION_MIN   (300U * 100U)
#define STARLIGHT_DURATION_MAX   (1500U * 100U)
#define STARLIGHT_MIN_BRIGHTNESS 150
#define STARLIGHT_MAX_BRIGHTNESS 255

typedef enum starlight_phase_t {
    STARLIGHT_INACTIVE,
    STARLIGHT_FADE_IN,
    STARLIGHT_HOLD,
    STARLIGHT_FADE_OUT,
} starlight_phase_t;

typedef struct starlight_hex_t {
    starlight_phase_t phase;
    uint32_t elapsed;
    uint32_t fade_in_duration;
    uint32_t hold_duration;
    uint32_t fade_out_duration;
    uint8_t max_brightness;
} starlight_hex_t;

static starlight_hex_t starlight_hexes[APP_HEX_COUNT];

static atomic_int effects_mode = APP_EFFECTS_STATIC;
static atomic_uchar effects_speed = 100;

static uint32_t fade_time_elapsed;
static const uint32_t fade_half_cycle_duration = FADE_HALF_CYCLE_MS * 100U;
static const uint32_t fade_cycle_duration = FADE_HALF_CYCLE_MS * 200U;

static uint32_t starlight_start_elapsed;
static uint32_t starlight_next_start;

static void effects_static_update(uint8_t brightness[]);
static void effects_starlight_update(uint32_t delta_ms, uint8_t brightness[]);
static void effects_fade_update(uint32_t delta_ms, uint8_t brightness[]);

static void effects_starlight_reset(void);
static uint32_t random_range(uint32_t min, uint32_t max);

void app_effects_init(void) {}

void app_effects_update(uint32_t delta_ms, uint8_t brightness[APP_HEX_COUNT]) {
    static app_effects_mode_t active_mode = APP_EFFECTS_STATIC;
    app_effects_mode_t mode = atomic_load(&effects_mode);

    if (mode != active_mode) {
        switch (mode) {
            case APP_EFFECTS_FADE: {
                fade_time_elapsed = 0;
                break;
            }
            case APP_EFFECTS_STARLIGHT: {
                effects_starlight_reset();
                break;
            }
            default:
                break;
        }
        active_mode = mode;
    }

    switch (mode) {
        case APP_EFFECTS_STATIC: {
            effects_static_update(brightness);
            break;
        }
        case APP_EFFECTS_STARLIGHT: {
            effects_starlight_update(delta_ms, brightness);
            break;
        }
        case APP_EFFECTS_FADE: {
            effects_fade_update(delta_ms, brightness);
            break;
        }
        default:
            break;
    }
}

void app_effects_mode_set(app_effects_mode_t mode) {
    if (mode < APP_EFFECTS_STATIC || mode > APP_EFFECTS_STARLIGHT) {
        return;
    }

    int previous_mode = atomic_exchange(&effects_mode, (int)mode);
    if (previous_mode != (int)mode) {
        app_state_notify();
    }
}

app_effects_mode_t app_effects_mode_get(void) {
    return (app_effects_mode_t)atomic_load(&effects_mode);
}

void app_effects_speed_set(uint8_t speed) {
    int previous_speed = atomic_exchange(&effects_speed, speed);
    if (previous_speed != speed) {
        app_state_notify();
    }
}

uint8_t app_effects_speed_get(void) {
    return (uint8_t)atomic_load(&effects_speed);
}

static void effects_static_update(uint8_t brightness[]) {
    for (size_t i = 0U; i < APP_HEX_COUNT; ++i) {
        brightness[i] = APP_EFFECTS_MAX_BRIGHTNESS;
    }
}
static void effects_starlight_update(uint32_t delta_ms, uint8_t brightness[]) {
    uint32_t time_elapsed = (uint32_t)((uint64_t)delta_ms * atomic_load(&effects_speed));
    starlight_start_elapsed += time_elapsed;

    if (starlight_start_elapsed >= starlight_next_start) {
        size_t random_hex_id = random_range(0, APP_HEX_COUNT - 1);
        if (starlight_hexes[random_hex_id].phase == STARLIGHT_INACTIVE) {
            starlight_hexes[random_hex_id].fade_in_duration =
                random_range(STARLIGHT_DURATION_MIN, STARLIGHT_DURATION_MAX);
            starlight_hexes[random_hex_id].fade_out_duration =
                random_range(STARLIGHT_DURATION_MIN, STARLIGHT_DURATION_MAX);
            starlight_hexes[random_hex_id].hold_duration =
                random_range(STARLIGHT_DURATION_MIN, STARLIGHT_DURATION_MAX);
            starlight_hexes[random_hex_id].elapsed = 0;
            starlight_hexes[random_hex_id].max_brightness =
                random_range(STARLIGHT_MIN_BRIGHTNESS, STARLIGHT_MAX_BRIGHTNESS);
            starlight_hexes[random_hex_id].phase = STARLIGHT_FADE_IN;
        }
        starlight_start_elapsed = 0;
        starlight_next_start = random_range(STARLIGHT_START_MIN, STARLIGHT_START_MAX);
    }

    for (size_t i = 0U; i < APP_HEX_COUNT; ++i) {
        switch (starlight_hexes[i].phase) {
            case STARLIGHT_FADE_IN: {
                starlight_hexes[i].elapsed += time_elapsed;

                uint32_t phase_elapsed = starlight_hexes[i].elapsed;
                uint32_t phase_duration = starlight_hexes[i].fade_in_duration;
                if (phase_elapsed >= phase_duration) {
                    phase_elapsed = phase_duration;
                    starlight_hexes[i].elapsed = 0;
                    starlight_hexes[i].phase = STARLIGHT_HOLD;
                }

                uint32_t level =
                    ((uint64_t)phase_elapsed * starlight_hexes[i].max_brightness) / phase_duration;

                brightness[i] = level;
                break;
            }
            case STARLIGHT_HOLD: {
                starlight_hexes[i].elapsed += time_elapsed;

                if (starlight_hexes[i].elapsed >= starlight_hexes[i].hold_duration) {
                    starlight_hexes[i].elapsed = 0;
                    starlight_hexes[i].phase = STARLIGHT_FADE_OUT;
                }

                brightness[i] = starlight_hexes[i].max_brightness;
                break;
            }
            case STARLIGHT_FADE_OUT: {
                starlight_hexes[i].elapsed += time_elapsed;

                uint32_t phase_elapsed = starlight_hexes[i].elapsed;
                uint32_t phase_duration = starlight_hexes[i].fade_out_duration;
                if (phase_elapsed >= phase_duration) {
                    phase_elapsed = phase_duration;
                    starlight_hexes[i].elapsed = 0;
                    starlight_hexes[i].phase = STARLIGHT_INACTIVE;
                }

                uint32_t level = ((uint64_t)(phase_duration - phase_elapsed) *
                                  starlight_hexes[i].max_brightness) /
                                 phase_duration;

                brightness[i] = level;
                break;
            }
            default: {
                brightness[i] = 0;
                break;
            }
        }
    }
}
static void effects_fade_update(uint32_t delta_ms, uint8_t brightness[]) {
    fade_time_elapsed = (fade_time_elapsed + (uint64_t)delta_ms * atomic_load(&effects_speed)) %
                        fade_cycle_duration;

    bool fading_out = fade_time_elapsed >= fade_half_cycle_duration;
    uint32_t half_time =
        fading_out ? fade_time_elapsed - fade_half_cycle_duration : fade_time_elapsed;
    uint32_t position = ((uint64_t)half_time * APP_HEX_COUNT * 255U) / fade_half_cycle_duration;

    for (size_t i = 0U; i < APP_HEX_COUNT; ++i) {
        int32_t level = (int32_t)position - (int32_t)(i * 255U);
        if (level < 0) {
            level = 0;
        } else if (level > 255) {
            level = 255;
        }

        brightness[i] = fading_out ? (uint8_t)(255 - level) : (uint8_t)level;
    }
}

static void effects_starlight_reset(void) {
    for (size_t i = 0; i < APP_HEX_COUNT; ++i) {
        starlight_hexes[i] = (starlight_hex_t){.phase = STARLIGHT_INACTIVE};
    }
    starlight_start_elapsed = 0;
    starlight_next_start = random_range(STARLIGHT_START_MIN, STARLIGHT_START_MAX);
}

static uint32_t random_range(uint32_t min, uint32_t max) {
    return min + esp_random() % (max - min + 1U);
}
