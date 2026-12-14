#include <stdlib.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "cJSON.h"
#include "esp_log.h"
#include "esp_err.h"
#include "esp_http_server.h"
#include "esp_wifi.h"
#include "esp_netif.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "network_config.h"
#include "network_wifi.h"
#include "network_http_json.h"
#include "network_http_wifi.h"

#include "network_http_server.h"

static const char TAG[] = "http_wifi";

static esp_err_t get_wifi_status_handler(httpd_req_t* req);
static esp_err_t get_config_handler(httpd_req_t* req);
static esp_err_t save_ap_config_handler(httpd_req_t* req);
static esp_err_t save_sta_config_handler(httpd_req_t* req);
static esp_err_t disconnect_sta_handler(httpd_req_t* req);
static void schedule_wifi_reconfiguration(void);

esp_err_t network_http_wifi_register(httpd_handle_t http_handle) {
    httpd_uri_t get_wifi_status = {.uri = "/getWifiStatus.json",
                                   .method = HTTP_GET,
                                   .handler = get_wifi_status_handler,
                                   .user_ctx = NULL};
    esp_err_t ret = httpd_register_uri_handler(http_handle, &get_wifi_status);
    if (ret != ESP_OK) {
        return ret;
    }

    httpd_uri_t get_config = {.uri = "/getConfig.json",
                              .method = HTTP_GET,
                              .handler = get_config_handler,
                              .user_ctx = NULL};
    ret = httpd_register_uri_handler(http_handle, &get_config);
    if (ret != ESP_OK) {
        return ret;
    }
    httpd_uri_t save_ap_config = {.uri = "/saveAPConfig",
                                  .method = HTTP_POST,
                                  .handler = save_ap_config_handler,
                                  .user_ctx = NULL};
    ret = httpd_register_uri_handler(http_handle, &save_ap_config);
    if (ret != ESP_OK) {
        return ret;
    }

    httpd_uri_t save_sta_config = {.uri = "/saveSTAConfig",
                                   .method = HTTP_POST,
                                   .handler = save_sta_config_handler,
                                   .user_ctx = NULL};
    ret = httpd_register_uri_handler(http_handle, &save_sta_config);
    if (ret != ESP_OK) {
        return ret;
    }

    httpd_uri_t disconnect_sta = {.uri = "/disconnectSTA",
                                  .method = HTTP_POST,
                                  .handler = disconnect_sta_handler,
                                  .user_ctx = NULL};
    ret = httpd_register_uri_handler(http_handle, &disconnect_sta);
    if (ret != ESP_OK) {
        return ret;
    }

    return ESP_OK;
}

static esp_err_t get_wifi_status_handler(httpd_req_t* req) {
    wifi_ap_record_t ap_info = {0};
    esp_netif_ip_info_t ip_info = {0};

    bool sta_connected = network_wifi_sta_is_connected();

    if (sta_connected) {
        esp_err_t ret = esp_wifi_sta_get_ap_info(&ap_info);

        if (ret != ESP_OK) {
            sta_connected = false;
        } else {
            esp_netif_t* sta_netif = network_wifi_get_sta_netif();

            if (sta_netif == NULL) {
                ESP_LOGE(TAG, "STA netif is NULL");
                httpd_resp_send_500(req);
                return ESP_FAIL;
            }

            ret = esp_netif_get_ip_info(sta_netif, &ip_info);
            if (ret != ESP_OK) {
                ESP_LOGE(TAG, "Failed to get STA IP: %s", esp_err_to_name(ret));
                httpd_resp_send_500(req);
                return ESP_FAIL;
            }
        }
    }

    const char* ssid = "-";
    char ip[16] = "-";
    char gateway[16] = "-";

    if (sta_connected) {
        ssid = (const char*)ap_info.ssid;
        snprintf(ip, sizeof(ip), IPSTR, IP2STR(&ip_info.ip));
        snprintf(gateway, sizeof(gateway), IPSTR, IP2STR(&ip_info.gw));
    }

    cJSON* root = cJSON_CreateObject();
    if (root == NULL) {
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }

    if (cJSON_AddBoolToObject(root, "sta_connected", sta_connected) == NULL ||
        cJSON_AddStringToObject(root, "sta_ssid", ssid) == NULL ||
        cJSON_AddStringToObject(root, "sta_ip", ip) == NULL ||
        cJSON_AddStringToObject(root, "sta_gateway", gateway) == NULL) {
        cJSON_Delete(root);
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }

    cJSON* signal = NULL;
    if (sta_connected) {
        signal = cJSON_AddNumberToObject(root, "sta_signal", ap_info.rssi);
    } else {
        signal = cJSON_AddStringToObject(root, "sta_signal", "-");
    }

    if (signal == NULL) {
        cJSON_Delete(root);
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }

    esp_err_t ret = network_http_json_send(req, root);
    cJSON_Delete(root);

    return ret;
}

