/*
 * Copyright (c) 2026 The FINCH CubeSat Project Flight Software Contributors
 * SPDX-License-Identifier: Apache-2.0
 */

#define DT_DRV_COMPAT jedec_spi_nor

#include <errno.h>
#include <stdint.h>

#include <zephyr/device.h>
#include <zephyr/drivers/spi.h>
#include <zephyr/init.h>
#include <zephyr/sys/util.h>

#define SPI_NOR_CMD_WREN  0x06
#define SPI_NOR_CMD_ULBPR 0x98

#define ULBPR_SPEC(inst)                                                                           \
	IF_ENABLED(DT_INST_PROP(inst, requires_ulbpr), (SPI_DT_SPEC_INST_GET(inst, SPI_WORD_SET(8)),))

static const struct spi_dt_spec ulbpr_specs[] = {DT_INST_FOREACH_STATUS_OKAY(ULBPR_SPEC)};

static int send_cmd(const struct spi_dt_spec *spec, uint8_t cmd)
{
	const struct spi_buf buf = {.buf = &cmd, .len = sizeof(cmd)};
	const struct spi_buf_set tx = {.buffers = &buf, .count = 1};

	return spi_write_dt(spec, &tx);
}

static int spi_nor_ulbpr_init(void)
{
	int ret = 0;

	for (size_t i = 0; i < ARRAY_SIZE(ulbpr_specs); i++) {
		const struct spi_dt_spec *spec = &ulbpr_specs[i];
		int err;

		if (!spi_is_ready_dt(spec)) {
			ret = -ENODEV;
			continue;
		}

		/* SST26 ignores ULBPR unless the write-enable latch is set. */
		err = send_cmd(spec, SPI_NOR_CMD_WREN);
		if (err == 0) {
			err = send_cmd(spec, SPI_NOR_CMD_ULBPR);
		}
		if (err != 0) {
			ret = err;
		}
	}

	return ret;
}

SYS_INIT(spi_nor_ulbpr_init, POST_KERNEL, CONFIG_FINCH_SPI_NOR_ULBPR_INIT_PRIORITY);
