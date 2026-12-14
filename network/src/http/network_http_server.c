#include "esp_err.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "http_parser.h"
#include "sys/param.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"

#include "freertos/idf_additions.h"
#include "portmacro.h"
#include "cJSON.h"
#include "esp_wifi.h"
#include "esp_netif.h"

#include "tasks_common.h"

#include "network_wifi.h"
#include "network_ota.h"
#include "network_self_test.h"
#include "network_http_server.h"

#include "network_http_led.h"
#include "network_http_wifi.h"
#include "network_http_maintenance.h"

#include "app_hex.h"
#include "app_effects.h"
#include "app_config.h"

// Tag used for ESP serial messages
static const char TAG[] = "HTTP_SERVER";

// Firmware update status
static int g_fw_update_status = OTA_UPDATE_PENDING;

// HTTP server task handle
static httpd_handle_t http_server_handle = NULL;

// HTTP server monitor task handle
static TaskHandle_t task_http_server_monitor = NULL;

// Queue handle used to manipulate the main queue of events
static QueueHandle_t http_server_monitor_queue_handle;

/*
    ESP32 timer configuration passed to esp_timer_create
*/
const esp_timer_create_args_t fw_update_reset_args = {.callback =
                                                          &http_server_fw_update_reset_callback,
                                                      .arg = NULL,
                                                      .dispatch_method = ESP_TIMER_TASK,
                                                      .name = "fw_update_reset"};
esp_timer_handle_t fw_update_reset;

// Embedded files
extern const uint8_t index_html_start[] asm("_binary_index_html_start");
extern const uint8_t index_html_end[] asm("_binary_index_html_end");
extern const uint8_t script_js_start[] asm("_binary_script_js_start");
extern const uint8_t script_js_end[] asm("_binary_script_js_end");
extern const uint8_t style_css_start[] asm("_binary_style_css_start");
extern const uint8_t style_css_end[] asm("_binary_style_css_end");
extern const uint8_t favicon_png_start[] asm("_binary_favicon_png_start");
extern const uint8_t favicon_png_end[] asm("_binary_favicon_png_end");
extern const uint8_t config_html_start[] asm("_binary_config_html_start");
extern const uint8_t config_html_end[] asm("_binary_config_html_end");
extern const uint8_t config_script_js_start[] asm("_binary_config_script_js_start");
extern const uint8_t config_script_js_end[] asm("_binary_config_script_js_end");
/*
    Checks the g_fw_update_status and creates the fw_update_reset timer if the
   g_fw_update_status is true
*/
static void http_server_fw_update_reset_timer(void) {
    if (g_fw_update_status == OTA_UPDATE_SUCCESSFUL) {
        ESP_LOGI(TAG, "http_server_fw_update_reset_timer: fw updated successful starting FW update "
                      "reset timer");

        // Give the web page a chance to receive an acknowledge back and initialize the timer
        ESP_ERROR_CHECK(esp_timer_create(&fw_update_reset_args, &fw_update_reset));
        ESP_ERROR_CHECK(esp_timer_start_once(fw_update_reset, 8000000));
    } else {
        ESP_LOGI(TAG, "http_server_fw_update_reset_timer: FW update unsuccessful");
    }
}

/*
    HTTP server monitor task used to track events of the HTTP server
    @param pvParameters parameter which can be passed to the task
*/
static void http_server_monitor(void* parameter) {
    http_server_queue_message_t msg;
    while (1) {
        if (xQueueReceive(http_server_monitor_queue_handle, &msg, portMAX_DELAY)) {
            switch (msg.msgID) {
                case HTTP_MSG_WIFI_CONNECT_INIT:
                    ESP_LOGI(TAG, "HTTP_MSG_WIFI_CONNECT_INIT");
                    break;
                case HTTP_MSG_WIFI_CONNECT_SUCCESS:
                    ESP_LOGI(TAG, "HTTP_MSG_WIFI_CONNECT_SUCCESS");
                    break;
                case HTTP_MSG_WIFI_FAIL:
                    ESP_LOGI(TAG, "HTTP_MSG_WIFI_FAIL");
                    break;
                case HTTP_MSG_OTA_UPDATE_SUCCESSFUL:
                    ESP_LOGI(TAG, "HTTP_MSG_OTA_UPDATE_SUCCESSFUL");
                    g_fw_update_status = OTA_UPDATE_SUCCESSFUL;
                    http_server_fw_update_reset_timer();
                    break;
                case HTTP_MSG_OTA_UPDATE_FAILED:
                    ESP_LOGI(TAG, "HTTP_MSG_OTA_UPDATE_FAILED");
                    g_fw_update_status = OTA_UPDATE_FAILED;
                    break;
                default:
                    ESP_LOGI(TAG, "Unidentified message");
                    break;
            }
        }
    }
}

