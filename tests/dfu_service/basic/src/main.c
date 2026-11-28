/*
 * Copyright (c) 2026 The FINCH CubeSat Project Flight Software Contributors
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <csp/csp.h>
#include <csp/interfaces/csp_if_lo.h>
#include <finch/csp/csp.h>
#include <finch/dfu_service/dfu_service.h>

#include <stddef.h>
#include <string.h>
#include <zephyr/dfu/mcuboot.h>
#include <zephyr/kernel.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/ztest.h>

#define CONNECT_TIMEOUT 1000
#define READ_TIMEOUT 1000
#define INVALID_CMD 0xFF

/* Not a multiple of the chunk size, so the last WRITE is partial */
#define TEST_IMAGE_SIZE 1000
#define TEST_HEADER_MAGIC 0x96f3b83dU
#define TEST_HEADER_SIZE 0x200

#define CMD_LEN(field) (offsetof(struct dfu_service_cmd, args) + \
			sizeof(((struct dfu_service_cmd *)0)->args.field))
#define CMD_WRITE_HDR_LEN offsetof(struct dfu_service_cmd, args.write.data)

/* Layout of the MCUboot image header fields checked by the service */
struct test_image_header {
	uint32_t magic;
	uint32_t load_addr;
	uint16_t hdr_size;
	uint16_t protect_tlv_size;
	uint32_t img_size;
	uint32_t flags;
	uint8_t ver_major;
	uint8_t ver_minor;
	uint16_t ver_revision;
	uint32_t ver_build_num;
	uint32_t pad;
} __packed;

static uint8_t test_image[TEST_IMAGE_SIZE];

static void dfu_request(const struct dfu_service_cmd *cmd, size_t len,
			struct dfu_service_res *res)
{
	csp_conn_t *conn;
	csp_packet_t *packet;

	conn = csp_connect(CSP_PRIO_NORM, csp_if_lo.addr, DFU_SERVICE_PORT, CONNECT_TIMEOUT,
			   CSP_O_CRC32);
	zassert_not_null(conn, "Could not connect to node at loopback");

	packet = csp_buffer_get(0);
	zassert_not_null(packet);
	memcpy(packet->data, cmd, len);
	packet->length = len;
	csp_send(conn, packet);

	packet = csp_read(conn, READ_TIMEOUT);
	zassert_not_null(packet, "No response from DFU service");
	zassert_equal(packet->length, sizeof(*res), "Unexpected response length");
	memcpy(res, packet->data, sizeof(*res));
	csp_buffer_free(packet);

	csp_close(conn);
}

static uint8_t dfu_simple(uint8_t type, struct dfu_service_res *res)
{
	struct dfu_service_cmd cmd = {.type = type};

	dfu_request(&cmd, 1, res);
	return res->status;
}

static uint8_t dfu_begin(uint32_t image_size, struct dfu_service_res *res)
{
	struct dfu_service_cmd cmd = {.type = DFU_SERVICE_CMD_BEGIN};

	cmd.args.begin.image_size = image_size;
	dfu_request(&cmd, CMD_LEN(begin), res);
	return res->status;
}

static uint8_t dfu_write(uint32_t offset, const uint8_t *data, size_t len,
			 struct dfu_service_res *res)
{
	struct dfu_service_cmd cmd = {.type = DFU_SERVICE_CMD_WRITE};

	cmd.args.write.offset = offset;
	memcpy(cmd.args.write.data, data, len);
	dfu_request(&cmd, CMD_WRITE_HDR_LEN + len, res);
	return res->status;
}

static uint8_t dfu_finish(bool permanent, struct dfu_service_res *res)
{
	struct dfu_service_cmd cmd = {.type = DFU_SERVICE_CMD_FINISH};

	cmd.args.finish.permanent = permanent ? 1U : 0U;
	dfu_request(&cmd, CMD_LEN(finish), res);
	return res->status;
}

static void dfu_upload(const uint8_t *image, size_t size)
{
	struct dfu_service_res res;

	zassert_equal(dfu_begin(size, &res), DFU_SERVICE_OK, "BEGIN failed");

	for (size_t offset = 0; offset < size; offset += DFU_SERVICE_CHUNK_SIZE) {
		size_t len = MIN(DFU_SERVICE_CHUNK_SIZE, size - offset);

		zassert_equal(dfu_write(offset, &image[offset], len, &res), DFU_SERVICE_OK,
			      "WRITE failed at offset %zu", offset);
	}

	zassert_equal(res.bytes_written, size);
}

static void *dfu_service_setup(void)
{
	struct test_image_header hdr = {
		.magic = TEST_HEADER_MAGIC,
		.hdr_size = TEST_HEADER_SIZE,
		.img_size = TEST_IMAGE_SIZE - TEST_HEADER_SIZE,
		.ver_major = 1,
		.ver_minor = 2,
		.ver_revision = 3,
	};
	int ret;

	for (size_t i = 0; i < sizeof(test_image); i++) {
		test_image[i] = (uint8_t)i;
	}
	memcpy(test_image, &hdr, sizeof(hdr));

	ret = finch_csp_init();
	zassert_equal(ret, 0, "Unable to set up Finch CSP");

	ret = dfu_service_init();
	zassert_equal(ret, 0, "Unable to start DFU service");

	return NULL;
}

