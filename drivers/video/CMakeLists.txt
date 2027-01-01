# Copyright (c) 2026 The FINCH CubeSat Project Flight Software Contributors
# SPDX-License-Identifier: Apache-2.0

zephyr_library()
zephyr_library_sources(
  finch_ov7670.c
  sccb_uart.c
)
# Private Zephyr headers: video_ctrls.h and video_device.h
zephyr_library_include_directories(${ZEPHYR_BASE}/drivers/video)