/*
    Sends the index.html page
    @param req HTTP request for which the uri needs to be handled
    @return ESP_OK
*/
static esp_err_t http_server_index_html_handler(httpd_req_t* req) {
    ESP_LOGI(TAG, "index.html requested");
    httpd_resp_set_type(req, "text/html");
    httpd_resp_send(req, (const char*)index_html_start, index_html_end - index_html_start);

    return ESP_OK;
}

/*
    Sends the config.html page
    @param req HTTP request for which the uri needs to be handled
    @return ESP_OK
*/
static esp_err_t http_server_config_html_handler(httpd_req_t* req) {
    ESP_LOGI(TAG, "config.html requested");
    httpd_resp_set_type(req, "text/html");
    httpd_resp_send(req, (const char*)config_html_start, config_html_end - config_html_start);

    return ESP_OK;
}

/*
    style css get handler is requested when sccessing the web page
    @param req HTTP request for which the uri needs to be handled
    @return ESP_OK
*/
static esp_err_t http_server_style_css_handler(httpd_req_t* req) {
    ESP_LOGI(TAG, "style.css requested");
    httpd_resp_set_type(req, "text/css");
    httpd_resp_send(req, (const char*)style_css_start, style_css_end - style_css_start);

    return ESP_OK;
}

/*
    script js get handler is requested when sccessing the web page
    @param req HTTP request for which the uri needs to be handled
    @return ESP_OK
*/
static esp_err_t http_server_script_js_handler(httpd_req_t* req) {
    ESP_LOGI(TAG, "script.js requested");
    httpd_resp_set_type(req, "application/javascript");
    httpd_resp_send(req, (const char*)script_js_start, script_js_end - script_js_start);

    return ESP_OK;
}

/*
    config script js get handler is requested when sccessing the web page
    @param req HTTP request for which the uri needs to be handled
    @return ESP_OK
*/
static esp_err_t http_server_config_script_js_handler(httpd_req_t* req) {
    ESP_LOGI(TAG, "config_script.js requested");
    httpd_resp_set_type(req, "application/javascript");
    httpd_resp_send(req, (const char*)config_script_js_start,
                    config_script_js_end - config_script_js_start);

    return ESP_OK;
}

/*
    favicon png get handler is requested when sccessing the web page
    @param req HTTP request for which the uri needs to be handled
    @return ESP_OK
*/
static esp_err_t http_server_favicon_png_handler(httpd_req_t* req) {
    ESP_LOGI(TAG, "favicon png requested");
    httpd_resp_set_type(req, "image/png");
    httpd_resp_send(req, (const char*)favicon_png_start, favicon_png_end - favicon_png_start);

    return ESP_OK;
}

