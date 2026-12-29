idf_component_register(
    SRCS "hab_wifi.c" "dns_server.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_event esp_wifi
    PRIV_REQUIRES hab_settings_store esp_netif esp_timer lwip
)
