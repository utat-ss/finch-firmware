/*
 * Copyright (c) 2026 The FINCH CubeSat Project Flight Software Contributors
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* UART to I2C bridge for the Raspberry Pi Pico. See README.md for the protocol. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "hardware/i2c.h"
#include "hardware/uart.h"
#include "pico/stdlib.h"

#define BRIDGE_UART   uart0
#define UART_TX_PIN   0
#define UART_RX_PIN   1
#define UART_BAUDRATE 115200

#define BRIDGE_I2C     i2c0
#define I2C_SDA_PIN    4
#define I2C_SCL_PIN    5
#define I2C_BAUDRATE   100000
#define I2C_TIMEOUT_US 10000

/* Marker bytes inside a payload are sent as FRAME_ESC, byte ^ FRAME_ESC_XOR. */
#define FRAME_START   0xFA
#define FRAME_END     0xFB
#define FRAME_ESC     0xFC
#define FRAME_ESC_XOR 0x20

#define MAX_PAYLOAD 32
#define I2C_READ_BIT 0x01

enum bridge_status {
	STATUS_OK = 0x00,
	STATUS_NACK = 0x01,
	STATUS_TIMEOUT = 0x02,
	STATUS_BAD_FRAME = 0x03,
};

struct frame_parser {
	uint8_t payload[MAX_PAYLOAD];
	size_t len;
	bool in_frame;
	bool escaped;
	bool overflow;
};

/* Returns true when a complete frame is available in the parser. */
static bool parser_feed(struct frame_parser *p, uint8_t byte)
{
	/* START is never valid inside a payload, so it always resynchronizes. */
	if (byte == FRAME_START) {
		p->len = 0;
		p->in_frame = true;
		p->escaped = false;
		p->overflow = false;
		return false;
	}

	if (!p->in_frame) {
		return false;
	}

	if (byte == FRAME_END) {
		p->in_frame = false;
		return true;
	}

	if (byte == FRAME_ESC) {
		p->escaped = true;
		return false;
	}

	if (p->escaped) {
		byte ^= FRAME_ESC_XOR;
		p->escaped = false;
	}

	if (p->len == MAX_PAYLOAD) {
		p->overflow = true;
		return false;
	}

	p->payload[p->len++] = byte;
	return false;
}

static void send_escaped(uint8_t byte)
{
	if (byte == FRAME_START || byte == FRAME_END || byte == FRAME_ESC) {
		uart_putc_raw(BRIDGE_UART, FRAME_ESC);
		byte ^= FRAME_ESC_XOR;
	}
	uart_putc_raw(BRIDGE_UART, byte);
}

static void send_reply(enum bridge_status status, const uint8_t *data, size_t len)
{
	uart_putc_raw(BRIDGE_UART, FRAME_START);
	send_escaped(status);
	for (size_t i = 0; i < len; i++) {
		send_escaped(data[i]);
	}
	uart_putc_raw(BRIDGE_UART, FRAME_END);
}

static void bridge_i2c_init(void)
{
	i2c_init(BRIDGE_I2C, I2C_BAUDRATE);
	gpio_set_function(I2C_SDA_PIN, GPIO_FUNC_I2C);
	gpio_set_function(I2C_SCL_PIN, GPIO_FUNC_I2C);
	gpio_pull_up(I2C_SDA_PIN);
	gpio_pull_up(I2C_SCL_PIN);
}

/* Each frame is one I2C transaction, always terminated by a STOP. */
static void handle_frame(const struct frame_parser *p)
{
	uint8_t rx[MAX_PAYLOAD];
	size_t rx_len = 0;
	int ret;

	if (p->overflow || p->escaped || p->len < 2) {
		send_reply(STATUS_BAD_FRAME, NULL, 0);
		return;
	}

	uint8_t addr = p->payload[0] >> 1;

	if (p->payload[0] & I2C_READ_BIT) {
		rx_len = p->payload[1];
		if (p->len != 2 || rx_len == 0 || rx_len > sizeof(rx)) {
			send_reply(STATUS_BAD_FRAME, NULL, 0);
			return;
		}
		ret = i2c_read_timeout_us(BRIDGE_I2C, addr, rx, rx_len, false, I2C_TIMEOUT_US);
	} else {
		ret = i2c_write_timeout_us(BRIDGE_I2C, addr, &p->payload[1], p->len - 1, false,
					   I2C_TIMEOUT_US);
	}

	if (ret == PICO_ERROR_TIMEOUT) {
		/* The controller may be stuck mid-transfer, so reset it. */
		bridge_i2c_init();
		send_reply(STATUS_TIMEOUT, NULL, 0);
	} else if (ret < 0) {
		send_reply(STATUS_NACK, NULL, 0);
	} else {
		send_reply(STATUS_OK, rx, rx_len);
	}
}

int main(void)
{
	struct frame_parser parser = {0};

	uart_init(BRIDGE_UART, UART_BAUDRATE);
	gpio_set_function(UART_TX_PIN, GPIO_FUNC_UART);
	gpio_set_function(UART_RX_PIN, GPIO_FUNC_UART);
	gpio_pull_up(UART_RX_PIN);

	bridge_i2c_init();

	while (true) {
		if (parser_feed(&parser, uart_getc(BRIDGE_UART))) {
			handle_frame(&parser);
		}
	}
}
