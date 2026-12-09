idf_component_register(
    SRCS "main.cpp" "board/ooa_board.cpp" "led/ooa_rmt_led_bar.cpp" "led/ooa_led_service.cpp"
         "display/ooa_display_service.cpp" "display/ooa_refresh_policy.cpp" "display/ooa_ledc_frontlight.cpp"
         "display/screens/ooa_home_screen.cpp" "ui/ooa_ui_manager.cpp" "ui/ooa_ui_model.cpp" "ui/ooa_trend.cpp"
         "sensor/ooa_gas_sampler.cpp" "sensor/ooa_sensor_producer.cpp"
         "ooa_orchestrator.cpp" "ooa_settings.cpp" "touch/ooa_touch_service.cpp"
    PRIV_INCLUDE_DIRS "."
    PRIV_REQUIRES airgradient-config nvs_flash airgradient-common airgradient-gpio airgradient-sensors airgradient-serial airgradient-watchdog
                  airgradient-touch airgradient-display u8g2 efuse esp_driver_i2c esp_driver_spi esp_driver_ledc
)
