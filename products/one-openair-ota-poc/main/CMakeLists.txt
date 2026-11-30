idf_component_register(
    SRCS "main.cpp"
         "arduino_config.cpp"
         "ext_watchdog.cpp"
         "poc_display.cpp"
         "poc_epaper.cpp"
         "poc_fonts.c"
         "poc_sensors.cpp"
         "wifi_sta.cpp"
    INCLUDE_DIRS "."
    REQUIRES airgradient-common
             airgradient-config
             airgradient-gpio
             airgradient-ota
             airgradient-sensors
             airgradient-serial
             airgradient-watchdog
             airgradient-wifi
             app_update
             esp_app_format
             esp_driver_gpio
             esp_driver_i2c
             esp_driver_spi
             esp_timer
             esp_driver_uart
             esp_event
             esp_netif
             esp_system
             esp_wifi
             json
             nvs_flash
             sensirion-gas-index-algorithm
             spiffs
             u8g2
)
