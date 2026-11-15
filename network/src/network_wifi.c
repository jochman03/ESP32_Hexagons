#include <string.h>
#include <stdio.h>

#include "esp_log.h"
#include "esp_err.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "nvs_flash.h"
#include "lwip/inet.h"
#include "lwip/ip_addr.h"
#include "lwip/sockets.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"

#include "tasks_common.h"

#include "app_config.h"

#include "network_wifi.h"
#include "network_http_server.h"
#include "network_self_test.h"

typedef enum network_wifi_event_type_t {
    NETWORK_WIFI_EVENT_STA_STARTED,
    NETWORK_WIFI_EVENT_STA_CONNECTED,
    NETWORK_WIFI_EVENT_STA_DISCONNECTED,
    NETWORK_WIFI_EVENT_STA_RECONNECT,
    NETWORK_WIFI_EVENT_STA_STOPPED,
    NETWORK_WIFI_EVENT_AP_STARTED,
    NETWORK_WIFI_EVENT_AP_STOPPED,
    NETWORK_WIFI_EVENT_RECONFIGURE,
} network_wifi_event_type_t;

typedef struct network_wifi_event_t {
    network_wifi_event_type_t type;
    int reason;
} network_wifi_event_t;

static const char* TAG = "WIFI";

static QueueHandle_t wifi_queue = NULL;

static network_config_wifi_t wifi_config = {0};
static int connection_retry_count = 0;
static bool http_server_started = false;
static bool wifi_task_started = false;

static bool sta_stop_requested = false;
static bool ap_stop_requested = false;
static bool wifi_reconfigure_requested = false;

static volatile bool sta_connected = false;

static esp_netif_t* sta_netif = NULL;
static esp_netif_t* ap_netif = NULL;

static void wifi_task(void* arg);
static void wifi_event_handler(void* arg, esp_event_base_t event_base, int32_t event_id,
                               void* event_data);

static esp_err_t configure_sta(void);
static esp_err_t configure_ap(void);
static esp_err_t start_wifi_from_config(void);
static esp_err_t start_fallback_ap(void);
static esp_err_t configure_sta_ip(void);
static esp_err_t register_events(void);
static esp_err_t stop_wifi(void);
static void start_http_once(void);
static void stop_fallback_ap(void);
static void finish_wifi_reconfigure(void);
static BaseType_t wifi_queue_send(network_wifi_event_t evt, size_t timeout_ms);

static void start_http_once(void) {
    if (!http_server_started) {
        http_server_start();
        http_server_started = true;
    }
}

static bool sta_configured(void) {
    return wifi_config.sta.enabled && strlen(wifi_config.sta.ssid) > 0;
}

static esp_err_t register_events(void) {
    esp_err_t ret = esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                                        &wifi_event_handler, NULL, NULL);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to register WIFI_EVENT: %s", esp_err_to_name(ret));
        return ret;
    }
    ret = esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &wifi_event_handler,
                                              NULL, NULL);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to register IP_EVENT: %s", esp_err_to_name(ret));
        return ret;
    }
    return ESP_OK;
}

static esp_err_t configure_sta(void) {
    if (!sta_configured()) {
        ESP_LOGW(TAG, "STA not configured");
        return ESP_FAIL;
    }
    wifi_config_t sta_cfg = {0};

    strncpy((char*)sta_cfg.sta.ssid, wifi_config.sta.ssid, sizeof(sta_cfg.sta.ssid) - 1);
    strncpy((char*)sta_cfg.sta.password, wifi_config.sta.password,
            sizeof(sta_cfg.sta.password) - 1);

    sta_cfg.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;

    esp_err_t ret = esp_wifi_set_config(WIFI_IF_STA, &sta_cfg);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to set wifi config: %s", esp_err_to_name(ret));
        return ret;
    }

    ESP_LOGI(TAG, "STA config:");
    ESP_LOGI(TAG, "SSID: %s", wifi_config.sta.ssid);

    return ESP_OK;
}

