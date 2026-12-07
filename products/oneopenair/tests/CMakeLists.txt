add_executable(oneopenair_orchestrator_tests
    ooa_board_identity.tests.cpp
    ooa_led_service.tests.cpp
    ooa_orchestrator.tests.cpp
    ooa_sensor_producer.tests.cpp
    ooa_touch_service.tests.cpp
    ../main/led/ooa_led_service.cpp
    ../main/ooa_orchestrator.cpp
    ../main/ooa_sensor_producer.cpp
    ../main/touch/ooa_touch_service.cpp
)
target_include_directories(oneopenair_orchestrator_tests PRIVATE ../main
    "${AIRGRADIENT_REPO_ROOT}/components/airgradient-sensors"
    "${AIRGRADIENT_REPO_ROOT}/components/airgradient-touch/hal"
    "${AIRGRADIENT_REPO_ROOT}/components/airgradient-gpio/hal"
    "${AIRGRADIENT_REPO_ROOT}/components/sensirion-gas-index-algorithm"
)
target_link_libraries(oneopenair_orchestrator_tests PRIVATE
    airgradient_common_rtos_test_support
    Catch2::Catch2WithMain
)
catch_discover_tests(oneopenair_orchestrator_tests)
