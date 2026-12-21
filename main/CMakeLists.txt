idf_component_register(
    SRCS "main.c" "cloud.c" "sensors.c" "screen.c" "control.c"
    INCLUDE_DIRS "."
    PRIV_REQUIRES esp_driver_gpio esp_driver_spi esp_timer esp_wifi esp_netif esp_event nvs_flash mqtt mbedtls lwip
)
