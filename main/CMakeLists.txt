idf_component_register(
    SRCS "main.c" "display.c" "net.c" "timekeeping.c" "ota.c" "settings.c"
    INCLUDE_DIRS "."
    REQUIRES board clock_ui
    PRIV_REQUIRES esp_wifi esp_netif esp_event nvs_flash esp_http_server app_update esp_timer
)
