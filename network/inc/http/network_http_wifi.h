/*
 *  network_http_wifi.h
 *
 *  Created on: 24 Nov 2026
 *  Author: jochman03
 */

#ifndef NETWORK_HTTP_WIFI_H
#define NETWORK_HTTP_WIFI_H

#include "esp_err.h"
#include "esp_http_server.h"

esp_err_t network_http_wifi_register(httpd_handle_t http_handle);

#endif