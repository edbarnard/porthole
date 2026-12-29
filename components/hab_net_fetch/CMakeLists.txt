idf_component_register(
    SRCS "hab_net_fetch.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES esp_http_client mbedtls esp_hw_support heap
)