static esp_err_t configure_ap(void) {
    wifi_config_t ap_cfg = {0};

    strncpy((char*)ap_cfg.ap.ssid, wifi_config.ap.ssid, sizeof(ap_cfg.ap.ssid) - 1);
    strncpy((char*)ap_cfg.ap.password, wifi_config.ap.password, sizeof(ap_cfg.ap.password) - 1);

    ap_cfg.ap.ssid_len = strlen(wifi_config.ap.ssid);
    ap_cfg.ap.channel = wifi_config.ap.channel;
    ap_cfg.ap.ssid_hidden = wifi_config.ap.hidden;
    ap_cfg.ap.max_connection = AP_MAX_CONNECTIONS;

    size_t password_len = strnlen(wifi_config.ap.password, sizeof(wifi_config.ap.password));
    ESP_LOGI(TAG, "AP password length: %u", (unsigned)password_len);

    if (password_len < 8 || password_len > 63) {
        ESP_LOGE(TAG, "Invalid AP password length");
        return ESP_ERR_INVALID_ARG;
    }

    ap_cfg.ap.authmode = WIFI_AUTH_WPA2_PSK;

    esp_err_t ret = esp_wifi_set_config(WIFI_IF_AP, &ap_cfg);

    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to configure AP: %s", esp_err_to_name(ret));
        return ret;
    }

    wifi_config_t current_cfg = {0};

    ret = esp_wifi_get_config(WIFI_IF_AP, &current_cfg);
    if (ret == ESP_OK) {
        ESP_LOGI(TAG, "AP authmode: %d", (int)current_cfg.ap.authmode);
    }

    ESP_LOGI(TAG, "AP configured successfully");
    return ESP_OK;
}

static esp_err_t start_wifi_from_config(void) {
    connection_retry_count = 0;
    esp_err_t ret;

    if (!sta_configured()) {
        ESP_LOGW(TAG, "STA not configured, starting configuration AP");

        ret = esp_wifi_set_mode(WIFI_MODE_AP);
        if (ret != ESP_OK) {
            ESP_LOGE(TAG, "Failed to set AP mode: %s", esp_err_to_name(ret));
            return ret;
        }
        ret = configure_ap();
        if (ret != ESP_OK) {
            ESP_LOGE(TAG, "Failed to start AP from config");
            return ret;
        }
        ret = esp_wifi_start();
        if (ret != ESP_OK) {
            ESP_LOGE(TAG, "Failed to start wifi from config");
            return ret;
        }
        return ESP_OK;
    }

    if (wifi_config.ap.enabled && wifi_config.ap.always_on) {
        ESP_LOGI(TAG, "Starting wifi APSTA");

        ret = esp_wifi_set_mode(WIFI_MODE_APSTA);
        if (ret != ESP_OK) {
            ESP_LOGE(TAG, "Failed to set APSTA mode: %s", esp_err_to_name(ret));
            return ret;
        }

        ret = configure_sta();
        if (ret != ESP_OK) {
            ESP_LOGE(TAG, "Failed to configure STA");
            return ret;
        }
        ret = configure_sta_ip();
        if (ret != ESP_OK) {
            ESP_LOGE(TAG, "Failed to configure sta ip from config");
            return ret;
        }

        ret = configure_ap();
        if (ret != ESP_OK) {
            return ret;
        }

        ret = esp_wifi_start();
        if (ret != ESP_OK) {
            ESP_LOGE(TAG, "Failed to start wifi from config");
            return ret;
        }
        return ESP_OK;
    }

    ESP_LOGI(TAG, "Starting wifi STA");

    ret = esp_wifi_set_mode(WIFI_MODE_STA);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to set STA mode: %s", esp_err_to_name(ret));
        return ret;
    }

    ret = configure_sta();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to configure STA");
        return ret;
    }
    ret = configure_sta_ip();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to configure STA IP");
        return ret;
    }
    ret = esp_wifi_start();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to start wifi from config");
        return ret;
    }
    return ESP_OK;
}

static esp_err_t start_fallback_ap(void) {
    ESP_LOGW(TAG, "Starting fallback AP");

    esp_err_t ret;

    ret = stop_wifi();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to stop wifi: %s", esp_err_to_name(ret));
        return ret;
    }

    vTaskDelay(pdMS_TO_TICKS(300));

    ret = esp_wifi_set_mode(WIFI_MODE_AP);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to set AP mode: %s", esp_err_to_name(ret));
        return ret;
    }

    ret = configure_ap();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to configure AP");
        return ret;
    }

    ret = esp_wifi_start();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to start wifi from fallback AP");
        return ret;
    }
    return ESP_OK;
}

