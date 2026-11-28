/*
 * Copyright (c) 2026 The FINCH CubeSat Project Flight Software Contributors
 * SPDX-License-Identifier: Apache-2.0
 */

#define DT_DRV_COMPAT jedec_spi_nor

#include <errno.h>
#include <stdint.h>
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/drivers/spi.h>
#include <zephyr/init.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/util.h>

LOG_MODULE_REGISTER(finch_spi_nor_ready, CONFIG_FLASH_LOG_LEVEL);

BUILD_ASSERT(CONFIG_FINCH_SPI_NOR_READY_INIT_PRIORITY < CONFIG_SPI_NOR_INIT_PRIORITY,
	     "must run before the spi_nor driver reads the JEDEC ID");

#define SPI_NOR_CMD_RDID 0x9f
#define JEDEC_ID_LEN     3

struct ready_spec {
	struct spi_dt_spec spi;
	uint8_t id[JEDEC_ID_LEN];
};

#define READY_SPEC(inst)                                                                           \
	IF_ENABLED(DT_INST_NODE_HAS_PROP(inst, jedec_id),                                          \
		   ({.spi = SPI_DT_SPEC_INST_GET(inst, SPI_WORD_SET(8)),                           \
		     .id = DT_INST_PROP(inst, jedec_id)},))

static const struct ready_spec ready_specs[] = {DT_INST_FOREACH_STATUS_OKAY(READY_SPEC)};

static int read_id(const struct spi_dt_spec *spec, uint8_t id[JEDEC_ID_LEN])
{
	uint8_t cmd = SPI_NOR_CMD_RDID;
	const struct spi_buf tx_buf = {.buf = &cmd, .len = sizeof(cmd)};
	const struct spi_buf_set tx = {.buffers = &tx_buf, .count = 1};
	struct spi_buf rx_bufs[] = {
		{.buf = NULL, .len = sizeof(cmd)},
		{.buf = id, .len = JEDEC_ID_LEN},
	};
	const struct spi_buf_set rx = {.buffers = rx_bufs, .count = ARRAY_SIZE(rx_bufs)};

	return spi_transceive_dt(spec, &tx, &rx);
}

static int spi_nor_ready_init(void)
{
	int ret = 0;

	for (size_t i = 0; i < ARRAY_SIZE(ready_specs); i++) {
		const struct ready_spec *spec = &ready_specs[i];
		k_timepoint_t end = sys_timepoint_calc(K_MSEC(CONFIG_FINCH_SPI_NOR_READY_TIMEOUT_MS));
		int64_t start = k_uptime_get();
		uint8_t id[JEDEC_ID_LEN] = {0};
		bool ready = false;

		if (!spi_is_ready_dt(&spec->spi)) {
			ret = -ENODEV;
			continue;
		}

		do {
			if (read_id(&spec->spi, id) == 0 && memcmp(id, spec->id, sizeof(id)) == 0) {
				ready = true;
				break;
			}
			k_msleep(1);
		} while (!sys_timepoint_expired(end));

		if (ready) {
			LOG_INF("SPI-NOR answered after %u ms", (unsigned int)(k_uptime_get() - start));
		} else {
			LOG_ERR("SPI-NOR not answering after %u ms (id %02x %02x %02x)",
				CONFIG_FINCH_SPI_NOR_READY_TIMEOUT_MS, id[0], id[1], id[2]);
			ret = -ETIMEDOUT;
		}
	}

	return ret;
}

SYS_INIT(spi_nor_ready_init, POST_KERNEL, CONFIG_FINCH_SPI_NOR_READY_INIT_PRIORITY);
