idf_component_register(
    SRCS "main.cpp" "board/board.cpp" "led/rmt_led_bar.cpp" "led/led_service.cpp"
         "orchestrator.cpp" "sensor_producer.cpp"
    PRIV_INCLUDE_DIRS "."
    PRIV_REQUIRES airgradient-common airgradient-gpio airgradient-sensors airgradient-serial airgradient-watchdog
                  efuse esp_driver_i2c esp_driver_spi
)
