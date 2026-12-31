# Copyright (c) 2026 The FINCH CubeSat Project Flight Software Contributors
# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.13)

if(NOT DEFINED PICO_BOARD)
  set(PICO_BOARD pico2)
endif()

# Stop before project(): otherwise CMake caches the host compiler and later configures keep using it.
if(NOT EXISTS "$ENV{PICO_SDK_PATH}/external/pico_sdk_import.cmake")
  message(FATAL_ERROR "Set the PICO_SDK_PATH environment variable to the absolute path of your pico-sdk checkout (currently '$ENV{PICO_SDK_PATH}')")
endif()
include($ENV{PICO_SDK_PATH}/external/pico_sdk_import.cmake)

project(uart_i2c_bridge C CXX ASM)
set(CMAKE_C_STANDARD 11)
pico_sdk_init()

add_executable(uart_i2c_bridge main.c)
target_compile_options(uart_i2c_bridge PRIVATE -Wall -Wextra)
target_link_libraries(uart_i2c_bridge pico_stdlib hardware_uart hardware_i2c)

# The UART carries bridge frames only, so keep stdio off it.
pico_enable_stdio_uart(uart_i2c_bridge 0)
pico_enable_stdio_usb(uart_i2c_bridge 0)

pico_add_extra_outputs(uart_i2c_bridge)
