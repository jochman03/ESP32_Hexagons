#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"

#include "platform_board.h"

#include "app_config.h"
#include "app_hex.h"
#include "app_state.h"
#include "tasks_common.h"

#define STATE_SAVE_DELAY_MS 30000

static const char* TAG = "APP_STATE";

static TaskHandle_t app_state_task_handle = NULL;

static void app_state_task(void* arg);

void app_state_init(void) {
    BaseType_t ret = xTaskCreate(app_state_task, "app_state_task", APP_STATE_TASK_STACK_SIZE, NULL,
                                 APP_STATE_TASK_PRIORITY, &app_state_task_handle);
    if (ret != pdPASS) {
        ESP_LOGE(TAG, "Could not create app_state_task");
    }
}

void app_state_notify(void) {
    if (app_state_task_handle == NULL) {
        return;
    }

    xTaskNotifyGive(app_state_task_handle);
}

static void app_state_task(void* arg) {

    while (1) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);

        ESP_LOGI(TAG, "State changed, waiting before save");

        while (1) {
            if (ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(STATE_SAVE_DELAY_MS)) > 0) {
                ESP_LOGI(TAG, "State changed again, restarting save timer");
                continue;
            }

            ESP_LOGI(TAG, "Saving state to NVS");
            app_config_hex_t current_state;
            if (app_hex_state_get(&current_state)) {
                if (app_config_hex_save(&current_state)) {
                    ESP_LOGI(TAG, "State saved");

                    platform_board_status_led_set(true);
                    vTaskDelay(pdMS_TO_TICKS(100));
                    platform_board_status_led_set(false);

                } else {
                    ESP_LOGE(TAG, "State save failed");
                }
            }
            break;
        }
    }
}