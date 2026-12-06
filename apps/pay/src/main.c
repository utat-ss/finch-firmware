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

static uint8_t frame[FRAME_SIZE];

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
	print_pixels(frame, 320, 240);

	while (1) {
		LOG_INF("pay");
		k_msleep(1000);
	}
	return 0;
}
