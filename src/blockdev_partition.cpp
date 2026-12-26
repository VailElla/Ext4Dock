// Ext4Dock — Mount ext4 partitions and images on Windows
// Copyright (C) 2026 Mateus Cruz
// Copyright (C) 2026 VailElla / Ext4Dock contributors
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License along
// with this program; if not, see <https://www.gnu.org/licenses/>.

#include "blockdev_partition.hpp"
#include "sector_align.hpp"
#include "debug_log.hpp"

#include <windows.h>
#include <winioctl.h>
#include <cstdio>
#include <cstring>

extern "C" {
#include <ext4_errno.h>
}

// lwext4 interface block granularity (512 bytes so 1K/2K/4K ext4 block sizes
// all divide evenly). Actual Windows raw device I/O is aligned to the volume's
// detected logical sector size (512B, 4096B for 4Kn disks, etc.).
static constexpr uint32_t BLOCK_SIZE = 512;

struct partition_blockdev_data {
    HANDLE handle;
    bool read_only;
    bool retain_handle_between_mounts;
    uint32_t io_sector_size;
    wchar_t path[256];
    uint8_t block_buf[BLOCK_SIZE];
    ext4_blockdev_iface iface;
    ext4_blockdev bdev;
};

static bool get_partition_size(HANDLE h, LARGE_INTEGER* out_size)
{
    if (GetFileSizeEx(h, out_size))
        return true;

    GET_LENGTH_INFORMATION len_info = {};
    DWORD returned = 0;
    if (DeviceIoControl(h, IOCTL_DISK_GET_LENGTH_INFO,
            nullptr, 0, &len_info, sizeof(len_info), &returned, nullptr)) {
        out_size->QuadPart = len_info.Length.QuadPart;
        return true;
    }

    return false;
}

static uint32_t detect_logical_sector_size(HANDLE h)
{
    DISK_GEOMETRY_EX geom = {};
    DWORD returned = 0;
    if (DeviceIoControl(h, IOCTL_DISK_GET_DRIVE_GEOMETRY_EX,
            nullptr, 0, &geom, sizeof(geom), &returned, nullptr)) {
        uint32_t bps = geom.Geometry.BytesPerSector;
        if (is_valid_sector_size(bps))
            return bps;
    }

    STORAGE_PROPERTY_QUERY query = {};
    query.PropertyId = StorageAccessAlignmentProperty;
    query.QueryType = PropertyStandardQuery;
    STORAGE_ACCESS_ALIGNMENT_DESCRIPTOR align = {};
    if (DeviceIoControl(h, IOCTL_STORAGE_QUERY_PROPERTY,
            &query, sizeof(query), &align, sizeof(align), &returned, nullptr)) {
        if (is_valid_sector_size(align.BytesPerLogicalSector))
            return align.BytesPerLogicalSector;
    }

    return 0;
}

static int part_open(struct ext4_blockdev* bdev)
{
    auto* data = static_cast<partition_blockdev_data*>(bdev->bdif->p_user);

    if (data->handle != INVALID_HANDLE_VALUE) {
        dbg("part_open: using pre-opened handle");
    } else {
        DWORD access = data->read_only ? GENERIC_READ : (GENERIC_READ | GENERIC_WRITE);

        data->handle = CreateFileW(data->path, access,
            FILE_SHARE_READ, nullptr,
            OPEN_EXISTING, FILE_FLAG_NO_BUFFERING, nullptr);

        if (data->handle == INVALID_HANDLE_VALUE) {
            dbg("part_open: CreateFileW failed for '%ls' (err=%lu)",
                data->path, GetLastError());
            return EIO;
        }
    }

    LARGE_INTEGER size;
    if (!get_partition_size(data->handle, &size) || size.QuadPart <= 0) {
        dbg("part_open: cannot get size (err=%lu)", GetLastError());
        if (!data->retain_handle_between_mounts) {
            CloseHandle(data->handle);
            data->handle = INVALID_HANDLE_VALUE;
        }
        return EIO;
    }

    data->io_sector_size = detect_logical_sector_size(data->handle);
    if (!data->io_sector_size || size.QuadPart % data->io_sector_size) {
        if (!data->retain_handle_between_mounts) {
            CloseHandle(data->handle);
            data->handle = INVALID_HANDLE_VALUE;
        }
        return EINVAL;
    }

    bdev->bdif->ph_bcnt = static_cast<uint64_t>(size.QuadPart) / BLOCK_SIZE;
    bdev->part_offset = 0;
    bdev->part_size = static_cast<uint64_t>(size.QuadPart);

    dbg("part_open: size=%llu blocks=%llu io_sector_size=%u",
        bdev->part_size, bdev->bdif->ph_bcnt, data->io_sector_size);

    return EOK;
}

