#include <stdlib.h>
#include <stdint.h>
#include <string.h>

#include "cJSON.h"
#include "esp_http_server.h"

#include "app_effects.h"
#include "app_hex.h"

#include "network_http_json.h"
#include "network_http_led.h"

static esp_err_t set_speed_handler(httpd_req_t* req);
static esp_err_t set_mode_handler(httpd_req_t* req);
static esp_err_t set_enabled_handler(httpd_req_t* req);
static esp_err_t get_status_handler(httpd_req_t* req);
static esp_err_t get_colors_handler(httpd_req_t* req);
static esp_err_t set_colors_handler(httpd_req_t* req);

esp_err_t network_http_led_register(httpd_handle_t http_handle) {
    httpd_uri_t set_speed = {
        .uri = "/setSpeed", .method = HTTP_POST, .handler = set_speed_handler, .user_ctx = NULL};
    esp_err_t ret = httpd_register_uri_handler(http_handle, &set_speed);
    if (ret != ESP_OK) {
        return ret;
    }

    httpd_uri_t set_mode = {
        .uri = "/setMode", .method = HTTP_POST, .handler = set_mode_handler, .user_ctx = NULL};
    ret = httpd_register_uri_handler(http_handle, &set_mode);
    if (ret != ESP_OK) {
        return ret;
    }

    httpd_uri_t set_enabled = {.uri = "/setHexEnabled",
                               .method = HTTP_POST,
                               .handler = set_enabled_handler,
                               .user_ctx = NULL};
    ret = httpd_register_uri_handler(http_handle, &set_enabled);
    if (ret != ESP_OK) {
        return ret;
    }

    httpd_uri_t get_status = {.uri = "/getStatus.json",
                              .method = HTTP_GET,
                              .handler = get_status_handler,
                              .user_ctx = NULL};
    ret = httpd_register_uri_handler(http_handle, &get_status);
    if (ret != ESP_OK) {
        return ret;
    }

    httpd_uri_t get_colors = {.uri = "/getColors.json",
                              .method = HTTP_GET,
                              .handler = get_colors_handler,
                              .user_ctx = NULL};
    ret = httpd_register_uri_handler(http_handle, &get_colors);
    if (ret != ESP_OK) {
        return ret;
    }

    httpd_uri_t set_colors = {
        .uri = "/setColors", .method = HTTP_POST, .handler = set_colors_handler, .user_ctx = NULL};
    ret = httpd_register_uri_handler(http_handle, &set_colors);
    if (ret != ESP_OK) {
        return ret;
    }

    return ret;
}

static esp_err_t set_speed_handler(httpd_req_t* req) {
    cJSON* root = NULL;

    if (network_http_json_receive(req, &root) != ESP_OK) {
        return ESP_FAIL;
    }

    const cJSON* value = cJSON_GetObjectItem(root, "value");

    if (!cJSON_IsNumber(value) || value->valuedouble != value->valueint || value->valueint < 0 ||
        value->valueint > 200) {
        cJSON_Delete(root);
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid speed");
        return ESP_FAIL;
    }

    int speed = value->valueint;
    cJSON_Delete(root);

    app_effects_speed_set((uint8_t)speed);

    return network_http_json_send_ok(req);
}

static esp_err_t set_mode_handler(httpd_req_t* req) {
    cJSON* root = NULL;

    if (network_http_json_receive(req, &root) != ESP_OK) {
        return ESP_FAIL;
    }

    const cJSON* value = cJSON_GetObjectItemCaseSensitive(root, "value");
    int mode = -1;

    if (cJSON_IsNumber(value)) {
        mode = value->valueint;
    } else if (cJSON_IsString(value)) {
        const char* text = value->valuestring;
        size_t len = strlen(text);
        bool valid = (len == 1);
        if (valid) {
            for (size_t i = 0; i < len; i++) {
                if (text[i] < '0' || text[i] > '9') {
                    valid = false;
                    break;
                }
            }
        }
        if (valid) {
            mode = atoi(text);
        }
    }

    cJSON_Delete(root);

    if (mode < APP_EFFECTS_STATIC || mode > APP_EFFECTS_STARLIGHT) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid mode");
        return ESP_FAIL;
    }

    app_effects_mode_set((app_effects_mode_t)mode);

    return network_http_json_send_ok(req);
}

static esp_err_t set_enabled_handler(httpd_req_t* req) {
    cJSON* root = NULL;

    if (network_http_json_receive(req, &root) != ESP_OK) {
        return ESP_FAIL;
    }

    const cJSON* value = cJSON_GetObjectItem(root, "enabled");

    if (!cJSON_IsBool(value)) {
        cJSON_Delete(root);
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid enabled value");
        return ESP_FAIL;
    }

    bool enabled = cJSON_IsTrue(value);
    cJSON_Delete(root);

    app_hex_enabled_set(enabled);

    return network_http_json_send_ok(req);
}

