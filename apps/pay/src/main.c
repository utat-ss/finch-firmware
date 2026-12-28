/*
 * Copyright (c) 2025 The FINCH CubeSat Project Flight Software Contributors
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <finch/csp/csp.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/drivers/video.h>
#include <finch/cam/cam.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/drivers/uart.h>
#include <csp/drivers/usart.h>
#include <csp/csp.h>

#define CSP_USART DT_CHOSEN(finch_csp_usart)

#define RX_BUF_SIZE 256
#define CSP_KISS_MAX_PAYLOAD (CSP_BUFFER_SIZE - 5)


static uint8_t frame[FRAME_SIZE];
static const struct device *csp_usart = DEVICE_DT_GET(CSP_USART);


LOG_MODULE_REGISTER(pay);

void print_pixels(const uint8_t *buffer, uint32_t width, uint32_t height)
{
	static const char ramp[] = " .:-=+*#%@"; /* dark to bright */
	const uint16_t *pixels = (const uint16_t *)buffer;

	for (uint32_t y = 0; y < height; y += 1) {
		for (uint32_t x = 0; x < width; x += 1) {
			/* the camera sends the high byte of each pixel first */
			uint16_t p = sys_be16_to_cpu(pixels[y * width + x]);
			uint32_t r = ((p >> 11) & 0x1f) * 255 / 31;
			uint32_t g = ((p >> 5) & 0x3f) * 255 / 63;
			uint32_t b = (p & 0x1f) * 255 / 31;
			uint32_t luma = (77 * r + 150 * g + 29 * b) >> 8;
			char c = ramp[luma * (sizeof(ramp) - 1) / 256];

			/* twice, because terminal characters are about twice as tall as wide */
			printk("%c%c", c, c);
		}
		printk("\n");
	}
	printk("\n");
}

void csp_send_data(const uint8_t *buffer, uint32_t len)
{
	csp_conn_t *conn = csp_connect(CSP_PRIO_NORM, 1, 10, 1000, CSP_O_NONE);
	if (conn == NULL) {
		LOG_ERR("Could not conenct to dest");
		return;
	}

	uint32_t sent = 0;
	while (sent != len) {
		csp_packet_t *p = csp_buffer_get(0);
		if (p == NULL) {
			LOG_ERR("Could not allocate packet");
			return;
		}
		p->length = len - sent < CSP_KISS_MAX_PAYLOAD ? len - sent : CSP_KISS_MAX_PAYLOAD;
		memcpy(p->data, buffer + sent, p->length);
		sent += p->length;

		csp_send(conn, p);
		// LOG_INF("Sent %d bytes of the frame", sent);
		// k_msleep(10);
	}
}

int main(void)
{
	int ret;
	
	ret = finch_csp_init();
	if (ret < 0) {
		/* TODO FDIR must handle this situation! */
		LOG_ERR("Failed to initialize FINCH CSP (%d)", ret);
		return ret;
	}

	csp_usart_conf_t uart_conf = {
		.device = csp_usart->name,
		.baudrate = 115200,
		.databits = 8,
		.stopbits = 1,
		.paritysetting = 0,
	};
	csp_iface_t *usart_if;
	ret = csp_usart_open_and_add_kiss_interface(&uart_conf, "uart-if", CONFIG_FINCH_CSP_NODE_ADDRESS, &usart_if);
	if (ret < 0) {
		LOG_ERR("Failed to add USART CAN interface");
		return ret;
	}
	usart_if->is_default = 1;

	ret = init_pay_cam();
	if (ret < 0) {
		LOG_ERR("Failed to initialize FINCH CAM (%d)", ret);
		return ret;
	}

	ret = record_frame(frame, sizeof(frame));
	if (ret < 0) {
		LOG_ERR("Failed to caputre frame (%d)", ret);
		return ret;
	}
	LOG_INF("Recorded frame.");
	k_msleep(100);
	csp_send_data(frame, FRAME_SIZE);
	// print_pixels(frame, 320, 240);

	while (1) {
		k_msleep(1000);
	}
	return 0;
}
