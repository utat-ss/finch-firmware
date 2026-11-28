/*
 * Copyright (c) 2026 The FINCH CubeSat Project Flight Software Contributors
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <finch/dfu_service/dfu_service.h>
#include <csp/csp.h>
#include <errno.h>
#include <stddef.h>
#include <string.h>
#include <zephyr/dfu/flash_img.h>
#include <zephyr/dfu/mcuboot.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/sys/byteorder.h>

LOG_MODULE_REGISTER(dfu_service);

#define DFU_CMD_BACKLOG 5 // Justification needed
#define DFU_READ_TIMEOUT_MS 1000 // Justification needed
#define DFU_SERVICE_THREAD_PRIORITY 3 // Justification needed

#define RUNNING_SLOT_ID FIXED_PARTITION_ID(slot0_partition)
#define UPLOAD_SLOT_ID FIXED_PARTITION_ID(slot1_partition)
#define DFU_MAX_IMAGE_SIZE                                                                         \
	(MIN(FIXED_PARTITION_SIZE(slot0_partition), FIXED_PARTITION_SIZE(slot1_partition)) -      \
	 CONFIG_MCUBOOT_UPDATE_FOOTER_SIZE)

#define CMD_ARGS_OFFSET offsetof(struct dfu_service_cmd, args)
#define CMD_LEN(field) (CMD_ARGS_OFFSET + sizeof(((struct dfu_service_cmd *)0)->args.field))
#define CMD_WRITE_HDR_LEN offsetof(struct dfu_service_cmd, args.write.data)

static csp_socket_t sock = {0};
static struct k_thread dfu_service_thread_data;
static k_tid_t dfu_service_tid;
K_THREAD_STACK_DEFINE(dfu_service_stack, 1536);

static struct flash_img_context img_ctx;
static bool upload_active;
static uint32_t upload_size;
static uint32_t upload_written;
static struct mcuboot_img_sem_ver running_ver;

static uint8_t dfu_begin(uint32_t image_size)
{
	int rc;

	upload_active = false;
	upload_size = 0;
	upload_written = 0;

	if (image_size == 0U || image_size > DFU_MAX_IMAGE_SIZE) {
		LOG_ERR("Image size %u out of range (max %u)", image_size, DFU_MAX_IMAGE_SIZE);
		return DFU_SERVICE_ERR_SIZE;
	}

	rc = boot_erase_img_bank(UPLOAD_SLOT_ID);
	if (rc != 0) {
		LOG_ERR("Failed to erase upload slot (%d)", rc);
		return DFU_SERVICE_ERR_FLASH;
	}

	rc = flash_img_init_id(&img_ctx, UPLOAD_SLOT_ID);
	if (rc != 0) {
		LOG_ERR("Failed to init image writer (%d)", rc);
		return DFU_SERVICE_ERR_FLASH;
	}

	upload_size = image_size;
	upload_active = true;
	LOG_INF("Upload started (%u bytes)", image_size);

	return DFU_SERVICE_OK;
}

static uint8_t dfu_write(uint32_t offset, const uint8_t *data, size_t len)
{
	int rc;

	if (!upload_active) {
		return DFU_SERVICE_ERR_STATE;
	}

	if (offset != upload_written) {
		return DFU_SERVICE_ERR_OFFSET;
	}

	if (len > upload_size - upload_written) {
		return DFU_SERVICE_ERR_SIZE;
	}

	rc = flash_img_buffered_write(&img_ctx, data, len, false);
	if (rc != 0) {
		LOG_ERR("Failed to write image at offset %u (%d)", offset, rc);
		upload_active = false;
		return DFU_SERVICE_ERR_FLASH;
	}

	upload_written += len;

	return DFU_SERVICE_OK;
}

static uint8_t dfu_finish(bool permanent)
{
	struct mcuboot_img_header hdr;
	int rc;

	if (!upload_active) {
		return DFU_SERVICE_ERR_STATE;
	}

	if (upload_written != upload_size) {
		return DFU_SERVICE_ERR_SIZE;
	}

	upload_active = false;

	rc = flash_img_buffered_write(&img_ctx, NULL, 0, true);
	if (rc != 0) {
		LOG_ERR("Failed to flush image (%d)", rc);
		return DFU_SERVICE_ERR_FLASH;
	}

	/* MCUboot checks the hash and signature before swapping */
	rc = boot_read_bank_header(UPLOAD_SLOT_ID, &hdr, sizeof(hdr));
	if (rc != 0) {
		LOG_ERR("Uploaded data is not an MCUboot image (%d)", rc);
		return DFU_SERVICE_ERR_IMAGE;
	}

	rc = boot_request_upgrade(permanent ? BOOT_UPGRADE_PERMANENT : BOOT_UPGRADE_TEST);
	if (rc != 0) {
		LOG_ERR("Failed to request upgrade (%d)", rc);
		return DFU_SERVICE_ERR_FLASH;
	}

	LOG_INF("Image %u.%u.%u+%u ready, swap on next boot (%s)", hdr.h.v1.sem_ver.major,
		hdr.h.v1.sem_ver.minor, hdr.h.v1.sem_ver.revision, hdr.h.v1.sem_ver.build_num,
		permanent ? "permanent" : "test");

	return DFU_SERVICE_OK;
}

static uint8_t dfu_confirm(void)
{
	int rc = boot_write_img_confirmed();

	if (rc != 0) {
		LOG_ERR("Failed to confirm image (%d)", rc);
		return DFU_SERVICE_ERR_FLASH;
	}

	LOG_INF("Running image confirmed");

	return DFU_SERVICE_OK;
}

