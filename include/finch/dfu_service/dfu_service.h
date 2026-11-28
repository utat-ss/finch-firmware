/*
 * Copyright (c) 2026 The FINCH CubeSat Project Flight Software Contributors
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef FINCH_DFU_SERVICE_H
#define FINCH_DFU_SERVICE_H

#include <stdint.h>
#include <zephyr/toolchain.h>

#define DFU_SERVICE_PORT 11

/* Max image bytes per WRITE command. Keeps the request within a CSP buffer. */
#define DFU_SERVICE_CHUNK_SIZE 128

/*
 * Upload flow: BEGIN, WRITE (sequential offsets), FINISH, then reboot via the
 * CSP reboot service. MCUboot swaps the image in on the next boot. A test
 * image must be confirmed with CONFIRM or MCUboot reverts it on the next reset.
 */
enum dfu_service_cmd_type {
	DFU_SERVICE_CMD_STATUS = 0x01,
	DFU_SERVICE_CMD_BEGIN = 0x02,
	DFU_SERVICE_CMD_WRITE = 0x03,
	DFU_SERVICE_CMD_FINISH = 0x04,
	DFU_SERVICE_CMD_CONFIRM = 0x05,
};

/* All multi-byte fields are little-endian. */
struct dfu_service_cmd {
	uint8_t type; /* enum dfu_service_cmd_type */
	union {
		struct {
			uint32_t image_size;
		} __packed begin;
		struct {
			uint32_t offset;
			/* Length is the packet length minus the header */
			uint8_t data[DFU_SERVICE_CHUNK_SIZE];
		} __packed write;
		struct {
			uint8_t permanent; /* 0: test (revertible), 1: permanent */
		} __packed finish;
	} args;
} __packed;

enum dfu_service_status {
	DFU_SERVICE_OK = 0x00,
	DFU_SERVICE_ERR_UNKNOWN_CMD = 0x01,
	DFU_SERVICE_ERR_PACKET = 0x02,
	DFU_SERVICE_ERR_STATE = 0x03,
	DFU_SERVICE_ERR_SIZE = 0x04,
	/* WRITE offset is not the next expected one; see bytes_written */
	DFU_SERVICE_ERR_OFFSET = 0x05,
	DFU_SERVICE_ERR_FLASH = 0x06,
	DFU_SERVICE_ERR_IMAGE = 0x07,
};

struct dfu_service_res {
	uint8_t status;   /* enum dfu_service_status */
	uint8_t cmd_type; /* enum dfu_service_cmd_type */
	uint8_t swap_type; /* BOOT_SWAP_TYPE_* pending for the next boot */
	uint8_t confirmed; /* running image is confirmed */
	uint32_t image_size;
	uint32_t bytes_written;
	/* version of the running image */
	uint8_t ver_major;
	uint8_t ver_minor;
	uint16_t ver_revision;
	uint32_t ver_build_num;
} __packed;

int dfu_service_init(void);

#endif /* FINCH_DFU_SERVICE_H */
