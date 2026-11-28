# Copyright (c) 2026 The FINCH CubeSat Project Flight Software Contributors
# SPDX-License-Identifier: Apache-2.0

zephyr_sources_ifdef(CONFIG_FINCH_SPI_NOR_READY spi_nor_ready.c)
zephyr_sources_ifdef(CONFIG_FINCH_SPI_NOR_ULBPR spi_nor_ulbpr.c)