static int part_bread(struct ext4_blockdev* bdev, void* buf, uint64_t blk_id,
                      uint32_t blk_cnt)
{
    auto* data = static_cast<partition_blockdev_data*>(bdev->bdif->p_user);

    if (blk_cnt == 0)
        return EOK;
    if (blk_id > bdev->bdif->ph_bcnt || blk_cnt > bdev->bdif->ph_bcnt - blk_id)
        return EINVAL;
    if (blk_cnt > 0xFFFFFFFFULL / BLOCK_SIZE)
        return ENOMEM;

    const uint64_t byte_offset = blk_id * BLOCK_SIZE;
    const uint32_t byte_length = blk_cnt * BLOCK_SIZE;
    const uint32_t sector_size =
        is_valid_sector_size(data->io_sector_size) ? data->io_sector_size : BLOCK_SIZE;

    AlignedIoRange range;
    if (!compute_aligned_io_range(byte_offset, byte_length, sector_size,
                                  bdev->part_size, range)) {
        dbg("part_bread: invalid aligned range blk=%llu cnt=%u sector=%u",
            blk_id, blk_cnt, sector_size);
        return EINVAL;
    }

    LARGE_INTEGER offset;
    offset.QuadPart = static_cast<LONGLONG>(range.aligned_offset);
    if (!SetFilePointerEx(data->handle, offset, nullptr, FILE_BEGIN)) {
        dbg("part_bread: SetFilePointerEx failed blk=%llu off=%llu err=%lu",
            blk_id, range.aligned_offset, GetLastError());
        return EIO;
    }

    if (can_use_direct_io(range, buf, sector_size)) {
        DWORD got = 0;
        return ReadFile(data->handle, buf, byte_length, &got, nullptr) &&
               got == byte_length ? EOK : EIO;
    }

    void* aligned_buf = _aligned_malloc(range.aligned_length, sector_size);
    if (!aligned_buf)
        return ENOMEM;

    DWORD bytes_read = 0;
    if (!ReadFile(data->handle, aligned_buf, range.aligned_length,
                  &bytes_read, nullptr)) {
        dbg("part_bread: ReadFile failed blk=%llu cnt=%u aligned_off=%llu aligned_len=%u err=%lu",
            blk_id, blk_cnt, range.aligned_offset, range.aligned_length, GetLastError());
        _aligned_free(aligned_buf);
        return EIO;
    }

    if (bytes_read != range.aligned_length) {
        dbg("part_bread: short read blk=%llu expected=%u got=%lu",
            blk_id, range.aligned_length, bytes_read);
        _aligned_free(aligned_buf);
        return EIO;
    }

    std::memcpy(buf,
                static_cast<const uint8_t*>(aligned_buf) + range.head_offset,
                byte_length);
    _aligned_free(aligned_buf);

    return EOK;
}

static int part_bwrite(struct ext4_blockdev* bdev, const void* buf,
                       uint64_t blk_id, uint32_t blk_cnt)
{
    auto* data = static_cast<partition_blockdev_data*>(bdev->bdif->p_user);

    if (data->read_only)
        return EPERM;
    if (blk_cnt == 0)
        return EOK;
    if (blk_id > bdev->bdif->ph_bcnt || blk_cnt > bdev->bdif->ph_bcnt - blk_id)
        return EINVAL;
    if (blk_cnt > 0xFFFFFFFFULL / BLOCK_SIZE)
        return ENOMEM;

    const uint64_t byte_offset = blk_id * BLOCK_SIZE;
    const uint32_t byte_length = blk_cnt * BLOCK_SIZE;
    const uint32_t sector_size =
        is_valid_sector_size(data->io_sector_size) ? data->io_sector_size : BLOCK_SIZE;

    AlignedIoRange range;
    if (!compute_aligned_io_range(byte_offset, byte_length, sector_size,
                                  bdev->part_size, range)) {
        dbg("part_bwrite: invalid aligned range blk=%llu cnt=%u sector=%u",
            blk_id, blk_cnt, sector_size);
        return EINVAL;
    }

    if (can_use_direct_io(range, buf, sector_size)) {
        LARGE_INTEGER position;
        position.QuadPart = static_cast<LONGLONG>(byte_offset);
        DWORD written = 0;
        return SetFilePointerEx(data->handle, position, nullptr, FILE_BEGIN) &&
               WriteFile(data->handle, buf, byte_length, &written, nullptr) &&
               written == byte_length ? EOK : EIO;
    }

    void* aligned_buf = _aligned_malloc(range.aligned_length, sector_size);
    if (!aligned_buf)
        return ENOMEM;

    LARGE_INTEGER offset;
    offset.QuadPart = static_cast<LONGLONG>(range.aligned_offset);

    if (!range.already_aligned) {
        // Read-modify-write covering aligned sectors (e.g. 1024-byte superblock
        // update at offset 1024 on a 4Kn disk).
        if (!SetFilePointerEx(data->handle, offset, nullptr, FILE_BEGIN)) {
            _aligned_free(aligned_buf);
            return EIO;
        }
        DWORD bytes_read = 0;
        if (!ReadFile(data->handle, aligned_buf, range.aligned_length,
                      &bytes_read, nullptr) ||
            bytes_read != range.aligned_length) {
            dbg("part_bwrite: RMW read failed blk=%llu err=%lu",
                blk_id, GetLastError());
            _aligned_free(aligned_buf);
            return EIO;
        }
    }

    std::memcpy(static_cast<uint8_t*>(aligned_buf) + range.head_offset,
                buf, byte_length);

    if (!SetFilePointerEx(data->handle, offset, nullptr, FILE_BEGIN)) {
        _aligned_free(aligned_buf);
        return EIO;
    }

    DWORD bytes_written = 0;
    if (!WriteFile(data->handle, aligned_buf, range.aligned_length,
                   &bytes_written, nullptr)) {
        dbg("part_bwrite: WriteFile failed blk=%llu err=%lu",
            blk_id, GetLastError());
        _aligned_free(aligned_buf);
        return EIO;
    }

    _aligned_free(aligned_buf);

    if (bytes_written != range.aligned_length)
        return EIO;

    return EOK;
}

