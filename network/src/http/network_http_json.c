#include <stdlib.h>

#include "cJSON.h"
#include "esp_err.h"
#include "esp_http_server.h"

#include "network_http_json.h"

#define HTTP_JSON_MAX_BODY_SIZE 4096U

esp_err_t network_http_json_receive(httpd_req_t* req, cJSON** root) {
    if (req == NULL || root == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    *root = NULL;

    size_t body_size = req->content_len;

    if (body_size == 0) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Empty JSON body");
        return ESP_FAIL;
    }

    if (body_size > HTTP_JSON_MAX_BODY_SIZE) {
        httpd_resp_send_custom_err(req, "413 Payload Too Large", "JSON body too large");
        return ESP_FAIL;
    }

    char* body = malloc(body_size + 1U);
    if (body == NULL) {
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }

    size_t offset = 0;

    while (offset < body_size) {
        int received = httpd_req_recv(req, body + offset, body_size - offset);

        if (received <= 0) {
            free(body);

            if (received == HTTPD_SOCK_ERR_TIMEOUT) {
                httpd_resp_send_408(req);
            } else if (received == 0) {
                httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Incomplete JSON body");
            }
            return ESP_FAIL;
        }

        offset += (size_t)received;
    }

    body[body_size] = '\0';

    *root = cJSON_Parse(body);
    free(body);

    if (*root == NULL || !cJSON_IsObject(*root)) {
        cJSON_Delete(*root);
        *root = NULL;

        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid JSON object");
        return ESP_FAIL;
    }

    return ESP_OK;
}

esp_err_t network_http_json_send(httpd_req_t* req, const cJSON* root) {
    if (req == NULL || root == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    char* json = cJSON_PrintUnformatted(root);
    if (json == NULL) {
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }

    esp_err_t ret = httpd_resp_set_type(req, "application/json");
    if (ret == ESP_OK) {
        ret = httpd_resp_sendstr(req, json);
    }
    cJSON_free(json);
    return ret;
}

esp_err_t network_http_json_send_ok(httpd_req_t* req) {
    cJSON* root = cJSON_CreateObject();
    if (root == NULL) {
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }

    if (cJSON_AddStringToObject(root, "status", "ok") == NULL) {
        cJSON_Delete(root);
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }

    esp_err_t ret = network_http_json_send(req, root);
    cJSON_Delete(root);
    return ret;
}
