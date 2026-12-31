/*
 * Copyright (c) 2026 The FINCH CubeSat Project Flight Software Contributors
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Register access to an SCCB/I2C device behind the UART to I2C bridge in tool/uart_i2c_bridge.
 *
 * All functions must be called from a thread. They return 0 on success or:
 *   -ETIMEDOUT  the bridge did not reply
 *   -EIO        the device did not acknowledge
 *   -EBUSY      the bridge timed out on the I2C bus
 *   -EBADMSG    the bridge rejected the request, or its reply was malformed
 */

#ifndef FINCH_SCCB_UART_H_
#define FINCH_SCCB_UART_H_

#include <stdbool.h>
#include <stdint.h>

#include <zephyr/device.h>
#include <zephyr/devicetree.h>

struct sccb_uart_dt_spec {
	/* UART connected to the bridge */
	const struct device *uart;
	/* 7-bit device address */
	uint8_t addr;
};

/* The UART is the finch,sccb-uart chosen node; the address is the device node's reg property. */
#define SCCB_UART_DT_SPEC_GET(node_id)                                                             \
	{                                                                                          \
		.uart = DEVICE_DT_GET(DT_CHOSEN(finch_sccb_uart)), .addr = DT_REG_ADDR(node_id)    \
	}

#define SCCB_UART_DT_SPEC_INST_GET(inst) SCCB_UART_DT_SPEC_GET(DT_DRV_INST(inst))

static inline bool sccb_uart_is_ready_dt(const struct sccb_uart_dt_spec *spec)
{
	return device_is_ready(spec->uart);
}

int sccb_uart_reg_write_byte_dt(const struct sccb_uart_dt_spec *spec, uint8_t reg, uint8_t value);

int sccb_uart_reg_read_byte_dt(const struct sccb_uart_dt_spec *spec, uint8_t reg, uint8_t *value);

/* Sets the bits selected by mask to those in value. Not atomic with respect to other writers. */
int sccb_uart_reg_update_byte_dt(const struct sccb_uart_dt_spec *spec, uint8_t reg, uint8_t mask,
				 uint8_t value);

#endif /* FINCH_SCCB_UART_H_ */
