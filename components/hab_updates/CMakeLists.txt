idf_component_register(
    SRCS "hab_updates.c" "hab_ota.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_event esp_http_server
    PRIV_REQUIRES hab_settings_store hab_wifi_setup hab_net_fetch app_update esp_https_ota esp_http_client
                  esp_timer json mbedtls
)