esp_err_t network_wifi_init(void) {
    esp_err_t ret = nvs_flash_init();

    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ret = nvs_flash_erase();
        if (ret != ESP_OK) {
            ESP_LOGE(TAG, "Failed to erase nvs flash: %s", esp_err_to_name(ret));
            return ret;
        }
        ret = nvs_flash_init();
        if (ret != ESP_OK) {
            ESP_LOGE(TAG, "Failed to initialize nvs flash: %s", esp_err_to_name(ret));
            return ret;
        }
    } else if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to initialize nvs flash: %s", esp_err_to_name(ret));
        return ret;
    }

    wifi_queue = xQueueCreate(20, sizeof(network_wifi_event_t));
    if (wifi_queue == NULL) {
        ESP_LOGE(TAG, "Failed to create wifi_queue");
        return ESP_FAIL;
    }

    ret = esp_netif_init();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to init netif: %s", esp_err_to_name(ret));
        return ret;
    }

    ret = esp_event_loop_create_default();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to create default event loop: %s", esp_err_to_name(ret));
        return ret;
    }

    sta_netif = esp_netif_create_default_wifi_sta();
    ap_netif = esp_netif_create_default_wifi_ap();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();

    ret = esp_wifi_init(&cfg);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to init wifi: %s", esp_err_to_name(ret));
        return ret;
    }

    ret = esp_wifi_set_storage(WIFI_STORAGE_RAM);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to set wifi storage: %s", esp_err_to_name(ret));
        return ret;
    }

    ret = register_events();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to register events: %s", esp_err_to_name(ret));
        return ret;
    }
    return ESP_OK;
}

esp_err_t network_wifi_start(const network_config_wifi_t* cfg) {
    if (cfg == NULL) {
        ESP_LOGE(TAG, "Wifi config is NULL");
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t ret;

    memcpy(&wifi_config, cfg, sizeof(wifi_config));

    if (!wifi_task_started) {
        BaseType_t ret = xTaskCreate(wifi_task, "wifi_task", APP_WIFI_TASK_STACK_SIZE, NULL,
                                     APP_WIFI_TASK_PRIORITY, NULL);
        if (ret != pdPASS) {
            ESP_LOGE(TAG, "Failed to create wifi task");
            return ESP_ERR_NO_MEM;
        }

        wifi_task_started = true;
    }

    ret = start_wifi_from_config();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to start wifi from config");
        return ret;
    }
    return ESP_OK;
}

static esp_err_t stop_wifi(void) {
    wifi_mode_t mode = WIFI_MODE_NULL;

    esp_err_t ret = esp_wifi_get_mode(&mode);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to get wifi mode: %s", esp_err_to_name(ret));
        return ret;
    }

    sta_stop_requested = (mode == WIFI_MODE_STA || mode == WIFI_MODE_APSTA);

    ret = esp_wifi_stop();
    if (ret != ESP_OK) {
        sta_stop_requested = false;
        ESP_LOGE(TAG, "Failed to stop wifi: %s", esp_err_to_name(ret));
        return ret;
    }

    return ESP_OK;
}

static void finish_wifi_reconfigure(void) {
    if (!wifi_reconfigure_requested || sta_stop_requested || ap_stop_requested) {
        return;
    }

    wifi_reconfigure_requested = false;

    if (!network_config_wifi_load(&wifi_config)) {
        ESP_LOGW(TAG, "COnfig load failed, using defaults");
        network_config_wifi_default(&wifi_config);
    }

    esp_err_t ret = start_wifi_from_config();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to reconfigure wifi: %s", esp_err_to_name(ret));
    }
}

static BaseType_t wifi_queue_send(network_wifi_event_t evt, size_t timeout_ms) {
    if (wifi_queue == NULL) {
        ESP_LOGE(TAG, "Wifi queue not initialized");
        return pdFAIL;
    }
    if (xQueueSend(wifi_queue, &evt, pdMS_TO_TICKS(timeout_ms)) != pdTRUE) {
        ESP_LOGE(TAG, "Wifi event queue full, dropped event: %d", evt.type);
        return pdFAIL;
    }
    return pdPASS;
}