static esp_err_t get_config_handler(httpd_req_t* req) {
    network_config_wifi_t cfg = {0};
    if (!network_config_wifi_load(&cfg)) {
        network_config_wifi_default(&cfg);
    }

    cJSON* root = cJSON_CreateObject();
    if (root == NULL) {
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }

    if (cJSON_AddBoolToObject(root, "ap_mode", cfg.ap.always_on) == NULL ||
        cJSON_AddStringToObject(root, "ap_ssid", cfg.ap.ssid) == NULL ||
        cJSON_AddStringToObject(root, "ap_pass", cfg.ap.password) == NULL ||
        cJSON_AddNumberToObject(root, "ap_channel", cfg.ap.channel) == NULL ||
        cJSON_AddBoolToObject(root, "ap_hidden", cfg.ap.hidden) == NULL ||
        cJSON_AddStringToObject(root, "sta_ssid", cfg.sta.ssid) == NULL ||
        cJSON_AddStringToObject(root, "sta_pass", cfg.sta.password) == NULL ||
        cJSON_AddBoolToObject(root, "sta_dhcp", cfg.sta.dhcp) == NULL ||
        cJSON_AddStringToObject(root, "sta_ip", cfg.sta.ip) == NULL ||
        cJSON_AddStringToObject(root, "sta_mask", cfg.sta.netmask) == NULL ||
        cJSON_AddStringToObject(root, "sta_gateway", cfg.sta.gateway) == NULL ||
        cJSON_AddStringToObject(root, "sta_dns", cfg.sta.dns) == NULL) {
        cJSON_Delete(root);
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }

    esp_err_t ret = network_http_json_send(req, root);
    cJSON_Delete(root);
    return ret;
}

static esp_err_t save_ap_config_handler(httpd_req_t* req) {
    cJSON* root = NULL;
    if (network_http_json_receive(req, &root) != ESP_OK) {
        return ESP_FAIL;
    }

    const cJSON* mode_json = cJSON_GetObjectItem(root, "ap_mode");
    const cJSON* ssid_json = cJSON_GetObjectItem(root, "ap_ssid");
    const cJSON* pass_json = cJSON_GetObjectItem(root, "ap_pass");
    const cJSON* channel_json = cJSON_GetObjectItem(root, "ap_channel");
    const cJSON* hidden_json = cJSON_GetObjectItem(root, "ap_hidden");

    if (!cJSON_IsBool(mode_json) || !cJSON_IsString(ssid_json) || !cJSON_IsString(pass_json) ||
        !cJSON_IsNumber(channel_json) || !cJSON_IsBool(hidden_json)) {
        ESP_LOGE(TAG, "Invalid AP configuration");
        cJSON_Delete(root);
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid AP configuration");
        return ESP_FAIL;
    }

    const char* ssid = ssid_json->valuestring;
    const char* pass = pass_json->valuestring;
    int channel = channel_json->valueint;

    const bool mode = cJSON_IsTrue(mode_json);
    const bool hidden = cJSON_IsTrue(hidden_json);

    size_t ssid_len = strlen(ssid);
    size_t pass_len = strlen(pass);

    network_config_wifi_t cfg = {0};

    if (channel < 1 || channel > 11 || ssid_len == 0 || ssid_len > MAX_SSID_CHARACTERS ||
        ssid_len >= sizeof(cfg.ap.ssid) || (pass_len > 0 && pass_len < 8) || pass_len > 63 ||
        pass_len >= sizeof(cfg.ap.password)) {
        cJSON_Delete(root);
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid AP values");
        return ESP_FAIL;
    }
    if (!network_config_wifi_load(&cfg)) {
        network_config_wifi_default(&cfg);
    }

    cfg.ap.always_on = mode;
    cfg.ap.hidden = hidden;
    cfg.ap.channel = channel;

    snprintf(cfg.ap.ssid, sizeof(cfg.ap.ssid), "%s", ssid);
    snprintf(cfg.ap.password, sizeof(cfg.ap.password), "%s", pass);

    cJSON_Delete(root);

    if (!network_config_wifi_update(&cfg)) {
        ESP_LOGE(TAG, "Failed to save AP config");
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "AP configuration saved");

    esp_err_t ret = network_http_json_send_ok(req);
    schedule_wifi_reconfiguration();

    return ret;
}

