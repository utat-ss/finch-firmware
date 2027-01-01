/*
 * Copyright (c) 2026 The FINCH CubeSat Project Flight Software Contributors
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef FINCH_CAM_H_
#define FINCH_CAM_H_

#include <zephyr/drivers/video.h>

#define FRAME_SIZE (320 * 240 * 2)

int init_pay_cam(void);

int record_frame(uint8_t *buffer, uint32_t size);

#endif /* FINCH_CAM_H_ */