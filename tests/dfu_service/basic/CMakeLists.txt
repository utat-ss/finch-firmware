# Copyright (c) 2026 The FINCH CubeSat Project Flight Software Contributors
# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})

project(dfu_service)

target_sources(app PRIVATE src/main.c)

# The host libc only exposes the htobe32()-style helpers libcsp uses under
# _DEFAULT_SOURCE, which breaks Zephyr's POSIX layer if defined globally.
target_compile_definitions(csp PRIVATE _DEFAULT_SOURCE)
