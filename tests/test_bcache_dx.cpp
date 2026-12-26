// Ext4Dock — Mount ext4 partitions and images on Windows
// Copyright (C) 2026 VailElla / Ext4Dock contributors
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.

#include <catch_amalgamated.hpp>
#include "sector_align.hpp"

#include <cstring>
#include <vector>

extern "C" {
#include <ext4_config.h>
#include <ext4_types.h>
#include <ext4_bcache.h>
#include <ext4_blockdev.h>
#include <ext4_errno.h>
}

namespace {

static uint8_t g_fake_disk[4096 * 64];
static uint8_t g_ph_buf[512];

static int fake_open(struct ext4_blockdev* bdev) { (void)bdev; return EOK; }
static int fake_close(struct ext4_blockdev* bdev) { (void)bdev; return EOK; }

static int fake_bread(struct ext4_blockdev* bdev, void* buf, uint64_t blk, uint32_t cnt)
{
    (void)bdev;
    if ((blk + cnt) * 512 > sizeof(g_fake_disk))
        return EIO;
    std::memcpy(buf, g_fake_disk + blk * 512, cnt * 512);
    return EOK;
}

static int fake_bwrite(struct ext4_blockdev* bdev, const void* buf, uint64_t blk, uint32_t cnt)
{
    (void)bdev;
    if ((blk + cnt) * 512 > sizeof(g_fake_disk))
        return EIO;
    std::memcpy(g_fake_disk + blk * 512, buf, cnt * 512);
    return EOK;
}

} // namespace

TEST_CASE("4Kn sector alignment handles superblock and full-block I/O", "[sector][4kn]")
{
    constexpr uint64_t kDiskSize = 123457581056ULL;
    AlignedIoRange r;

    // Issue #10 reproducer: superblock read at blk=2 cnt=2 (offset=1024, len=1024) on 4Kn disk
    REQUIRE(compute_aligned_io_range(1024, 1024, 4096, kDiskSize, r));
    CHECK(r.aligned_offset == 0);
    CHECK(r.aligned_length == 4096);
    CHECK(r.head_offset == 1024);
    CHECK_FALSE(r.already_aligned);

    // Aligned 4KB block I/O on 4Kn disk takes zero-RMW fast path
    REQUIRE(compute_aligned_io_range(8192, 4096, 4096, kDiskSize, r));
    CHECK(r.aligned_offset == 8192);
    CHECK(r.aligned_length == 4096);
    CHECK(r.head_offset == 0);
    CHECK(r.already_aligned);

    alignas(4096) static uint8_t buffer[8192];
    CHECK(can_use_direct_io(r, buffer, 4096));
    CHECK_FALSE(can_use_direct_io(r, buffer + 512, 4096));
    CHECK_FALSE(can_use_direct_io(r, nullptr, 4096));

    // Cross-sector unaligned read on 4Kn disk
    REQUIRE(compute_aligned_io_range(3584, 1024, 4096, kDiskSize, r));
    CHECK(r.aligned_offset == 0);
    CHECK(r.aligned_length == 8192);
    CHECK(r.head_offset == 3584);
    CHECK_FALSE(can_use_direct_io(r, buffer, 4096));
    CHECK_FALSE(r.already_aligned);

    // Out-of-bounds and invalid sector sizes fail safely
    CHECK_FALSE(compute_aligned_io_range(kDiskSize, 512, 4096, kDiskSize, r));
    CHECK_FALSE(compute_aligned_io_range(0, 1024, 3000, kDiskSize, r));
    CHECK_FALSE(compute_aligned_io_range(0, 0, 4096, kDiskSize, r));
}

TEST_CASE("bcache double-free safety, LRU eviction, and RB_NFIND range invalidation", "[bcache]")
{
    std::memset(g_fake_disk, 0, sizeof(g_fake_disk));

    struct ext4_blockdev_iface iface = {};
    iface.open = fake_open;
    iface.bread = fake_bread;
    iface.bwrite = fake_bwrite;
    iface.close = fake_close;
    iface.ph_bsize = 512;
    iface.ph_bcnt = sizeof(g_fake_disk) / 512;
    iface.ph_bbuf = g_ph_buf;

    struct ext4_blockdev bdev = {};
    bdev.bdif = &iface;
    bdev.part_size = sizeof(g_fake_disk);
    REQUIRE(ext4_block_init(&bdev) == EOK);
    ext4_block_set_lb_size(&bdev, 4096);

    struct ext4_bcache bc;
    REQUIRE(ext4_bcache_init_dynamic(&bc, 8, 4096) == EOK);
    ext4_block_bind_bcache(&bdev, &bc);

    // 1) Double ext4_bcache_free must fail safely without underflowing refctr
    struct ext4_block b = {};
    REQUIRE(ext4_block_get(&bdev, &b, 1) == EOK);
    struct ext4_buf* saved = b.buf;
    CHECK(saved->refctr == 1);
    CHECK_FALSE(saved->on_lru);
    REQUIRE(ext4_block_set(&bdev, &b) == EOK);
    CHECK(b.buf == nullptr);
    CHECK(b.lb_id == 0);
    CHECK(saved->refctr == 0);
    CHECK(saved->on_lru);

    struct ext4_block stale = {};
    stale.lb_id = 1;
    stale.buf = saved;
    stale.data = saved->data;
    CHECK(ext4_bcache_free(&bc, &stale) == EINVAL);
    CHECK(saved->refctr == 0);
    CHECK(saved->on_lru);

    // 2) Heavy LRU eviction must keep RB trees consistent
    for (uint64_t lba = 2; lba < 48; lba++) {
        struct ext4_block tmp = {};
        REQUIRE(ext4_block_get(&bdev, &tmp, lba) == EOK);
        REQUIRE(ext4_block_set(&bdev, &tmp) == EOK);
    }

    // 3) Range invalidation must clear cached LBAs even when 'from' is absent
    ext4_block_cache_write_back(&bdev, 1);
    struct ext4_block b50 = {};
    REQUIRE(ext4_block_get(&bdev, &b50, 50) == EOK);
    b50.data[0] = 0xAB;
    ext4_bcache_set_dirty(b50.buf);
    REQUIRE(ext4_block_set(&bdev, &b50) == EOK);

    // LBA 49 is NOT cached, LBA 50 IS cached and dirty
    ext4_bcache_invalidate_lba(&bc, 49, 4);
    struct ext4_block check50 = {};
    struct ext4_buf* found50 = ext4_bcache_find_get(&bc, &check50, 50);
    if (found50) {
        CHECK_FALSE(ext4_bcache_test_flag(found50, BC_DIRTY));
        CHECK_FALSE(ext4_bcache_test_flag(found50, BC_UPTODATE));
        ext4_bcache_free(&bc, &check50);
    }
    ext4_block_cache_write_back(&bdev, 0);

    ext4_bcache_cleanup(&bc);
    ext4_bcache_fini_dynamic(&bc);
}
