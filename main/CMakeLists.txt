idf_component_register(
    SRCS "main.c" "display.c" "net.c" "timekeeping.c" "ota.c" "settings.c" "radar_fetch.c" "weather_fetch.c" "update.c"
         "web.c" "dns_server.c"
    INCLUDE_DIRS "."
    REQUIRES board clock_ui
    PRIV_REQUIRES esp_wifi esp_netif esp_event nvs_flash esp_http_server app_update esp_timer
                 esp_http_client esp_https_ota esp-tls mbedtls json lwip
)
