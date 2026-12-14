/*
 *  network_http_led.h
 *
 *  Created on: 15 Nov 2026
 *  Author: jochman03
 */

#ifndef NETWORK_HTTP_LED_H
#define NETWORK_HTTP_LED_H

#include "esp_err.h"
#include "esp_http_server.h"

esp_err_t network_http_led_register(httpd_handle_t http_handle);

#endif // NETWORK_HTTP_LED_H