void network_wifi_reconfigure(void) {
    if (wifi_queue == NULL) {
        return;
    }
    if (wifi_queue_send((network_wifi_event_t){.type = NETWORK_WIFI_EVENT_RECONFIGURE}, 100) !=
        pdPASS) {
        return;
    }
}

static void wifi_event_handler(void* arg, esp_event_base_t event_base, int32_t event_id,
                               void* event_data) {
    if (wifi_queue == NULL) {
        return;
    }

    if (event_base == WIFI_EVENT) {
        switch (event_id) {
            case WIFI_EVENT_STA_START:
                wifi_queue_send(
                    (network_wifi_event_t){
                        .type = NETWORK_WIFI_EVENT_STA_STARTED,
                    },
                    0);
                break;

            case WIFI_EVENT_STA_DISCONNECTED:
                wifi_queue_send(
                    (network_wifi_event_t){
                        .type = NETWORK_WIFI_EVENT_STA_DISCONNECTED,
                        .reason = ((wifi_event_sta_disconnected_t*)event_data)->reason,
                    },
                    0);
                sta_connected = false;
                break;

            case WIFI_EVENT_AP_START:
                wifi_queue_send(
                    (network_wifi_event_t){
                        .type = NETWORK_WIFI_EVENT_AP_STARTED,
                    },
                    0);
                break;

            case WIFI_EVENT_AP_STACONNECTED:
                ESP_LOGI(TAG, "Client connected to AP");
                break;

            case WIFI_EVENT_AP_STADISCONNECTED:
                ESP_LOGI(TAG, "Client disconnected from AP");
                break;
            case WIFI_EVENT_STA_STOP:
                wifi_queue_send(
                    (network_wifi_event_t){
                        .type = NETWORK_WIFI_EVENT_STA_STOPPED,
                    },
                    0);
                break;
            case WIFI_EVENT_AP_STOP:
                wifi_queue_send(
                    (network_wifi_event_t){
                        .type = NETWORK_WIFI_EVENT_AP_STOPPED,
                    },
                    0);
                break;
            default:
                break;
        }
    }

    if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        wifi_queue_send(
            (network_wifi_event_t){
                .type = NETWORK_WIFI_EVENT_STA_CONNECTED,
            },
            0);
        sta_connected = true;
    }
}

