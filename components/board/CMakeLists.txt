idf_component_register(
    SRCS "board_io.c" "board_lcd.c" "board_touch.c" "board_rtc.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_driver_i2c esp_lcd
    PRIV_REQUIRES esp_driver_spi esp_driver_ledc esp_driver_gpio
)
