idf_component_register(
    SRCS "main.cpp" "board/board.cpp" "orchestrator.cpp" "sensor_producer.cpp"
    PRIV_REQUIRES airgradient-common airgradient-gpio airgradient-serial airgradient-watchdog
                  efuse esp_driver_i2c esp_driver_spi
)