/*
    Receiver the .bin file via the webpage and handles the firmware update
    @param req HTTP request for which the uri needs to be handled.
    @return ESP_OK, otherwise ESP_FAIL if timeout occurs and the update cannot be started.
*/
esp_err_t http_server_OTA_update_handler(httpd_req_t* req) {
    esp_ota_handle_t ota_handle = 0;
    char ota_buff[1024];

    int content_length = req->content_len;
    int content_received = 0;

    bool flash_successful = false;

    const esp_partition_t* update_partition = esp_ota_get_next_update_partition(NULL);

    if (update_partition == NULL) {
        ESP_LOGE(TAG, "OTA: No update partition found");
        http_server_monitor_send_message(HTTP_MSG_OTA_UPDATE_FAILED);
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "No OTA partition");
        return ESP_FAIL;
    }

    if (content_length <= 0) {
        ESP_LOGE(TAG, "OTA: Empty firmware file");
        http_server_monitor_send_message(HTTP_MSG_OTA_UPDATE_FAILED);
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Empty firmware file");
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "OTA: Starting update, size: %d bytes", content_length);
    ESP_LOGI(TAG, "OTA: Writing to partition subtype %d at offset 0x%x", update_partition->subtype,
             update_partition->address);

    esp_err_t err = esp_ota_begin(update_partition, content_length, &ota_handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "OTA: esp_ota_begin failed: %s", esp_err_to_name(err));
        http_server_monitor_send_message(HTTP_MSG_OTA_UPDATE_FAILED);
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "OTA begin failed");
        return ESP_FAIL;
    }

    while (content_received < content_length) {
        int remaining = content_length - content_received;
        int recv_len = httpd_req_recv(req, ota_buff, MIN(remaining, sizeof(ota_buff)));

        if (recv_len == HTTPD_SOCK_ERR_TIMEOUT) {
            ESP_LOGW(TAG, "OTA: Socket timeout, retrying");
            continue;
        }

        if (recv_len <= 0) {
            ESP_LOGE(TAG, "OTA: Receive failed: %d", recv_len);
            esp_ota_abort(ota_handle);
            http_server_monitor_send_message(HTTP_MSG_OTA_UPDATE_FAILED);
            httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "OTA receive failed");
            return ESP_FAIL;
        }

        err = esp_ota_write(ota_handle, ota_buff, recv_len);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "OTA: esp_ota_write failed: %s", esp_err_to_name(err));
            esp_ota_abort(ota_handle);
            http_server_monitor_send_message(HTTP_MSG_OTA_UPDATE_FAILED);
            httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "OTA write failed");
            return ESP_FAIL;
        }

        content_received += recv_len;

        ESP_LOGI(TAG, "OTA: Received %d / %d bytes", content_received, content_length);
    }

    err = esp_ota_end(ota_handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "OTA: esp_ota_end failed: %s", esp_err_to_name(err));
        http_server_monitor_send_message(HTTP_MSG_OTA_UPDATE_FAILED);
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "OTA end failed");
        return ESP_FAIL;
    }

    err = esp_ota_set_boot_partition(update_partition);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "OTA: esp_ota_set_boot_partition failed: %s", esp_err_to_name(err));
        http_server_monitor_send_message(HTTP_MSG_OTA_UPDATE_FAILED);
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "OTA boot partition failed");
        return ESP_FAIL;
    }

    const esp_partition_t* boot_partition = esp_ota_get_boot_partition();

    ESP_LOGI(TAG, "OTA: Next boot partition subtype %d at offset 0x%x", boot_partition->subtype,
             boot_partition->address);

    flash_successful = true;

    if (flash_successful) {
        http_server_monitor_send_message(HTTP_MSG_OTA_UPDATE_SUCCESSFUL);
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, "{\"status\":\"ok\"}");
    } else {
        http_server_monitor_send_message(HTTP_MSG_OTA_UPDATE_FAILED);
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "OTA failed");
        return ESP_FAIL;
    }

    return ESP_OK;
}
/*
    Ota status handler responds with the firmware update status after the OTA update is started
    and responds with the compile time/date when the page is first requested
    @param req HTTP request for which the uri needs to be handled
    @return ESP_OK
*/
esp_err_t http_server_OTA_status_handler(httpd_req_t* req) {
    char otaJSON[100];

    ESP_LOGI(TAG, "OTAstatus requested");

    sprintf(otaJSON, "{\"ota_update_status\":%d,\"compile_time\":\"%s\",\"compile_date\":\"%s\"}",
            g_fw_update_status, __TIME__, __DATE__);

    httpd_resp_set_type(req, "application/json");
    httpd_resp_send(req, otaJSON, strlen(otaJSON));

    return ESP_OK;
}

static const char* ota_state_to_string(ota_state_t state) {
    switch (state) {
        case OTA_STATE_IDLE:
            return "idle";
        case OTA_STATE_CHECKING:
            return "checking";
        case OTA_STATE_UPDATE_AVAILABLE:
            return "update_available";
        case OTA_STATE_NO_UPDATE:
            return "no_update";
        case OTA_STATE_DOWNLOADING:
            return "downloading";
        case OTA_STATE_VERIFYING:
            return "verifying";
        case OTA_STATE_SUCCESS:
            return "success";
        case OTA_STATE_FAILED:
            return "failed";
        case OTA_STATE_REBOOTING:
            return "rebooting";
        default:
            return "unknown";
    }
}

