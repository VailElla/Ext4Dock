// Standalone lwext4 stream test. Use only a disposable ext4 image.
#include <ext4.h>
#include <ext4_errno.h>
#include <ext4_inode.h>
#include "file_dev.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define CHECK(expr) do { int err = (expr); if (err) { \
    fprintf(stderr, "%s: %d\n", #expr, err); return 1; } } while (0)
#define PATH "/test/stream.bin"

static int (*write_blocks)(struct ext4_blockdev *, const void *, uint64_t, uint32_t);
static unsigned writes, seeks, barriers, fail_write, long_jumps;
static uint64_t end;

static int trace(struct ext4_blockdev *dev, const void *buf, uint64_t start, uint32_t count)
{
    if (getenv("TRACE") && writes < 45)
        printf("write %llu +%u\n", (unsigned long long)start, count);
    if (fail_write)
        return EIO;
    if (start > end + 2048 || end > start + 2048)
        long_jumps++;
    writes++;
    if (start != end)
        seeks++;
    end = start + count;
    return write_blocks(dev, buf, start, count);
}

static int barrier(struct ext4_blockdev *dev)
{
    (void)dev;
    barriers++;
    return EOK;
}

static double now(void)
{
    struct timespec ts;
    timespec_get(&ts, TIME_UTC);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}

/* Exercise holes before the first extent, writes straddling an existing
 * extent, fragmented allocation, partial tails and in-place overwrites. */
static int sparse_writes(int verify)
{
    static unsigned char expected[4 * 1024 * 1024 + 73], got[sizeof(expected)];
    ext4_file f;
    size_t n;
    CHECK(ext4_fopen(&f, "/test/sparse.bin", verify ? "rb" : "wb+"));
    if (verify) {
        CHECK(ext4_fread(&f, got, sizeof(got), &n));
        CHECK(n != sizeof(got) || memcmp(expected, got, sizeof(got)));
    } else {
        CHECK(ext4_ftruncate(&f, sizeof(expected)));
        uint32_t seed = 321;
        for (unsigned i = 0; i < 1200; i++) {
            seed = 1664525u * seed + 1013904223u;
            size_t len = 1 + seed % 32768;
            seed = 1664525u * seed + 1013904223u;
            size_t pos = seed % (sizeof(expected) - len);
            if (i == 0) { pos = 65536; len = 8192; }
            if (i == 1) { pos = 0; len = 69632; }
            memset(expected + pos, (i % 255) + 1, len);
            CHECK(ext4_fseek(&f, pos, SEEK_SET));
            CHECK(ext4_fwrite(&f, expected + pos, len, &n));
            CHECK(n != len);
        }
    }
    CHECK(ext4_fclose(&f));
    return 0;
}

int main(int argc, char **argv)
{
    if (argc != 2)
        return 2;
    file_dev_name_set(argv[1]);
    struct ext4_blockdev *dev = file_dev_get();
    write_blocks = dev->bdif->bwrite;
    dev->bdif->bwrite = trace;
    dev->bdif->flush = barrier;
    CHECK(ext4_device_register(dev, "stream"));
    CHECK(ext4_mount("stream", "/test/", false));
    CHECK(ext4_journal_start("/test/"));
    CHECK(ext4_cache_write_back("/test/", true));
    ext4_file f;
    CHECK(ext4_fopen(&f, PATH, "wb"));
    CHECK(ext4_fclose(&f));
    static unsigned char data[256 * 1024], got[sizeof(data)];
    for (size_t i = 0; i < sizeof(data); i++)
        data[i] = (unsigned char)(i * 37 + i / 4096);
    long_jumps = writes = seeks = barriers = dev->bdif->bread_ctr = 0;
    double start = now();
    for (unsigned i = 0; i < 256; i++) {
        data[0] = i;
        size_t n = 0;
        CHECK(ext4_fopen(&f, PATH, "r+b"));
        CHECK(ext4_fseek(&f, i * sizeof(data), SEEK_SET));
        struct ext4_inode inode;
#ifdef BASELINE
        CHECK(ext4_fwrite(&f, data, sizeof(data), &n));
        struct ext4_inode_meta meta = {0};
        meta.mask = EXT4_META_MTIME | EXT4_META_CTIME;
        meta.mtime = meta.ctime = 1700000000 + i;
        CHECK(ext4_meta_set(PATH, &meta, NULL, &inode));
#else
        CHECK(ext4_fwrite_timed(&f, data, sizeof(data), &n, 1700000000 + i, &inode));
#endif
        CHECK(n != sizeof(data) || ext4_inode_get_modif_time(&inode) != 1700000000 + i);
        CHECK(ext4_fclose(&f));
    }
    if (getenv("FAIL_DRAIN")) {
        fail_write = 1;
        CHECK(ext4_block_sync(dev) != EIO);
        fail_write = 0;
        CHECK(ext4_block_sync(dev) != EIO);
        CHECK(ext4_umount("/test/") != EIO);
        return 0;
    }
    CHECK(ext4_cache_flush("/test/"));
    CHECK(ext4_block_sync(dev));
    printf("64 MiB write %.1f MiB/s, %u writes, %u discontinuities, %u long jumps, %u barriers, %u reads\n",
           64 / (now() - start), writes, seeks, long_jumps, barriers, dev->bdif->bread_ctr);
    if (getenv("CHECK_STREAM"))
        CHECK(writes >= 1024 || long_jumps >= 100 || barriers > 8);
    CHECK(sparse_writes(0));
    CHECK(ext4_umount("/test/"));
    CHECK(ext4_mount("stream", "/test/", true));
    start = now();
    for (unsigned i = 0; i < 256; i++) {
        data[0] = i;
        size_t n = 0;
        CHECK(ext4_fopen(&f, PATH, "rb"));
        CHECK(ext4_fseek(&f, i * sizeof(data), SEEK_SET));
        CHECK(ext4_fread(&f, got, sizeof(got), &n));
        CHECK(n != sizeof(got) || memcmp(data, got, n));
        CHECK(ext4_fclose(&f));
    }
    printf("verified read %.1f MiB/s\n", 64 / (now() - start));
    CHECK(sparse_writes(1));
    CHECK(ext4_umount("/test/"));
    return 0;
}