static int part_close(struct ext4_blockdev* bdev)
{
    auto* data = static_cast<partition_blockdev_data*>(bdev->bdif->p_user);

    if (data->handle != INVALID_HANDLE_VALUE && !data->read_only)
        FlushFileBuffers(data->handle);

    if (data->retain_handle_between_mounts) {
        dbg("part_close: retaining inherited handle for remount");
        return EOK;
    }

    if (data->handle != INVALID_HANDLE_VALUE) {
        CloseHandle(data->handle);
        data->handle = INVALID_HANDLE_VALUE;
    }
    return EOK;
}

int flush_partition_blockdev(struct ext4_blockdev* bdev)
{
    if (!bdev || !bdev->bdif || !bdev->bdif->p_user)
        return EINVAL;

    auto* data = static_cast<partition_blockdev_data*>(bdev->bdif->p_user);
    if (data->handle == INVALID_HANDLE_VALUE)
        return EIO;
    return data->read_only || FlushFileBuffers(data->handle) ? EOK : EIO;
}

struct ext4_blockdev* create_partition_blockdev(const wchar_t* device_path,
                                                bool read_only)
{
    auto* data = new partition_blockdev_data{};

    wcsncpy(data->path, device_path, 255);
    data->path[255] = L'\0';
    data->handle = INVALID_HANDLE_VALUE;
    data->read_only = read_only;
    data->retain_handle_between_mounts = false;
    data->io_sector_size = BLOCK_SIZE;

    std::memset(&data->iface, 0, sizeof(data->iface));
    data->iface.open = part_open;
    data->iface.bread = part_bread;
    data->iface.bwrite = part_bwrite;
    data->iface.close = part_close;
    data->iface.flush = flush_partition_blockdev;
    data->iface.ph_bsize = BLOCK_SIZE;
    data->iface.ph_bcnt = 0;
    data->iface.ph_bbuf = data->block_buf;
    data->iface.p_user = data;

    std::memset(&data->bdev, 0, sizeof(data->bdev));
    data->bdev.bdif = &data->iface;
    data->bdev.part_offset = 0;
    data->bdev.part_size = 0;

    return &data->bdev;
}

struct ext4_blockdev* create_partition_blockdev_from_handle(void* handle,
                                                            bool read_only)
{
    auto* data = new partition_blockdev_data{};

    wcsncpy(data->path, L"(inherited handle)", 255);
    data->path[255] = L'\0';
    data->handle = static_cast<HANDLE>(handle);
    data->read_only = read_only;
    data->retain_handle_between_mounts = true;
    data->io_sector_size = BLOCK_SIZE;

    std::memset(&data->iface, 0, sizeof(data->iface));
    data->iface.open = part_open;
    data->iface.bread = part_bread;
    data->iface.bwrite = part_bwrite;
    data->iface.close = part_close;
    data->iface.flush = flush_partition_blockdev;
    data->iface.ph_bsize = BLOCK_SIZE;
    data->iface.ph_bcnt = 0;
    data->iface.ph_bbuf = data->block_buf;
    data->iface.p_user = data;

    std::memset(&data->bdev, 0, sizeof(data->bdev));
    data->bdev.bdif = &data->iface;
    data->bdev.part_offset = 0;
    data->bdev.part_size = 0;

    return &data->bdev;
}

void destroy_partition_blockdev(struct ext4_blockdev* bdev)
{
    if (!bdev) return;

    auto* data = reinterpret_cast<partition_blockdev_data*>(
        reinterpret_cast<char*>(bdev) - offsetof(partition_blockdev_data, bdev));

    if (data->handle != INVALID_HANDLE_VALUE) {
        if (!data->read_only)
            FlushFileBuffers(data->handle);
        CloseHandle(data->handle);
    }

    delete data;
}
