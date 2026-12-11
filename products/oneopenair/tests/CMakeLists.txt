set(U8G2_DIR "${AIRGRADIENT_REPO_ROOT}/components/u8g2")
file(GLOB U8G2_SOURCES CONFIGURE_DEPENDS "${U8G2_DIR}/src/*.c")
add_library(oneopenair_test_u8g2 STATIC ${U8G2_SOURCES}
    "${U8G2_DIR}/fonts/u8g2_font_helvB08_tf.c"
    "${U8G2_DIR}/fonts/u8g2_font_helvB12_tf.c"
    "${U8G2_DIR}/fonts/u8g2_font_helvR08_tr.c"
    "${U8G2_DIR}/fonts/u8g2_font_logisoso16_tr.c"
    "${U8G2_DIR}/fonts/u8g2_font_logisoso24_tr.c"
    "${U8G2_DIR}/fonts/u8g2_font_logisoso38_tn.c"
    "${U8G2_DIR}/fonts/u8g2_font_logisoso58_tn.c"
)
target_include_directories(oneopenair_test_u8g2 PUBLIC "${U8G2_DIR}/src")

add_executable(oneopenair_orchestrator_tests
    ooa_settings.tests.cpp
    ../main/ooa_settings.cpp
    ooa_board_identity.tests.cpp
    ooa_display_service.tests.cpp
    ooa_refresh_policy.tests.cpp
    ooa_led_service.tests.cpp
    ooa_orchestrator.tests.cpp
    ooa_sensor_producer.tests.cpp
    ooa_touch_service.tests.cpp
    ooa_ui_manager.tests.cpp
    ooa_ui_model.tests.cpp
    ooa_trend.tests.cpp
    ../main/led/ooa_led_service.cpp
    ../main/ui/ooa_ui_manager.cpp
    ../main/ui/ooa_ui_model.cpp
    ../main/ui/ooa_trend.cpp
    ../main/display/screens/ooa_home_screen.cpp
    ../main/display/ooa_display_service.cpp
    ../main/display/ooa_refresh_policy.cpp
    ../main/sensor/ooa_gas_sampler.cpp
    ../main/ooa_orchestrator.cpp
    ../main/sensor/ooa_sensor_producer.cpp
    ../main/touch/ooa_touch_service.cpp
    "${AIRGRADIENT_REPO_ROOT}/components/airgradient-common/air_quality.cpp"
)
target_compile_features(oneopenair_orchestrator_tests PRIVATE cxx_std_20)
target_include_directories(oneopenair_orchestrator_tests PRIVATE ../main
    "${AIRGRADIENT_REPO_ROOT}/components/airgradient-config/hal"
    "${AIRGRADIENT_REPO_ROOT}/components/airgradient-wifi/tests"
    "${AIRGRADIENT_REPO_ROOT}/components/airgradient-display/hal"
    "${AIRGRADIENT_REPO_ROOT}/components/airgradient-sensors"
    "${AIRGRADIENT_REPO_ROOT}/components/airgradient-touch/hal"
    "${AIRGRADIENT_REPO_ROOT}/components/airgradient-gpio/hal"
    "${AIRGRADIENT_REPO_ROOT}/components/sensirion-gas-index-algorithm"
)
target_link_libraries(oneopenair_orchestrator_tests PRIVATE
    airgradient_common_rtos_test_support
    sensors_test_support
    oneopenair_test_u8g2
    Catch2::Catch2WithMain
)
catch_discover_tests(oneopenair_orchestrator_tests)
