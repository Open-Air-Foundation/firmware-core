idf_component_register(
    SRCS "drivers/ssd1680.cpp"
    INCLUDE_DIRS "hal" "drivers"
    REQUIRES esp_driver_spi esp_driver_gpio
    PRIV_REQUIRES esp_timer freertos heap
)
