#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#include "cJSON.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_http_server.h"

#include "network_http_maintenance.h"
#include "network_http_json.h"
#include "network_config.h"

static const char TAG[] = "http_maint";

static esp_err_t get_maintenance_config_handler(httpd_req_t* req);
static esp_err_t set_maintenance_config_handler(httpd_req_t* req);

static bool time_unit_valid(int unit);
static bool time_valid(network_interval_unit_t unit, int value);

esp_err_t network_http_maintenance_register(httpd_handle_t http_handle) {
    httpd_uri_t get_maintenance_config = {.uri = "/maintenanceConfig.json",
                                          .method = HTTP_GET,
                                          .handler = get_maintenance_config_handler,
                                          .user_ctx = NULL};
    esp_err_t ret = httpd_register_uri_handler(http_handle, &get_maintenance_config);
    if (ret != ESP_OK) {
        return ret;
    }

    httpd_uri_t set_maintenance_config = {.uri = "/setMaintenanceConfig",
                                          .method = HTTP_POST,
                                          .handler = set_maintenance_config_handler,
                                          .user_ctx = NULL};
    ret = httpd_register_uri_handler(http_handle, &set_maintenance_config);
    if (ret != ESP_OK) {
        return ret;
    }

    return ESP_OK;
}

static esp_err_t get_maintenance_config_handler(httpd_req_t* req) {
    network_config_maintenance_t cfg = {0};

    if (!network_config_maintenance_load(&cfg)) {
        network_config_maintenance_default(&cfg);
    }

    cJSON* root = cJSON_CreateObject();
    if (root == NULL) {
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }

    if (cJSON_AddBoolToObject(root, "wifi_retry_enabled", cfg.wifi_retry_interval.enabled) ==
            NULL ||
        cJSON_AddNumberToObject(root, "wifi_retry_every", cfg.wifi_retry_interval.every) == NULL ||
        cJSON_AddNumberToObject(root, "wifi_retry_unit", cfg.wifi_retry_interval.unit) == NULL ||

        cJSON_AddBoolToObject(root, "auto_update_enabled", cfg.auto_update_interval.enabled) ==
            NULL ||
        cJSON_AddNumberToObject(root, "auto_update_every", cfg.auto_update_interval.every) ==
            NULL ||
        cJSON_AddNumberToObject(root, "auto_update_unit", cfg.auto_update_interval.unit) == NULL) {
        httpd_resp_send_500(req);
        cJSON_Delete(root);
        return ESP_FAIL;
    }

    esp_err_t ret = network_http_json_send(req, root);
    cJSON_Delete(root);
    return ret;
}

static esp_err_t set_maintenance_config_handler(httpd_req_t* req) {
    cJSON* root = NULL;
    if (network_http_json_receive(req, &root) != ESP_OK) {
        return ESP_FAIL;
    }

    cJSON* wifi_reconnect_enabled = cJSON_GetObjectItem(root, "wifi_retry_enabled");
    cJSON* wifi_reconnect_every = cJSON_GetObjectItem(root, "wifi_retry_every");
    cJSON* wifi_reconnect_unit = cJSON_GetObjectItem(root, "wifi_retry_unit");

    cJSON* auto_update_enabled = cJSON_GetObjectItem(root, "auto_update_enabled");
    cJSON* auto_update_every = cJSON_GetObjectItem(root, "auto_update_every");
    cJSON* auto_update_unit = cJSON_GetObjectItem(root, "auto_update_unit");

    if (!cJSON_IsBool(wifi_reconnect_enabled) || !cJSON_IsNumber(wifi_reconnect_every) ||
        !cJSON_IsNumber(wifi_reconnect_unit) || !cJSON_IsBool(auto_update_enabled) ||
        !cJSON_IsNumber(auto_update_every) || !cJSON_IsNumber(auto_update_unit)) {
        ESP_LOGE(TAG, "Invalid maintenance config");
        cJSON_Delete(root);
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid maintenance config");
        return ESP_FAIL;
    }
    if (wifi_reconnect_every->valuedouble != wifi_reconnect_every->valueint ||
        wifi_reconnect_unit->valuedouble != wifi_reconnect_unit->valueint ||
        auto_update_every->valuedouble != auto_update_every->valueint ||
        auto_update_unit->valuedouble != auto_update_unit->valueint) {
        cJSON_Delete(root);
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Expected integer values");
        return ESP_FAIL;
    }
    if (!time_unit_valid(wifi_reconnect_unit->valueint) ||
        !time_unit_valid(auto_update_unit->valueint) ||
        !time_valid(wifi_reconnect_unit->valueint, wifi_reconnect_every->valueint) ||
        !time_valid(auto_update_unit->valueint, auto_update_every->valueint)) {
        cJSON_Delete(root);
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid time unit");
        return ESP_FAIL;
    }

    network_config_maintenance_t cfg = {0};

    if (!network_config_maintenance_load(&cfg)) {
        network_config_maintenance_default(&cfg);
    }

    cfg.wifi_retry_interval.enabled = cJSON_IsTrue(wifi_reconnect_enabled);
    cfg.wifi_retry_interval.every = wifi_reconnect_every->valueint;
    cfg.wifi_retry_interval.unit = wifi_reconnect_unit->valueint;

    cfg.auto_update_interval.enabled = cJSON_IsTrue(auto_update_enabled);
    cfg.auto_update_interval.every = auto_update_every->valueint;
    cfg.auto_update_interval.unit = auto_update_unit->valueint;

    cJSON_Delete(root);

    if (!network_config_maintenance_update(&cfg)) {
        ESP_LOGE(TAG, "Failed to update maint config");
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }
    ESP_LOGI(TAG, "Maintenance config save successful");

    return network_http_json_send_ok(req);
}

static bool time_unit_valid(int unit) {
    return unit == NETWORK_TIME_SEC || unit == NETWORK_TIME_MIN || unit == NETWORK_TIME_HOUR;
}

static bool time_valid(network_interval_unit_t unit, int value) {
    if (unit == NETWORK_TIME_SEC && value < 10) {
        return false;
    }
    if (value < 1) {
        return false;
    }
    if (value > 60) {
        return false;
    }
    return true;
}