static void wifi_task(void* arg) {
    esp_err_t ret = {0};
    network_wifi_event_t evt = {0};

    while (1) {
        if (xQueueReceive(wifi_queue, &evt, portMAX_DELAY) != pdTRUE) {
            continue;
        }

        switch (evt.type) {
            case NETWORK_WIFI_EVENT_STA_STARTED: {
                ESP_LOGI(TAG, "STA started, connecting...");
                esp_wifi_connect();
                break;
            }

            case NETWORK_WIFI_EVENT_STA_CONNECTED: {
                ESP_LOGI(TAG, "STA connected");
                connection_retry_count = 0;

                stop_fallback_ap();

                self_test_set_flags(SELF_TEST_WIFI_OK);
                start_http_once();
                break;
            }

            case NETWORK_WIFI_EVENT_STA_DISCONNECTED: {
                ESP_LOGW(TAG, "STA disconnected, reason=%d", evt.reason);
                if (sta_stop_requested) {
                    break;
                }

                if (wifi_config.ap.always_on) {
                    ESP_LOGI(TAG, "AP always on, retrying STA in APSTA mode");
                }

                if (connection_retry_count < STA_CONNECTION_RETRY_COUNT) {
                    connection_retry_count++;

                    ESP_LOGI(TAG, "Retry STA connection: %d/%d", connection_retry_count,
                             STA_CONNECTION_RETRY_COUNT);

                    vTaskDelay(pdMS_TO_TICKS(500));
                    ret = esp_wifi_connect();

                    if (ret == ESP_ERR_WIFI_CONN) {
                        ESP_LOGI(TAG, "STA connection already in progress");
                    } else if (ret != ESP_OK) {
                        ESP_LOGW(TAG, "esp_wifi_connect failed: %s", esp_err_to_name(ret));
                    }
                } else {
                    ESP_LOGW(TAG, "STA connection failed");

                    if (wifi_config.ap.enabled && !wifi_config.ap.always_on) {
                        ret = start_fallback_ap();
                        if (ret != ESP_OK) {
                            ESP_LOGE(TAG, "Failed to start fallback AP");
                        }
                    }
                }
                break;
            }
            case NETWORK_WIFI_EVENT_STA_STOPPED: {
                sta_stop_requested = false;
                ESP_LOGI(TAG, "Wifi STA stopped");
                finish_wifi_reconfigure();
                break;
            }
            case NETWORK_WIFI_EVENT_STA_RECONNECT: {
                if (!sta_configured()) {
                    ESP_LOGW(TAG, "STA reconnect skipped, STA not configured");
                    break;
                }
                if (wifi_reconfigure_requested || sta_stop_requested) {
                    ESP_LOGW(TAG, "STA reconnect skipped, wifi is stopping");
                    break;
                }

                wifi_mode_t mode = WIFI_MODE_NULL;
                ret = esp_wifi_get_mode(&mode);

                if (ret != ESP_OK) {
                    ESP_LOGE(TAG, "Failed to get wifi mode: %s", esp_err_to_name(ret));
                    break;
                }

                if (mode == WIFI_MODE_AP) {
                    ret = esp_wifi_set_mode(WIFI_MODE_APSTA);
                    if (ret != ESP_OK) {
                        ESP_LOGE(TAG, "Failed to set APSTA mode: %s", esp_err_to_name(ret));
                        break;
                    }

                    ret = configure_sta();
                    if (ret != ESP_OK) {
                        break;
                    }

                    ret = configure_sta_ip();
                    if (ret != ESP_OK) {
                        break;
                    }

                    connection_retry_count = 0;
                    break;
                }

                if (mode == WIFI_MODE_STA || mode == WIFI_MODE_APSTA) {
                    if (sta_connected || connection_retry_count < STA_CONNECTION_RETRY_COUNT) {
                        ESP_LOGD(TAG, "STA reconnect skipped, connection handled by wifi task");
                        break;
                    }

                    ret = esp_wifi_connect();
                    if (ret != ESP_OK && ret != ESP_ERR_WIFI_CONN) {
                        ESP_LOGE(TAG, "Failed to connect to wifi: %s", esp_err_to_name(ret));
                        break;
                    }
                }
                break;
            }
            case NETWORK_WIFI_EVENT_AP_STARTED: {
                ESP_LOGI(TAG, "AP started");
                self_test_set_flags(SELF_TEST_WIFI_OK);
                start_http_once();
                break;
            }
            case NETWORK_WIFI_EVENT_AP_STOPPED: {
                ap_stop_requested = false;
                ESP_LOGI(TAG, "Wifi AP stopped");
                finish_wifi_reconfigure();
                break;
            }
            case NETWORK_WIFI_EVENT_RECONFIGURE: {
                ESP_LOGI(TAG, "Reconfiguring wifi");

                if (wifi_reconfigure_requested) {
                    break;
                }

                wifi_mode_t mode = WIFI_MODE_NULL;
                ret = esp_wifi_get_mode(&mode);
                if (ret != ESP_OK) {
                    ESP_LOGE(TAG, "Failed to get wifi mode: %s", esp_err_to_name(ret));
                    break;
                }

                wifi_reconfigure_requested = true;
                ap_stop_requested = (mode == WIFI_MODE_AP || mode == WIFI_MODE_APSTA);

                ret = stop_wifi();
                if (ret != ESP_OK) {
                    wifi_reconfigure_requested = false;
                    ap_stop_requested = false;
                    ESP_LOGE(TAG, "Failed to stop wifi: %s", esp_err_to_name(ret));
                    break;
                }
                break;
            }
            default:
                break;
        }
    }
}

esp_netif_t* network_wifi_get_sta_netif(void) {
    return sta_netif;
}

