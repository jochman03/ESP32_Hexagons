/*
 *  network_wifi.h
 *
 *  Created on: 14 Apr 2026
 *  Author: jochman03
 */

#ifndef NETWORK_WIFI_H
#define NETWORK_WIFI_H

#include "app_config.h"
#include "esp_netif.h"
#include "network_config.h"

esp_err_t network_wifi_init(void);
esp_err_t network_wifi_start(const network_config_wifi_t* cfg);
void network_wifi_reconfigure(void);
esp_err_t network_wifi_sta_reconnect(void);
bool network_wifi_sta_is_connected(void);

esp_netif_t* network_wifi_get_sta_netif(void);

#endif /* NETWORK_WIFI_H */
