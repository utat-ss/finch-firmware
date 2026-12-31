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

#define RX_BUF_SIZE 256
#define CSP_KISS_MAX_PAYLOAD (CSP_BUFFER_SIZE - 5)

static uint8_t frame[FRAME_SIZE];


LOG_MODULE_REGISTER(pay);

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

	while (1) {
		k_msleep(1000);
	}
	return 0;
}