static esp_err_t configure_sta_ip(void) {
    if (sta_netif == NULL) {
        ESP_LOGE(TAG, "STA netif is NULL");
        return ESP_ERR_INVALID_ARG;
    }

    if (wifi_config.sta.dhcp) {
        ESP_LOGI(TAG, "STA DHCP enabled");

        esp_err_t ret = esp_netif_dhcpc_start(sta_netif);
        if (ret == ESP_ERR_ESP_NETIF_DHCP_ALREADY_STARTED) {
            return ESP_OK;
        }
        if (ret != ESP_OK) {
            ESP_LOGW(TAG, "Failed to start DHCP client: %s", esp_err_to_name(ret));
        }
        return ret;
    }

    ESP_LOGI(TAG, "STA static IP enabled");

    esp_netif_ip_info_t ip_info = {0};

    if (inet_pton(AF_INET, wifi_config.sta.ip, &ip_info.ip) != 1 ||
        inet_pton(AF_INET, wifi_config.sta.gateway, &ip_info.gw) != 1 ||
        inet_pton(AF_INET, wifi_config.sta.netmask, &ip_info.netmask) != 1) {

        ESP_LOGE(TAG, "Invalid static IP config, falling back to DHCP");

        esp_err_t ret = esp_netif_dhcpc_start(sta_netif);
        if (ret == ESP_ERR_ESP_NETIF_DHCP_ALREADY_STARTED) {
            return ESP_OK;
        }
        if (ret != ESP_OK) {
            ESP_LOGW(TAG, "Failed to start DHCP client: %s", esp_err_to_name(ret));
        }

        return ret;
    }

    esp_err_t ret = esp_netif_dhcpc_stop(sta_netif);
    if (ret != ESP_OK && ret != ESP_ERR_ESP_NETIF_DHCP_ALREADY_STOPPED) {
        ESP_LOGE(TAG, "Failed to stop DHCP client: %s", esp_err_to_name(ret));
        return ret;
    }

    ret = esp_netif_set_ip_info(sta_netif, &ip_info);

    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to set ip info: %s", esp_err_to_name(ret));
        return ret;
    }

    if (strlen(wifi_config.sta.dns) > 0) {
        esp_netif_dns_info_t dns_info = {0};

        if (inet_pton(AF_INET, wifi_config.sta.dns, &dns_info.ip.u_addr.ip4) == 1) {
            dns_info.ip.type = IPADDR_TYPE_V4;
            ret = esp_netif_set_dns_info(sta_netif, ESP_NETIF_DNS_MAIN, &dns_info);

            if (ret != ESP_OK) {
                ESP_LOGE(TAG, "Failed to set dns info: %s", esp_err_to_name(ret));
                return ret;
            }
        } else {
            ESP_LOGW(TAG, "Invalid DNS address: %s", wifi_config.sta.dns);
        }
    }

    ESP_LOGI(TAG, "Static IP: %s", wifi_config.sta.ip);
    ESP_LOGI(TAG, "Gateway: %s", wifi_config.sta.gateway);
    ESP_LOGI(TAG, "Netmask: %s", wifi_config.sta.netmask);
    ESP_LOGI(TAG, "DNS: %s", wifi_config.sta.dns);

    return ESP_OK;
}

bool network_wifi_sta_is_connected(void) {
    return sta_connected;
}

esp_err_t network_wifi_sta_reconnect(void) {
    if (wifi_queue == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    if (wifi_queue_send(
            (network_wifi_event_t){
                .type = NETWORK_WIFI_EVENT_STA_RECONNECT,
            },
            100) != pdPASS) {
        ESP_LOGE(TAG, "Failed to request STA reconnect");
        return ESP_ERR_TIMEOUT;
    }

    return ESP_OK;
}

static void stop_fallback_ap(void) {
    if (wifi_config.ap.always_on) {
        return;
    }

    wifi_mode_t mode = WIFI_MODE_NULL;
    esp_err_t ret = esp_wifi_get_mode(&mode);

    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "esp_wifi_get_mode failed: %s", esp_err_to_name(ret));
        return;
    }

    if (mode != WIFI_MODE_APSTA) {
        return;
    }

    ESP_LOGI(TAG, "STA connected, disabling fallback AP");

    ret = esp_wifi_set_mode(WIFI_MODE_STA);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to set STA mode: %s", esp_err_to_name(ret));
        return;
    }
}
