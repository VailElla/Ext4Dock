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

#include "blockdev_file.hpp"

#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

extern "C" {
#include <ext4_errno.h>
}

static constexpr uint32_t BLOCK_SIZE = 512;

struct file_blockdev_data {
    HANDLE handle;
    bool read_only;
    std::wstring wpath;
    uint8_t block_buf[BLOCK_SIZE];
    ext4_blockdev_iface iface;
    ext4_blockdev bdev;
};

static std::wstring utf8_to_wide(const char* path)
{
    if (!path || !*path)
        return {};
    int wlen = MultiByteToWideChar(CP_UTF8, 0, path, -1, nullptr, 0);
    if (wlen <= 0)
        return {};
    std::wstring w(static_cast<size_t>(wlen - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, path, -1, w.data(), wlen);
    return w;
}

static int file_open(struct ext4_blockdev* bdev)
{
    auto* data = static_cast<file_blockdev_data*>(bdev->bdif->p_user);

    if (data->wpath.empty())
        return EINVAL;

    data->read_only = false;
    data->handle = CreateFileW(
        data->wpath.c_str(),
        GENERIC_READ | GENERIC_WRITE,
        FILE_SHARE_READ,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);

    if (data->handle == INVALID_HANDLE_VALUE) {
        data->read_only = true;
        data->handle = CreateFileW(
            data->wpath.c_str(),
            GENERIC_READ,
            FILE_SHARE_READ | FILE_SHARE_WRITE,
            nullptr,
            OPEN_EXISTING,
            FILE_ATTRIBUTE_NORMAL,
            nullptr);
        if (data->handle == INVALID_HANDLE_VALUE)
            return EIO;
    }

    LARGE_INTEGER size = {};
    if (!GetFileSizeEx(data->handle, &size) || size.QuadPart <= 0) {
        CloseHandle(data->handle);
        data->handle = INVALID_HANDLE_VALUE;
        return EIO;
    }

    bdev->bdif->ph_bcnt = static_cast<uint64_t>(size.QuadPart) / BLOCK_SIZE;
    bdev->part_offset = 0;
    bdev->part_size = static_cast<uint64_t>(size.QuadPart);

    return EOK;
}

static int file_bread(struct ext4_blockdev* bdev, void* buf, uint64_t blk_id,
                      uint32_t blk_cnt)
{
    auto* data = static_cast<file_blockdev_data*>(bdev->bdif->p_user);
    if (data->handle == INVALID_HANDLE_VALUE)
        return EIO;

    uint64_t total_bytes = static_cast<uint64_t>(blk_cnt) * BLOCK_SIZE;
    LARGE_INTEGER offset;
    offset.QuadPart = static_cast<LONGLONG>(blk_id * BLOCK_SIZE);

    if (!SetFilePointerEx(data->handle, offset, nullptr, FILE_BEGIN))
        return EIO;

    uint8_t* dst = static_cast<uint8_t*>(buf);
    while (total_bytes > 0) {
        DWORD chunk = total_bytes > 0x40000000ULL
            ? 0x40000000UL
            : static_cast<DWORD>(total_bytes);
        DWORD got = 0;
        if (!ReadFile(data->handle, dst, chunk, &got, nullptr) || got != chunk)
            return EIO;
        dst += got;
        total_bytes -= got;
    }

    return EOK;
}

static int file_bwrite(struct ext4_blockdev* bdev, const void* buf,
                       uint64_t blk_id, uint32_t blk_cnt)
{
    auto* data = static_cast<file_blockdev_data*>(bdev->bdif->p_user);
    if (data->handle == INVALID_HANDLE_VALUE)
        return EIO;
    if (data->read_only)
        return EPERM;

    uint64_t total_bytes = static_cast<uint64_t>(blk_cnt) * BLOCK_SIZE;
    LARGE_INTEGER offset;
    offset.QuadPart = static_cast<LONGLONG>(blk_id * BLOCK_SIZE);

    if (!SetFilePointerEx(data->handle, offset, nullptr, FILE_BEGIN))
        return EIO;

    const uint8_t* src = static_cast<const uint8_t*>(buf);
    while (total_bytes > 0) {
        DWORD chunk = total_bytes > 0x40000000ULL
            ? 0x40000000UL
            : static_cast<DWORD>(total_bytes);
        DWORD written = 0;
        if (!WriteFile(data->handle, src, chunk, &written, nullptr) ||
            written != chunk)
            return EIO;
        src += written;
        total_bytes -= written;
    }

    return EOK;
}

static int file_close(struct ext4_blockdev* bdev)
{
    auto* data = static_cast<file_blockdev_data*>(bdev->bdif->p_user);

    if (data->handle != INVALID_HANDLE_VALUE) {
        if (!data->read_only)
            FlushFileBuffers(data->handle);
        CloseHandle(data->handle);
        data->handle = INVALID_HANDLE_VALUE;
    }
    return EOK;
}

void flush_file_blockdev(struct ext4_blockdev* bdev)
{
    if (!bdev || !bdev->bdif || !bdev->bdif->p_user)
        return;

    auto* data = static_cast<file_blockdev_data*>(bdev->bdif->p_user);
    if (data->handle != INVALID_HANDLE_VALUE && !data->read_only)
        FlushFileBuffers(data->handle);
}

struct ext4_blockdev* create_file_blockdev(const char* path)
{
    if (!path || !*path)
        return nullptr;

    auto* data = new file_blockdev_data{};
    data->handle = INVALID_HANDLE_VALUE;
    data->read_only = false;
    data->wpath = utf8_to_wide(path);

    std::memset(&data->iface, 0, sizeof(data->iface));
    data->iface.open = file_open;
    data->iface.bread = file_bread;
    data->iface.bwrite = file_bwrite;
    data->iface.close = file_close;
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

void destroy_file_blockdev(struct ext4_blockdev* bdev)
{
    if (!bdev)
        return;

    auto* data = reinterpret_cast<file_blockdev_data*>(
        reinterpret_cast<char*>(bdev) - offsetof(file_blockdev_data, bdev));

    if (data->handle != INVALID_HANDLE_VALUE) {
        if (!data->read_only)
            FlushFileBuffers(data->handle);
        CloseHandle(data->handle);
        data->handle = INVALID_HANDLE_VALUE;
    }

    delete data;
}
