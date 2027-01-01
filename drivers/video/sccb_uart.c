/*
 * Copyright (c) 2026 The FINCH CubeSat Project Flight Software Contributors
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <stddef.h>

#include <zephyr/drivers/uart.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/util.h>

#include <finch/sccb_uart/sccb_uart.h>

/* The protocol below mirrors tool/uart_i2c_bridge/main.c and must be kept in sync with it. */
#define FRAME_START   0xFA
#define FRAME_END     0xFB
#define FRAME_ESC     0xFC
#define FRAME_ESC_XOR 0x20

#define STATUS_OK          0x00
#define STATUS_NACK        0x01
#define STATUS_I2C_TIMEOUT 0x02

#define I2C_READ_BIT 0x01

/* Longer than the bridge's own 10 ms I2C timeout, so that it can report one. */
#define REPLY_TIMEOUT_MS 50
#define POLL_INTERVAL_US 100

static K_MUTEX_DEFINE(bridge_lock);

static void send_frame(const struct device *uart, const uint8_t *payload, size_t len)
{
	uart_poll_out(uart, FRAME_START);
	for (size_t i = 0; i < len; i++) {
		uint8_t byte = payload[i];

		if (byte == FRAME_START || byte == FRAME_END || byte == FRAME_ESC) {
			uart_poll_out(uart, FRAME_ESC);
			byte ^= FRAME_ESC_XOR;
		}
		uart_poll_out(uart, byte);
	}
	uart_poll_out(uart, FRAME_END);
}

/* Receives one frame, whose payload must be exactly len bytes unless it is an error status. */
static int receive_reply(const struct device *uart, uint8_t *payload, size_t len)
{
	k_timepoint_t deadline = sys_timepoint_calc(K_MSEC(REPLY_TIMEOUT_MS));
	bool in_frame = false;
	bool escaped = false;
	size_t count = 0;
	uint8_t byte;

	while (true) {
		if (uart_poll_in(uart, &byte) != 0) {
			if (sys_timepoint_expired(deadline)) {
				return -ETIMEDOUT;
			}
			k_usleep(POLL_INTERVAL_US);
			continue;
		}

		if (byte == FRAME_START) {
			in_frame = true;
			escaped = false;
			count = 0;
		} else if (!in_frame) {
			continue;
		} else if (byte == FRAME_END) {
			break;
		} else if (byte == FRAME_ESC) {
			escaped = true;
		} else {
			if (escaped) {
				byte ^= FRAME_ESC_XOR;
				escaped = false;
			}
			if (count < len) {
				payload[count] = byte;
			}
			count++;
		}
	}

	if (count == 0 || escaped) {
		return -EBADMSG;
	}

	switch (payload[0]) {
	case STATUS_OK:
		return count == len ? 0 : -EBADMSG;
	case STATUS_NACK:
		return -EIO;
	case STATUS_I2C_TIMEOUT:
		return -EBUSY;
	default:
		return -EBADMSG;
	}
}

/* Runs one I2C transaction. The reply is a status byte followed by any data read. */
static int transact(const struct device *uart, const uint8_t *request, size_t request_len,
		    uint8_t *reply, size_t reply_len)
{
	uint8_t stale;

	/* Drop leftovers, such as a reply that arrived after its timeout */
	while (uart_poll_in(uart, &stale) == 0) {
	}

	send_frame(uart, request, request_len);
	return receive_reply(uart, reply, reply_len);
}

int sccb_uart_reg_write_byte_dt(const struct sccb_uart_dt_spec *spec, uint8_t reg, uint8_t value)
{
	const uint8_t request[] = {spec->addr << 1, reg, value};
	uint8_t status;
	int ret;

	k_mutex_lock(&bridge_lock, K_FOREVER);
	ret = transact(spec->uart, request, sizeof(request), &status, sizeof(status));
	k_mutex_unlock(&bridge_lock);

	return ret;
}

int sccb_uart_reg_read_byte_dt(const struct sccb_uart_dt_spec *spec, uint8_t reg, uint8_t *value)
{
	/* SCCB has no repeated start, so select the register and read it in two transactions */
	const uint8_t select[] = {spec->addr << 1, reg};
	const uint8_t read[] = {(spec->addr << 1) | I2C_READ_BIT, sizeof(*value)};
	uint8_t reply[2];
	int ret;

	k_mutex_lock(&bridge_lock, K_FOREVER);
	ret = transact(spec->uart, select, sizeof(select), reply, 1);
	if (ret == 0) {
		ret = transact(spec->uart, read, sizeof(read), reply, sizeof(reply));
	}
	k_mutex_unlock(&bridge_lock);

	if (ret == 0) {
		*value = reply[1];
	}
	return ret;
}

int sccb_uart_reg_update_byte_dt(const struct sccb_uart_dt_spec *spec, uint8_t reg, uint8_t mask,
				 uint8_t value)
{
	uint8_t old_value;
	uint8_t new_value;
	int ret;

	ret = sccb_uart_reg_read_byte_dt(spec, reg, &old_value);
	if (ret < 0) {
		return ret;
	}

	new_value = (old_value & ~mask) | (value & mask);
	if (new_value == old_value) {
		return 0;
	}

	return sccb_uart_reg_write_byte_dt(spec, reg, new_value);
}
