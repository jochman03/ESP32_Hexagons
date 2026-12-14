/*
 *  network_http_json.h
 *
 *  Created on: 15 Nov 2026
 *  Author: jochman03
 */

#ifndef NETWORK_HTTP_JSON_H
#define NETWORK_HTTP_JSON_H

#include "cJSON.h"
#include "esp_err.h"
#include "esp_http_server.h"

esp_err_t network_http_json_receive(httpd_req_t* req, cJSON** root);
esp_err_t network_http_json_send(httpd_req_t* req, const cJSON* root);
esp_err_t network_http_json_send_ok(httpd_req_t* req);

#endif // NETWORK_HTTP_JSON_H
