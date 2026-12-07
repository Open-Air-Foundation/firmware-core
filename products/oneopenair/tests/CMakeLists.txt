add_executable(oneopenair_orchestrator_tests
    board_identity.tests.cpp
    led_service.tests.cpp
    orchestrator.tests.cpp
    sensor_producer.tests.cpp
    ../main/led/led_service.cpp
    ../main/orchestrator.cpp
    ../main/sensor_producer.cpp
)
target_include_directories(oneopenair_orchestrator_tests PRIVATE ../main
    "${AIRGRADIENT_REPO_ROOT}/components/airgradient-sensors"
    "${AIRGRADIENT_REPO_ROOT}/components/sensirion-gas-index-algorithm"
)
target_link_libraries(oneopenair_orchestrator_tests PRIVATE
    airgradient_common_rtos_test_support
    Catch2::Catch2WithMain
)
catch_discover_tests(oneopenair_orchestrator_tests)
