cmake_minimum_required(VERSION 3.16)

set(EXTRA_COMPONENT_DIRS
    "${CMAKE_CURRENT_LIST_DIR}/../../components"
)

# airgradient-ota requires airgradient-ble, which needs NimBLE enabled in
# sdkconfig.defaults.
set(COMPONENTS
    main
    airgradient-common
    airgradient-config
    airgradient-gpio
    airgradient-ota
    airgradient-sensors
    airgradient-serial
    airgradient-ble
    airgradient-watchdog
    airgradient-wifi
    esp-nimble-cpp
    espcoredump
)

# Firmware version reported in the OTA request (current_firmware). Override
# with -DPOC_VERSION=<ver> to build images that differ only in version.
set(POC_VERSION "idf-poc-1" CACHE STRING "PoC firmware version")
string(LENGTH "${POC_VERSION}" POC_VERSION_LEN)
if(POC_VERSION_LEN GREATER 31)
    message(FATAL_ERROR "POC_VERSION exceeds 31 characters: ${POC_VERSION}")
endif()
set(PROJECT_VER "${POC_VERSION}")
message(STATUS "one-openair-ota-poc version: ${PROJECT_VER}")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(airgradient-one-openair-ota-poc)
