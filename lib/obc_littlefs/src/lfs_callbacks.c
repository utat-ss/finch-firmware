/*
 * Copyright (c) 2025 The FINCH CubeSat Project Flight Software Contributors
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <finch/obc_littlefs/lfs_callbacks.h>
#include <zephyr/storage/flash_map.h>

int lfs_cb_read(const struct lfs_config *c, lfs_block_t block, lfs_off_t off, void *buffer, lfs_size_t size) {
    const struct lfs_flash_context *ctx = c->context;
    off_t offset = (off_t)block * c->block_size + off;

    if (flash_area_read(ctx->fa, offset, buffer, size) != 0) {
        return LFS_ERR_IO;
    }

    return LFS_ERR_OK;
}

int lfs_cb_prog(const struct lfs_config *c, lfs_block_t block,
        lfs_off_t off, const void *buffer, lfs_size_t size) {
    const struct lfs_flash_context *ctx = c->context;
    off_t offset = (off_t)block * c->block_size + off;

    if (flash_area_write(ctx->fa, offset, buffer, size) != 0) {
        return LFS_ERR_IO;
    }

    return LFS_ERR_OK;
}

int lfs_cb_erase(const struct lfs_config *c, lfs_block_t block) {
    const struct lfs_flash_context *ctx = c->context;
    off_t offset = (off_t)block * c->block_size;

    if (flash_area_erase(ctx->fa, offset, c->block_size) != 0) {
        return LFS_ERR_IO;
    }

    return LFS_ERR_OK;
}

// always returns success because flash driver handles sync internally
int lfs_cb_sync(const struct lfs_config *c) {
    ARG_UNUSED(c);
    return LFS_ERR_OK;
}
