/*
 * Copyright (c) 2026 The FINCH CubeSat Project Flight Software Contributors
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <finch/cam/cam.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/drivers/pwm.h>
#include <zephyr/drivers/i2c.h>

#define I2C_NODE DT_NODELABEL(i2c2)
#define DCMI_NODE DT_NODELABEL(dcmi)

static int init_flag = 0;
static uint8_t dma_frame_mem[FRAME_SIZE] __aligned(32);
static struct video_buffer dma_frame_buf = {
	.type = VIDEO_BUF_TYPE_OUTPUT,
	.buffer = dma_frame_mem,
	.size = FRAME_SIZE
};

const struct device *cam = DEVICE_DT_GET(DCMI_NODE);
const struct i2c_dt_spec sccb = I2C_DT_SPEC_GET(DT_NODELABEL(ov7670));
const struct pwm_dt_spec xclk = PWM_DT_SPEC_GET(DT_PATH(zephyr_user));

LOG_MODULE_REGISTER(cam);

static int xclk_start(void)
{
	if (!pwm_is_ready_dt(&xclk)) {
		return -ENODEV;
	}

	return pwm_set_cycles(xclk.dev, xclk.channel, 20, 10, xclk.flags);
}
SYS_INIT(xclk_start, POST_KERNEL, 55);

int init_pay_cam() {
	int ret = 0;
	struct video_format fmt = { .type = VIDEO_BUF_TYPE_OUTPUT };

	if (!pwm_is_ready_dt(&xclk)) {
		return -1;
	}
	
	ret = video_get_format(cam, &fmt);
	if (ret < 0) {
		LOG_ERR("Error getting video format %d", ret);
		return -1;
	}

	printk("Width: %d, Height: %d, Size: %d\n", fmt.width, fmt.height, fmt.size);

	ret = i2c_reg_write_byte_dt(&sccb, 0x15, 0x00);
	if (ret < 0) {
		LOG_ERR("Could not write to camera register, error %d", ret);
		return -1;
	}

	ret = video_enqueue(cam, &dma_frame_buf);
	if (ret < 0) {
		LOG_ERR("Could not enqueue video frame, error %d", ret);
		return -1;
	}

	ret = video_stream_start(cam, VIDEO_BUF_TYPE_OUTPUT);
	if (ret < 0) {
		LOG_ERR("Failed to start video stream (%d)", ret);
		return -1;
	}

	LOG_INF("Pay camera ready");

	init_flag = 1;
	return 0;
}

int record_frame(uint8_t *buffer, uint32_t size) {
	__ASSERT(init_flag, "Camera driver must be initalized before using");
	__ASSERT(buffer, "Buffer mut not be NULL");
	__ASSERT(size >= FRAME_SIZE, "Size of buffer must be at least one frame size");

	int ret;
	struct video_buffer video_buffer = {
		.type = VIDEO_BUF_TYPE_OUTPUT,
		.buffer = buffer,
		.size = size
	};
	struct video_buffer *dequeue_buf;
	
	ret = video_enqueue(cam, &video_buffer);
	if (ret < 0) {
		LOG_ERR("Could not enqueue video buffer, error %d", ret);
		return -1;
	}

	ret = video_dequeue(cam, &dequeue_buf, Z_TIMEOUT_MS(1000));
	if (ret < 0) {
		LOG_ERR("Could not dequeue video buffer, error %d", ret);
		return -1;
	}

	__ASSERT(dequeue_buf == video_buffer, "The dequeued video buffer was in an unexpected memory location");

	return 0;
}