cmake_minimum_required(VERSION 3.13)

set(PICO_BOARD pinbot_cm5)
set(PICO_BOARD_HEADER_DIRS ${CMAKE_CURRENT_LIST_DIR}/boards)

if(NOT DEFINED ENV{PICO_SDK_PATH})
    message(FATAL_ERROR "PICO_SDK_PATH is not set, see README.md")
endif()
include($ENV{PICO_SDK_PATH}/pico_sdk_init.cmake)

project(pinbot_sw_examples C CXX ASM)
set(CMAKE_C_STANDARD 11)
pico_sdk_init()

add_subdirectory(blink)
add_subdirectory(console)
