// Over-the-air updates.
//
//   GET  /      -> JSON status (project, version, running partition, uptime, memory)
//   POST /ota   -> raw .bin body, header "X-OTA-Token: <CONFIG_CLOCK_OTA_TOKEN>"
//
// The upload is written to the inactive app slot and booted. With
// CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE the new image starts "pending verify":
// ota_confirm_when_healthy() marks it good only once the UI is running and Wi-Fi
// is connected (proving the next update can still be delivered). If that doesn't
// happen within 90 s, or the image crashes first, the bootloader reverts to the
// previous firmware.
#include "app.h"

#include <stdlib.h>
#include <string.h>
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "ota";

#define HEALTH_TIMEOUT_MS 90000
#define RECV_CHUNK 4096

static esp_err_t status_get(httpd_req_t *req)
{
    const esp_app_desc_t *app = esp_app_get_description();
    const esp_partition_t *running = esp_ota_get_running_partition();
    // Memory in KB. "internal" is the fast on-chip RAM; when it runs low, allocations
    // (LVGL's scratch buffers included) spill into the much slower PSRAM.
    const uint32_t in = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    char body[384];
    snprintf(body, sizeof(body),
             "{\"project\":\"%s\",\"version\":\"%s\",\"idf\":\"%s\",\"partition\":\"%s\",\"uptime_s\":%lld,"
             "\"internal_kb\":{\"free\":%u,\"min_free\":%u,\"largest\":%u},"
             "\"psram_kb\":{\"free\":%u,\"min_free\":%u}}\n",
             app->project_name, app->version, app->idf_ver, running->label, esp_timer_get_time() / 1000000,
             (unsigned)(heap_caps_get_free_size(in) / 1024), (unsigned)(heap_caps_get_minimum_free_size(in) / 1024),
             (unsigned)(heap_caps_get_largest_free_block(in) / 1024),
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
             (unsigned)(heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM) / 1024));
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, body);
}

static void restart_task(void *arg)
{
    vTaskDelay(pdMS_TO_TICKS(500));  // let the HTTP response go out
    esp_restart();
}

static esp_err_t ota_post(httpd_req_t *req)
{
    char token[96] = {0};
    if (httpd_req_get_hdr_value_str(req, "X-OTA-Token", token, sizeof(token)) != ESP_OK ||
        strcmp(token, CONFIG_CLOCK_OTA_TOKEN) != 0) {
        httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "bad token");
        return ESP_FAIL;
    }

    const esp_partition_t *target = esp_ota_get_next_update_partition(NULL);
    if (!target || req->content_len == 0 || req->content_len > target->size) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "missing or oversized image");
        return ESP_FAIL;
    }
    ESP_LOGI(TAG, "Receiving %u bytes into %s", (unsigned)req->content_len, target->label);

    esp_ota_handle_t ota;
    esp_err_t err = esp_ota_begin(target, OTA_WITH_SEQUENTIAL_WRITES, &ota);
    if (err != ESP_OK) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, esp_err_to_name(err));
        return ESP_FAIL;
    }

    char *buf = malloc(RECV_CHUNK);
    size_t remaining = req->content_len;
    while (remaining > 0 && err == ESP_OK) {
        int n = httpd_req_recv(req, buf, remaining < RECV_CHUNK ? remaining : RECV_CHUNK);
        if (n == HTTPD_SOCK_ERR_TIMEOUT) {
            continue;
        }
        if (n <= 0) {
            err = ESP_FAIL;
            break;
        }
        err = esp_ota_write(ota, buf, n);
        remaining -= n;
    }
    free(buf);

    if (err != ESP_OK) {
        esp_ota_abort(ota);
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "upload failed");
        return ESP_FAIL;
    }
    err = esp_ota_end(ota);  // verifies the image checksum
    if (err != ESP_OK) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "image failed validation");
        return ESP_FAIL;
    }

    // Refuse images built from a different project (e.g. a stray example).
    esp_app_desc_t incoming;
    if (esp_ota_get_partition_description(target, &incoming) != ESP_OK ||
        strcmp(incoming.project_name, esp_app_get_description()->project_name) != 0) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "image is not this project");
        return ESP_FAIL;
    }

    ESP_ERROR_CHECK(esp_ota_set_boot_partition(target));
    char msg[160];  // project (32) + version (32) + partition label (16) + text
    snprintf(msg, sizeof(msg), "OK: %s %s written to %s, rebooting\n", incoming.project_name, incoming.version,
             target->label);
    httpd_resp_sendstr(req, msg);
    ESP_LOGI(TAG, "%s", msg);
    xTaskCreate(restart_task, "restart", 2048, NULL, 5, NULL);
    return ESP_OK;
}

void ota_server_start(void)
{
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.recv_wait_timeout = 10;
    httpd_handle_t server;
    ESP_ERROR_CHECK(httpd_start(&server, &cfg));

    static const httpd_uri_t status = {.uri = "/", .method = HTTP_GET, .handler = status_get};
    httpd_register_uri_handler(server, &status);

    if (strlen(CONFIG_CLOCK_OTA_TOKEN) == 0) {
        ESP_LOGW(TAG, "CONFIG_CLOCK_OTA_TOKEN empty: OTA uploads disabled");
        return;
    }
    static const httpd_uri_t upload = {.uri = "/ota", .method = HTTP_POST, .handler = ota_post};
    httpd_register_uri_handler(server, &upload);
}

static void health_task(void *arg)
{
    if (net_wait_connected(HEALTH_TIMEOUT_MS)) {
        esp_ota_mark_app_valid_cancel_rollback();
        ESP_LOGI(TAG, "New firmware confirmed");
    } else {
        ESP_LOGE(TAG, "No network within %d s; rolling back", HEALTH_TIMEOUT_MS / 1000);
        esp_ota_mark_app_invalid_rollback_and_reboot();
    }
    vTaskDelete(NULL);
}

void ota_confirm_when_healthy(void)
{
    esp_ota_img_states_t state;
    if (esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) == ESP_OK &&
        state == ESP_OTA_IMG_PENDING_VERIFY) {
        ESP_LOGI(TAG, "First boot of new firmware; verifying");
        xTaskCreate(health_task, "ota_health", 3072, NULL, 3, NULL);
    }
}