static esp_err_t save_sta_config_handler(httpd_req_t* req) {
    cJSON* root = NULL;
    if (network_http_json_receive(req, &root) != ESP_OK) {
        return ESP_FAIL;
    }

    const cJSON* ssid_json = cJSON_GetObjectItem(root, "sta_ssid");
    const cJSON* pass_json = cJSON_GetObjectItem(root, "sta_pass");
    const cJSON* dhcp_json = cJSON_GetObjectItem(root, "sta_dhcp");
    const cJSON* ip_json = cJSON_GetObjectItem(root, "sta_ip");
    const cJSON* mask_json = cJSON_GetObjectItem(root, "sta_mask");
    const cJSON* gateway_json = cJSON_GetObjectItem(root, "sta_gateway");
    const cJSON* dns_json = cJSON_GetObjectItem(root, "sta_dns");

    if (!cJSON_IsString(ssid_json) || !cJSON_IsString(pass_json) || !cJSON_IsBool(dhcp_json) ||
        !cJSON_IsString(ip_json) || !cJSON_IsString(mask_json) || !cJSON_IsString(gateway_json) ||
        !cJSON_IsString(dns_json)) {
        cJSON_Delete(root);
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid STA configuration");
        return ESP_FAIL;
    }

    const char* ssid = ssid_json->valuestring;
    const char* pass = pass_json->valuestring;
    const char* ip = ip_json->valuestring;
    const char* mask = mask_json->valuestring;
    const char* gateway = gateway_json->valuestring;
    const char* dns = dns_json->valuestring;
    const bool dhcp = cJSON_IsTrue(dhcp_json);

    size_t ssid_len = strlen(ssid);
    size_t pass_len = strlen(pass);
    size_t ip_len = strlen(ip);
    size_t mask_len = strlen(mask);
    size_t gateway_len = strlen(gateway);
    size_t dns_len = strlen(dns);

    network_config_wifi_t cfg = {0};

    if (ssid_len == 0 || ssid_len > MAX_SSID_CHARACTERS || ssid_len >= sizeof(cfg.sta.ssid) ||
        (pass_len > 0 && pass_len < 8) || pass_len > 63 || pass_len >= sizeof(cfg.sta.password) ||
        ip_len > 15 || ip_len >= sizeof(cfg.sta.ip) || mask_len > 15 ||
        mask_len >= sizeof(cfg.sta.netmask) || gateway_len > 15 ||
        gateway_len >= sizeof(cfg.sta.gateway) || dns_len > 15 || dns_len >= sizeof(cfg.sta.dns)) {

        cJSON_Delete(root);
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid STA values");
        return ESP_FAIL;
    }
    if (!dhcp) {
        esp_ip4_addr_t parsed_ip;

        if (esp_netif_str_to_ip4(ip, &parsed_ip) != ESP_OK ||
            esp_netif_str_to_ip4(mask, &parsed_ip) != ESP_OK ||
            esp_netif_str_to_ip4(gateway, &parsed_ip) != ESP_OK ||
            (dns_len > 0 && esp_netif_str_to_ip4(dns, &parsed_ip) != ESP_OK)) {

            cJSON_Delete(root);
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid static IP configuration");
            return ESP_FAIL;
        }
    }

    if (!network_config_wifi_load(&cfg)) {
        network_config_wifi_default(&cfg);
    }

    cfg.sta.enabled = 1;
    cfg.sta.dhcp = dhcp;

    snprintf(cfg.sta.ssid, sizeof(cfg.sta.ssid), "%s", ssid);
    snprintf(cfg.sta.password, sizeof(cfg.sta.password), "%s", pass);
    snprintf(cfg.sta.ip, sizeof(cfg.sta.ip), "%s", ip);
    snprintf(cfg.sta.netmask, sizeof(cfg.sta.netmask), "%s", mask);
    snprintf(cfg.sta.gateway, sizeof(cfg.sta.gateway), "%s", gateway);
    snprintf(cfg.sta.dns, sizeof(cfg.sta.dns), "%s", dns);

    cJSON_Delete(root);

    if (!network_config_wifi_update(&cfg)) {
        ESP_LOGE(TAG, "Failed to save STA config");
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "STA configuration saved");

    esp_err_t ret = network_http_json_send_ok(req);
    schedule_wifi_reconfiguration();

    return ret;
}

static esp_err_t disconnect_sta_handler(httpd_req_t* req) {
    if (!network_config_sta_clear()) {
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }

    esp_err_t ret = network_http_json_send_ok(req);
    schedule_wifi_reconfiguration();

    return ret;
}

static void wifi_reconfiguration_delayed_task(void* arg) {
    vTaskDelay(pdMS_TO_TICKS(700));
    network_wifi_reconfigure();
    vTaskDelete(NULL);
}

static void schedule_wifi_reconfiguration(void) {
    xTaskCreate(wifi_reconfiguration_delayed_task, "wifi_reconfig_delay", 4096, NULL, 5, NULL);
}