static uint8_t dfu_handle_cmd(const struct dfu_service_cmd *cmd, size_t len)
{
	switch (cmd->type) {
	case DFU_SERVICE_CMD_STATUS:
		return DFU_SERVICE_OK;
	case DFU_SERVICE_CMD_BEGIN:
		if (len != CMD_LEN(begin)) {
			return DFU_SERVICE_ERR_PACKET;
		}
		return dfu_begin(sys_le32_to_cpu(cmd->args.begin.image_size));
	case DFU_SERVICE_CMD_WRITE:
		if (len <= CMD_WRITE_HDR_LEN) {
			return DFU_SERVICE_ERR_PACKET;
		}
		return dfu_write(sys_le32_to_cpu(cmd->args.write.offset), cmd->args.write.data,
				 len - CMD_WRITE_HDR_LEN);
	case DFU_SERVICE_CMD_FINISH:
		if (len != CMD_LEN(finish)) {
			return DFU_SERVICE_ERR_PACKET;
		}
		return dfu_finish(cmd->args.finish.permanent != 0U);
	case DFU_SERVICE_CMD_CONFIRM:
		return dfu_confirm();
	default:
		LOG_WRN("Unknown DFU command [0x%X]", cmd->type);
		return DFU_SERVICE_ERR_UNKNOWN_CMD;
	}
}

static void dfu_service_handler(csp_conn_t *conn)
{
	csp_packet_t *req_packet;
	csp_packet_t *res_packet;
	struct dfu_service_cmd cmd = {0};
	struct dfu_service_res res = {0};
	size_t len;
	int swap_type;

	/* For now, we assume a single packet for each command. */
	req_packet = csp_read(conn, DFU_READ_TIMEOUT_MS);
	if (req_packet == NULL) {
		LOG_WRN("No request received on DFU service port");
		csp_close(conn);
		return;
	}

	len = req_packet->length;
	if (len == 0U || len > sizeof(cmd)) {
		LOG_ERR("DFU service packet invalid length (%u)", (unsigned int)len);
		res.status = DFU_SERVICE_ERR_PACKET;
	} else {
		memcpy(&cmd, req_packet->data, len);
		res.cmd_type = cmd.type;
		res.status = dfu_handle_cmd(&cmd, len);
	}
	csp_buffer_free(req_packet);

	swap_type = mcuboot_swap_type();
	res.swap_type = swap_type < 0 ? 0U : (uint8_t)swap_type;
	res.confirmed = boot_is_img_confirmed() ? 1U : 0U;
	res.image_size = sys_cpu_to_le32(upload_size);
	res.bytes_written = sys_cpu_to_le32(upload_written);
	res.ver_major = running_ver.major;
	res.ver_minor = running_ver.minor;
	res.ver_revision = sys_cpu_to_le16(running_ver.revision);
	res.ver_build_num = sys_cpu_to_le32(running_ver.build_num);

	if (res.status != DFU_SERVICE_OK) {
		LOG_WRN("DFU CMD [0x%X] failed: [0x%X]", res.cmd_type, res.status);
	}

	res_packet = csp_buffer_get(0);
	if (res_packet == NULL) {
		LOG_ERR("Failed to allocate DFU response buffer");
		csp_close(conn);
		return;
	}
	memcpy(res_packet->data, &res, sizeof(res));
	res_packet->length = sizeof(res);
	csp_send(conn, res_packet);

	csp_close(conn);
}

static void dfu_service_thread(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	LOG_INF("Listening for DFU Commands on port %u", DFU_SERVICE_PORT);

	while (1) {
		csp_conn_t *conn = csp_accept(&sock, CSP_MAX_TIMEOUT);
		if (conn == NULL) {
			LOG_ERR("Failed to accept connection on DFU service port %u", DFU_SERVICE_PORT);
			continue;
		}

		dfu_service_handler(conn);
	}
}

int dfu_service_init(void)
{
	struct mcuboot_img_header hdr;
	int err;

	err = boot_read_bank_header(RUNNING_SLOT_ID, &hdr, sizeof(hdr));
	if (err == 0) {
		running_ver = hdr.h.v1.sem_ver;
	} else {
		LOG_WRN("Failed to read running image header (%d)", err);
	}

	LOG_INF("Running image %u.%u.%u+%u (%s)", running_ver.major, running_ver.minor,
		running_ver.revision, running_ver.build_num,
		boot_is_img_confirmed() ? "confirmed" : "not confirmed");

	err = csp_bind(&sock, DFU_SERVICE_PORT);
	if (err != CSP_ERR_NONE) {
		LOG_ERR("Failed to bind DFU service port %u (%d)", DFU_SERVICE_PORT, err);
		return -EIO;
	}

	err = csp_listen(&sock, DFU_CMD_BACKLOG);
	if (err != CSP_ERR_NONE) {
		LOG_ERR("Failed to listen on DFU service port %u (%d)", DFU_SERVICE_PORT, err);
		return -EIO;
	}

	dfu_service_tid = k_thread_create(
		&dfu_service_thread_data,
		dfu_service_stack,
		K_THREAD_STACK_SIZEOF(dfu_service_stack),
		dfu_service_thread,
		NULL, NULL, NULL,
		DFU_SERVICE_THREAD_PRIORITY,
		0,
		K_NO_WAIT
	);

	if (dfu_service_tid == NULL) {
		LOG_ERR("Failed to create DFU service thread");
		return -1;
	}

	return 0;
}