esp_err_t http_server_ota_status_handler(httpd_req_t* req) {
    ota_status_t status;
    ota_update_get_status(&status);

    cJSON* root = cJSON_CreateObject();

    if (root == NULL) {
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }

    cJSON_AddStringToObject(root, "state", ota_state_to_string(status.state));
    cJSON_AddNumberToObject(root, "progress", status.progress);

    cJSON_AddStringToObject(root, "current_version", status.current_version);
    cJSON_AddNumberToObject(root, "current_build", status.current_build);

    cJSON_AddStringToObject(root, "latest_version", status.latest_version);
    cJSON_AddNumberToObject(root, "latest_build", status.latest_build);

    cJSON_AddStringToObject(root, "message", status.message);

    cJSON_AddBoolToObject(root, "update_available", status.update_available);
    cJSON_AddBoolToObject(root, "update_running", status.update_running);

    char* json = cJSON_PrintUnformatted(root);

    if (json == NULL) {
        cJSON_Delete(root);
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }

    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, json);

    free(json);
    cJSON_Delete(root);

    return ESP_OK;
}

esp_err_t http_server_ota_check_handler(httpd_req_t* req) {
    esp_err_t err = ota_update_check();

    if (err != ESP_OK) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "OTA check failed");
        return ESP_FAIL;
    }

    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, "{\"status\":\"ok\"}");

    return ESP_OK;
}

esp_err_t http_server_ota_start_handler(httpd_req_t* req) {
    esp_err_t err = ota_update_start(OTA_TRIGGER_MANUAL);

    if (err == ESP_ERR_INVALID_STATE) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST,
                            "No update available or OTA already running");
        return ESP_FAIL;
    }

    if (err != ESP_OK) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "OTA start failed");
        return ESP_FAIL;
    }

    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, "{\"status\":\"started\"}");

    return ESP_OK;
}

