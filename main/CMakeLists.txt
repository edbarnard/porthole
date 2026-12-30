idf_component_register(
    SRCS "main.c" "screens.c" "settings.c" "web_porthole.c" "radar_fetch.c" "weather_fetch.c"
    INCLUDE_DIRS "."
    REQUIRES hab_board clock_ui
    PRIV_REQUIRES hab_board_waveshare_s3_lcd_2_1 hab_settings_store hab_wifi_setup hab_web_settings hab_updates hab_timekeeping hab_net_fetch
                  esp_app_format esp_event esp_timer esp_http_client esp_http_server json
)
