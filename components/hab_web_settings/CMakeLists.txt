idf_component_register(
    SRCS "hab_web.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_event esp_http_server
    PRIV_REQUIRES hab_settings_store hab_wifi_setup hab_updates app_update esp_app_format esp_timer mbedtls
)