/*
    Sets up the default httpd server configuration
    @return http server instance handle if successful, NULL otherwise
*/
static httpd_handle_t http_server_configure() {
    // Generate the default configuration
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();

    // Create the message queue
    http_server_monitor_queue_handle = xQueueCreate(3, sizeof(http_server_queue_message_t));

    // Create HTTP server monitor task
    xTaskCreatePinnedToCore(&http_server_monitor, "http_server_monitor",
                            HTTP_SERVER_MONITOR_STACK_SIZE, NULL, HTTP_SERVER_MONITOR_PRIORITY,
                            &task_http_server_monitor, HTTP_SERVER_MONITOR_CORE_ID);

    // The core that the HTTP server will run on
    config.core_id = HTTP_SERVER_TASK_CORE_ID;

    // Adjust the default priority to 1 less than the wifi application task
    config.task_priority = NETWORK_HTTP_SERVER_TASK_PRIORITY;

    // Bump up the stack size (default is 4096)
    config.stack_size = NETWORK_HTTP_SERVER_TASK_STACK_SIZE;

    // Increase uri handlers
    config.max_uri_handlers = 30;

    // Increase the timeout limits
    config.recv_wait_timeout = 10; // 10 s
    config.send_wait_timeout = 10;

    ESP_LOGI(TAG, "http_server_configure: Starting server on port: '%d' with task priority: '%d'",
             config.server_port, config.task_priority);

    // Start the httpd server
    if (httpd_start(&http_server_handle, &config) == ESP_OK) {

        esp_err_t ret;

        ESP_LOGI(TAG, "http_server_configure: Registering URI handlers");

        // register index.html handler
        httpd_uri_t index_html = {.uri = "/",
                                  .method = HTTP_GET,
                                  .handler = http_server_index_html_handler,
                                  .user_ctx = NULL};
        httpd_register_uri_handler(http_server_handle, &index_html);

        // register style.css handler
        httpd_uri_t style_css = {.uri = "/style.css",
                                 .method = HTTP_GET,
                                 .handler = http_server_style_css_handler,
                                 .user_ctx = NULL};
        httpd_register_uri_handler(http_server_handle, &style_css);

        // register script.js handler
        httpd_uri_t script_js = {.uri = "/script.js",
                                 .method = HTTP_GET,
                                 .handler = http_server_script_js_handler,
                                 .user_ctx = NULL};
        httpd_register_uri_handler(http_server_handle, &script_js);

        // register favicon.png handler
        httpd_uri_t favicon_png = {.uri = "/favicon.png",
                                   .method = HTTP_GET,
                                   .handler = http_server_favicon_png_handler,
                                   .user_ctx = NULL};
        httpd_register_uri_handler(http_server_handle, &favicon_png);

        // register OTAupdate handler
        httpd_uri_t OTA_update = {.uri = "/OTAupdate",
                                  .method = HTTP_POST,
                                  .handler = http_server_OTA_update_handler,
                                  .user_ctx = NULL};
        httpd_register_uri_handler(http_server_handle, &OTA_update);

        // register OTAstatus handler
        httpd_uri_t OTA_status = {.uri = "/OTAstatus",
                                  .method = HTTP_POST,
                                  .handler = http_server_OTA_status_handler,
                                  .user_ctx = NULL};
        httpd_register_uri_handler(http_server_handle, &OTA_status);

        ret = network_http_led_register(http_server_handle);
        if (ret != ESP_OK) {
            ESP_LOGE(TAG, "Failed to register led handlers: %s", esp_err_to_name(ret));
            httpd_stop(http_server_handle);
            http_server_handle = NULL;
            return NULL;
        }

        ret = network_http_wifi_register(http_server_handle);
        if (ret != ESP_OK) {
            ESP_LOGE(TAG, "Failed to register wifi handlers: %s", esp_err_to_name(ret));
            httpd_stop(http_server_handle);
            http_server_handle = NULL;
            return NULL;
        }
        ret = network_http_maintenance_register(http_server_handle);
        if (ret != ESP_OK) {
            ESP_LOGE(TAG, "Failed to register maintenance handlers: %s", esp_err_to_name(ret));
            httpd_stop(http_server_handle);
            http_server_handle = NULL;
            return NULL;
        }

        // register config.html handler
        httpd_uri_t config_html = {.uri = "/config.html",
                                   .method = HTTP_GET,
                                   .handler = http_server_config_html_handler,
                                   .user_ctx = NULL};
        httpd_register_uri_handler(http_server_handle, &config_html);

        // register config_script.js handler
        httpd_uri_t config_script_js = {.uri = "/config_script.js",
                                        .method = HTTP_GET,
                                        .handler = http_server_config_script_js_handler,
                                        .user_ctx = NULL};
        httpd_register_uri_handler(http_server_handle, &config_script_js);

        httpd_uri_t ota_status = {.uri = "/ota/status",
                                  .method = HTTP_GET,
                                  .handler = http_server_ota_status_handler,
                                  .user_ctx = NULL};
        httpd_register_uri_handler(http_server_handle, &ota_status);

        httpd_uri_t ota_check = {.uri = "/ota/check",
                                 .method = HTTP_POST,
                                 .handler = http_server_ota_check_handler,
                                 .user_ctx = NULL};
        httpd_register_uri_handler(http_server_handle, &ota_check);

        httpd_uri_t ota_start = {.uri = "/ota/start",
                                 .method = HTTP_POST,
                                 .handler = http_server_ota_start_handler,
                                 .user_ctx = NULL};
        httpd_register_uri_handler(http_server_handle, &ota_start);

        return http_server_handle;
    }
    return NULL;
}

void http_server_start(void) {
    if (http_server_handle == NULL) {
        http_server_handle = http_server_configure();
        if (http_server_handle != NULL) {
            self_test_set_flags(SELF_TEST_HTTP_OK);
        }
    }
}

void http_server_stop(void) {
    if (http_server_handle) {
        httpd_stop(http_server_handle);
        ESP_LOGI(TAG, "http_server_stop: stopping HTTP server");
        http_server_handle = NULL;
    }
    if (task_http_server_monitor) {
        vTaskDelete(task_http_server_monitor);
        ESP_LOGI(TAG, "http_server_stop: stopping HTTP server monitor");
        task_http_server_monitor = NULL;
    }
}

BaseType_t http_server_monitor_send_message(http_server_message_e msgID) {
    http_server_queue_message_t msg;
    msg.msgID = msgID;
    return xQueueSend(http_server_monitor_queue_handle, &msg, portMAX_DELAY);
}

void http_server_fw_update_reset_callback(void* arg) {
    ESP_LOGI(TAG, "http_server_fw_update_reset_callback: Timer timed-out, restarting the device");
    esp_restart();
}