static esp_err_t get_status_handler(httpd_req_t* req) {
    cJSON* root = cJSON_CreateObject();
    if (root == NULL) {
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }

    if ((cJSON_AddNumberToObject(root, "mode", app_effects_mode_get()) == NULL) ||
        (cJSON_AddNumberToObject(root, "speed", app_effects_speed_get()) == NULL) ||
        (cJSON_AddBoolToObject(root, "enabled", app_hex_enabled_get()) == NULL)) {
        cJSON_Delete(root);
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }

    esp_err_t ret = network_http_json_send(req, root);
    cJSON_Delete(root);

    return ret;
}

static esp_err_t get_colors_handler(httpd_req_t* req) {
    cJSON* root = cJSON_CreateObject();
    if (root == NULL) {
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }

    cJSON* colors_object = cJSON_CreateArray();
    if (colors_object == NULL) {
        cJSON_Delete(root);
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }

    uint8_t colors[APP_HEX_COUNT * 3U];
    if (!app_hex_colors_get(colors)) {
        cJSON_Delete(root);
        cJSON_Delete(colors_object);
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }

    for (size_t i = 0; i < APP_HEX_COUNT; i++) {
        cJSON* rgb = cJSON_CreateArray();
        if (rgb == NULL) {
            cJSON_Delete(root);
            cJSON_Delete(colors_object);
            httpd_resp_send_500(req);
            return ESP_FAIL;
        }

        size_t offset = i * 3U;
        uint8_t red = colors[offset];
        uint8_t green = colors[offset + 1U];
        uint8_t blue = colors[offset + 2U];

        if (!cJSON_AddItemToArray(rgb, cJSON_CreateNumber(red)) ||
            !cJSON_AddItemToArray(rgb, cJSON_CreateNumber(green)) ||
            !cJSON_AddItemToArray(rgb, cJSON_CreateNumber(blue))) {
            cJSON_Delete(rgb);
            cJSON_Delete(colors_object);
            cJSON_Delete(root);
            httpd_resp_send_500(req);
            return ESP_FAIL;
        }
        if (!cJSON_AddItemToArray(colors_object, rgb)) {
            cJSON_Delete(rgb);
            cJSON_Delete(colors_object);
            cJSON_Delete(root);
            httpd_resp_send_500(req);
            return ESP_FAIL;
        }
    }
    if (!cJSON_AddItemToObject(root, "colors", colors_object)) {
        cJSON_Delete(root);
        cJSON_Delete(colors_object);
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }

    esp_err_t ret = network_http_json_send(req, root);
    cJSON_Delete(root);

    return ret;
}

static esp_err_t set_colors_handler(httpd_req_t* req) {
    cJSON* root = NULL;

    if (network_http_json_receive(req, &root) != ESP_OK) {
        return ESP_FAIL;
    }
    if (root == NULL) {
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }
    cJSON* colors = cJSON_GetObjectItem(root, "colors");
    if (colors == NULL || !cJSON_IsArray(colors)) {
        cJSON_Delete(root);
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid colors object");
        return ESP_FAIL;
    }

    size_t count = cJSON_GetArraySize(colors);
    if (count > APP_HEX_COUNT) {
        cJSON_Delete(root);
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid hex number");
        return ESP_FAIL;
    }

    uint8_t new_colors[APP_HEX_COUNT * 3U];
    if (!app_hex_colors_get(new_colors)) {
        cJSON_Delete(root);
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }

    for (size_t i = 0; i < count; ++i) {
        cJSON* color_object = cJSON_GetArrayItem(colors, i);

        if (!cJSON_IsArray(color_object) || cJSON_GetArraySize(color_object) != 3) {
            cJSON_Delete(root);
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid RGB array");
            return ESP_FAIL;
        }

        uint8_t color_rgb[3];

        for (size_t j = 0; j < 3; ++j) {
            cJSON* channel_object = cJSON_GetArrayItem(color_object, j);
            if (!cJSON_IsNumber(channel_object)) {
                cJSON_Delete(root);
                httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid RGB value");
                return ESP_FAIL;
            }
            if (channel_object->valueint < 0 || channel_object->valueint > 255) {
                cJSON_Delete(root);
                httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid RGB value");
                return ESP_FAIL;
            }

            color_rgb[j] = (uint8_t)channel_object->valueint;
        }

        memcpy(&new_colors[i * 3U], color_rgb, 3U);
    }
    if (!app_hex_colors_set(new_colors)) {
        cJSON_Delete(root);
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }

    cJSON_Delete(root);
    return network_http_json_send_ok(req);
}