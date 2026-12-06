cmake_minimum_required(VERSION 3.16)

set(AG_COMPONENTS "${CMAKE_CURRENT_LIST_DIR}/../../components")
set(EXTRA_COMPONENT_DIRS
    "${AG_COMPONENTS}/airgradient-common"
    "${AG_COMPONENTS}/airgradient-gpio"
    "${AG_COMPONENTS}/airgradient-serial"
    "${AG_COMPONENTS}/airgradient-watchdog"
)
set(COMPONENTS main)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(airgradient-oneopenair)
