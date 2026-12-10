cmake_minimum_required(VERSION 3.16)

set(AG_COMPONENTS "${CMAKE_CURRENT_LIST_DIR}/../../components")
set(EXTRA_COMPONENT_DIRS
    "${AG_COMPONENTS}/airgradient-common"
    "${AG_COMPONENTS}/airgradient-config"
    "${AG_COMPONENTS}/airgradient-display"
    "${AG_COMPONENTS}/airgradient-gpio"
    "${AG_COMPONENTS}/airgradient-sensors"
    "${AG_COMPONENTS}/airgradient-touch"
    "${AG_COMPONENTS}/ads1115"
    "${AG_COMPONENTS}/embedded-i2c-scd4x"
    "${AG_COMPONENTS}/sensirion-gas-index-algorithm"
    "${AG_COMPONENTS}/airgradient-serial"
    "${AG_COMPONENTS}/airgradient-watchdog"
    "${AG_COMPONENTS}/u8g2"
)
set(COMPONENTS main)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(airgradient-oneopenair)