ZTEST_SUITE(dfu_service, NULL, dfu_service_setup, NULL, NULL, NULL);

ZTEST(dfu_service, test_status)
{
	struct dfu_service_res res;

	zassert_equal(dfu_simple(DFU_SERVICE_CMD_STATUS, &res), DFU_SERVICE_OK);
	zassert_equal(res.cmd_type, DFU_SERVICE_CMD_STATUS);
}

ZTEST(dfu_service, test_unknown_cmd)
{
	struct dfu_service_res res;

	zassert_equal(dfu_simple(INVALID_CMD, &res), DFU_SERVICE_ERR_UNKNOWN_CMD);
	zassert_equal(res.cmd_type, INVALID_CMD);
}

ZTEST(dfu_service, test_bad_length)
{
	struct dfu_service_res res;

	/* BEGIN without its image size argument */
	zassert_equal(dfu_simple(DFU_SERVICE_CMD_BEGIN, &res), DFU_SERVICE_ERR_PACKET);
}

ZTEST(dfu_service, test_begin_size_out_of_range)
{
	struct dfu_service_res res;

	zassert_equal(dfu_begin(0, &res), DFU_SERVICE_ERR_SIZE);
	zassert_equal(dfu_begin(FIXED_PARTITION_SIZE(slot1_partition) + 1, &res),
		      DFU_SERVICE_ERR_SIZE);
}

ZTEST(dfu_service, test_write_out_of_order)
{
	struct dfu_service_res res;

	zassert_equal(dfu_begin(TEST_IMAGE_SIZE, &res), DFU_SERVICE_OK);

	zassert_equal(dfu_write(DFU_SERVICE_CHUNK_SIZE, test_image, DFU_SERVICE_CHUNK_SIZE, &res),
		      DFU_SERVICE_ERR_OFFSET);
	zassert_equal(res.bytes_written, 0);

	zassert_equal(dfu_write(0, test_image, DFU_SERVICE_CHUNK_SIZE, &res), DFU_SERVICE_OK);

	/* A retransmitted chunk reports where the upload actually is */
	zassert_equal(dfu_write(0, test_image, DFU_SERVICE_CHUNK_SIZE, &res),
		      DFU_SERVICE_ERR_OFFSET);
	zassert_equal(res.bytes_written, DFU_SERVICE_CHUNK_SIZE);
}

ZTEST(dfu_service, test_write_past_end)
{
	struct dfu_service_res res;

	zassert_equal(dfu_begin(DFU_SERVICE_CHUNK_SIZE - 1, &res), DFU_SERVICE_OK);
	zassert_equal(dfu_write(0, test_image, DFU_SERVICE_CHUNK_SIZE, &res),
		      DFU_SERVICE_ERR_SIZE);
}

ZTEST(dfu_service, test_finish_incomplete)
{
	struct dfu_service_res res;

	zassert_equal(dfu_begin(TEST_IMAGE_SIZE, &res), DFU_SERVICE_OK);
	zassert_equal(dfu_write(0, test_image, DFU_SERVICE_CHUNK_SIZE, &res), DFU_SERVICE_OK);
	zassert_equal(dfu_finish(false, &res), DFU_SERVICE_ERR_SIZE);
}

ZTEST(dfu_service, test_finish_not_an_image)
{
	static uint8_t not_an_image[TEST_IMAGE_SIZE];
	struct dfu_service_res res;

	dfu_upload(not_an_image, sizeof(not_an_image));
	zassert_equal(dfu_finish(false, &res), DFU_SERVICE_ERR_IMAGE);
	zassert_equal(res.swap_type, BOOT_SWAP_TYPE_NONE);
}

ZTEST(dfu_service, test_upload_test_image)
{
	static uint8_t readback[TEST_IMAGE_SIZE];
	const struct flash_area *fa;
	struct dfu_service_res res;

	dfu_upload(test_image, sizeof(test_image));
	zassert_equal(dfu_finish(false, &res), DFU_SERVICE_OK);
	zassert_equal(res.swap_type, BOOT_SWAP_TYPE_TEST);

	zassert_ok(flash_area_open(FIXED_PARTITION_ID(slot1_partition), &fa));
	zassert_ok(flash_area_read(fa, 0, readback, sizeof(readback)));
	flash_area_close(fa);
	zassert_mem_equal(readback, test_image, sizeof(test_image), "Slot 1 contents differ");

	/* The upload is closed once FINISH succeeds */
	zassert_equal(dfu_write(0, test_image, DFU_SERVICE_CHUNK_SIZE, &res),
		      DFU_SERVICE_ERR_STATE);
}

ZTEST(dfu_service, test_upload_permanent_image)
{
	struct dfu_service_res res;

	dfu_upload(test_image, sizeof(test_image));
	zassert_equal(dfu_finish(true, &res), DFU_SERVICE_OK);
	zassert_equal(res.swap_type, BOOT_SWAP_TYPE_PERM);
}
