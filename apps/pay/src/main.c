/*
 * Copyright (c) 2025 The FINCH CubeSat Project Flight Software Contributors
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <finch/csp/csp.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/drivers/video.h>

#define I2C_NODE DT_NODELABEL(i2c2)
#define DCMI_NODE DT_NODELABEL(dcmi)

LOG_MODULE_REGISTER(pay);

int main(void)
{
	int ret = finch_csp_init();

	// // const struct device *sccb = DEVICE_DT_GET(I2C_NODE);
	// const struct device *camera = DEVICE_DT_GET(DCMI_NODE);
	// struct video_format fmt = { .type = VIDEO_BUF_TYPE_OUTPUT };
	// video_get_format(camera, &fmt);
	// fmt.pixelformat = VIDEO_PIX_FMT

	if (ret < 0) {
		/* TODO FDIR must handle this situation! */
		LOG_ERR("Failed to initialize FINCH CSP (%d)", ret);
		return ret;
	}

	while (1) {
		LOG_INF("pay");
		k_msleep(1000);
	}
	return 0;
}
