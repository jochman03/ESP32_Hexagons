/*
 *  network_http_maintenance.h
 *
 *  Created on: 14 Dec 2026
 *  Author: jochman03
 */

#ifndef NETWORK_HTTP_MAINTENANCE_H
#define NETWORK_HTTP_MAINTENANCE_H

#include "esp_err.h"
#include "esp_http_server.h"

esp_err_t network_http_maintenance_register(httpd_handle_t http_handle);

#endif // NETWORK_HTTP_MAINTENANCE_H