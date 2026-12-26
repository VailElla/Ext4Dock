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
#include <winioctl.h>
#include <cstdio>
#include <cctype>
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
    bool direct;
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

// On slower backing stores a cold remount can be much slower than a
// cached read. Limit direct queueing to local NVMe volumes. Resolve the
// actual host volume from the opened file (including junctions).
static bool prefer_direct_io(HANDLE image)
{
    wchar_t volume[MAX_PATH];
    DWORD length = GetFinalPathNameByHandleW(image, volume, MAX_PATH,
                                             VOLUME_NAME_GUID | FILE_NAME_OPENED);
    if (!length || length >= MAX_PATH || wcsncmp(volume, L"\\\\?\\Volume{", 11))
        return false;
    wchar_t* end = wcschr(volume, L'}');
    if (!end || end[1] != L'\\')
        return false;
    end[1] = L'\0';
    // Keep the host cache on the system volume, where background paging
    // and competing I/O can dominate cold reads even on a physical SSD.
    wchar_t windows[MAX_PATH], root[MAX_PATH], system_volume[MAX_PATH];
    DWORD n = GetWindowsDirectoryW(windows, MAX_PATH);
    if (!n || n >= MAX_PATH || !GetVolumePathNameW(windows, root, MAX_PATH) ||
        !GetVolumeNameForVolumeMountPointW(root, system_volume, MAX_PATH))
        return false;
    system_volume[wcslen(system_volume) - 1] = L'\0'; // strip trailing slash
    if (_wcsicmp(system_volume, volume) == 0)
        return false;

    HANDLE host = CreateFileW(volume, 0, FILE_SHARE_READ | FILE_SHARE_WRITE,
                              nullptr, OPEN_EXISTING, 0, nullptr);
    if (host == INVALID_HANDLE_VALUE)
        return false;

    STORAGE_PROPERTY_QUERY query = {};
    query.PropertyId = StorageDeviceProperty;
    query.QueryType = PropertyStandardQuery;
    struct {
        STORAGE_DEVICE_DESCRIPTOR device;
        char properties[4096];
    } info = {};
    DWORD returned = 0;
    BOOL ok = DeviceIoControl(host, IOCTL_STORAGE_QUERY_PROPERTY, &query, sizeof(query),
                              &info, sizeof(info), &returned, nullptr);
    CloseHandle(host);
    const auto& device = info.device;
    if (!ok || returned < sizeof(device) || returned > sizeof(info) ||
        device.BusType != BusTypeNvme || !device.ProductIdOffset ||
        device.ProductIdOffset >= returned)
        return false;

    // Virtual disks can advertise NVMe even when their backing store has
    // very different latency. Do not rely on the bus type alone.
    const char* model = reinterpret_cast<const char*>(&info) + device.ProductIdOffset;
    size_t len = strnlen(model, returned - device.ProductIdOffset);
    if (!len || len == returned - device.ProductIdOffset)
        return false;
    std::string product(model, len);
    for (char& ch : product)
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return product.find("virtual") == std::string::npos &&
           product.find("nvme direct") == std::string::npos &&
           product.find("microsoft nvme") == std::string::npos;
}

static int file_open(struct ext4_blockdev* bdev)
{
    auto* data = static_cast<file_blockdev_data*>(bdev->bdif->p_user);

    if (data->wpath.empty())
        return EINVAL;

    const DWORD access = data->read_only ? GENERIC_READ : GENERIC_READ | GENERIC_WRITE;
    auto open_image = [&](DWORD flags) {
        return CreateFileW(data->wpath.c_str(), access, FILE_SHARE_READ, nullptr,
                           OPEN_EXISTING, flags, nullptr);
    };

    // lwext4 can issue individual 512-byte sectors. Never round a write
    // outwards on images hosted on 4Kn volumes or unknown storage.
    // Even opening a noncached handle can evict cached image pages, so
    // probe with a normal handle and keep it for the buffered path.
    data->handle = open_image(FILE_ATTRIBUTE_NORMAL);
    if (data->handle == INVALID_HANDLE_VALUE)
        return EIO;
    data->direct = false;
    FILE_STORAGE_INFO storage = {};
    FILE_ID_INFO id = {};
    if (GetFileInformationByHandleEx(data->handle, FileStorageInfo, &storage, sizeof(storage)) &&
        storage.LogicalBytesPerSector == BLOCK_SIZE &&
        storage.PhysicalBytesPerSectorForPerformance <= 4096 &&
        storage.PhysicalBytesPerSectorForAtomicity <= 4096 &&
        prefer_direct_io(data->handle) &&
        GetFileInformationByHandleEx(data->handle, FileIdInfo, &id, sizeof(id))) {
        // The exclusive writer must close before reopening. Reject a path
        // substitution rather than using geometry from a different file.
        CloseHandle(data->handle);
        data->handle = open_image(FILE_FLAG_NO_BUFFERING | FILE_FLAG_OVERLAPPED);
        data->direct = data->handle != INVALID_HANDLE_VALUE;
        if (!data->direct)
            data->handle = open_image(FILE_ATTRIBUTE_NORMAL);
        if (data->handle == INVALID_HANDLE_VALUE)
            return EIO;
        FILE_ID_INFO reopened = {};
        if (!GetFileInformationByHandleEx(data->handle, FileIdInfo, &reopened, sizeof(reopened)) ||
            std::memcmp(&id, &reopened, sizeof(id)) != 0) {
            CloseHandle(data->handle);
            data->handle = INVALID_HANDLE_VALUE;
            return EIO;
        }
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

// Pipeline only disjoint pieces of ONE block request. The device API stays
// synchronous: even on failure no buffer, commit, flush or close can overtake
// an outstanding operation. No background thread accesses filesystem state.
static int transfer_direct(HANDLE handle, uint64_t offset, uint64_t bytes,
                           void* output, const void* input)
{
    constexpr unsigned depth = 8;
    constexpr DWORD chunk = 1024 * 1024;
    constexpr size_t alignment = 4096;
    struct Slot {
        OVERLAPPED op;
        DWORD pending;
        void* aligned;
        void* destination;
    } slots[depth] = {};

    int rc = EOK;
    auto finish = [&](Slot& slot) {
        if (!slot.pending)
            return;
        DWORD done = 0;
        if (!GetOverlappedResult(handle, &slot.op, &done, TRUE) || done != slot.pending)
            rc = EIO;
        else if (slot.destination)
            std::memcpy(slot.destination, slot.aligned, done);
        slot.pending = 0;
    };

    auto* dst = static_cast<uint8_t*>(output);
    auto* src = static_cast<const uint8_t*>(input);
    for (unsigned index = 0; bytes; ++index) {
        auto& slot = slots[index % depth];
        finish(slot);
        if (rc != EOK)
            break;

        HANDLE event = slot.op.hEvent;
        slot.op = {};
        slot.op.hEvent = event ? event : CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!slot.op.hEvent) {
            rc = ENOMEM;
            break;
        }
        slot.op.Offset = static_cast<DWORD>(offset);
        slot.op.OffsetHigh = static_cast<DWORD>(offset >> 32);
        DWORD length = bytes > chunk ? chunk : static_cast<DWORD>(bytes);
        const void* buffer = src ? src : dst;
        slot.destination = nullptr;
        if (reinterpret_cast<uintptr_t>(buffer) % alignment) {
            // The last chunk is the only one that can be shorter.
            if (!slot.aligned)
                slot.aligned = _aligned_malloc(length, alignment);
            if (!slot.aligned) {
                rc = ENOMEM;
                break;
            }
            if (src)
                std::memcpy(slot.aligned, src, length);
            else
                slot.destination = dst;
            buffer = slot.aligned;
        }
        BOOL ok = src ? WriteFile(handle, buffer, length, nullptr, &slot.op)
                      : ReadFile(handle, slot.destination ? slot.aligned : dst,
                                 length, nullptr, &slot.op);
        if (!ok && GetLastError() != ERROR_IO_PENDING) {
            rc = EIO;
            break;
        }
        slot.pending = length;
        if (src)
            src += length;
        else
            dst += length;
        offset += length;
        bytes -= length;
    }
    for (auto& slot : slots) {
        finish(slot);
        if (slot.op.hEvent)
            CloseHandle(slot.op.hEvent);
        _aligned_free(slot.aligned);
    }
    return rc;
}

static int file_bread(struct ext4_blockdev* bdev, void* buf, uint64_t blk_id,
                      uint32_t blk_cnt)
{
    auto* data = static_cast<file_blockdev_data*>(bdev->bdif->p_user);
    if (data->handle == INVALID_HANDLE_VALUE)
        return EIO;

    if (blk_id > bdev->bdif->ph_bcnt || blk_cnt > bdev->bdif->ph_bcnt - blk_id)
        return EINVAL;
    uint64_t total_bytes = static_cast<uint64_t>(blk_cnt) * BLOCK_SIZE;
    LARGE_INTEGER offset;
    offset.QuadPart = static_cast<LONGLONG>(blk_id * BLOCK_SIZE);

    if (data->direct)
        return transfer_direct(data->handle, offset.QuadPart, total_bytes, buf, nullptr);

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

    if (blk_id > bdev->bdif->ph_bcnt || blk_cnt > bdev->bdif->ph_bcnt - blk_id)
        return EINVAL;
    uint64_t total_bytes = static_cast<uint64_t>(blk_cnt) * BLOCK_SIZE;
    LARGE_INTEGER offset;
    offset.QuadPart = static_cast<LONGLONG>(blk_id * BLOCK_SIZE);

    if (data->direct)
        return transfer_direct(data->handle, offset.QuadPart, total_bytes, nullptr, buf);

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

int flush_file_blockdev(struct ext4_blockdev* bdev)
{
    if (!bdev || !bdev->bdif || !bdev->bdif->p_user)
        return EINVAL;

    auto* data = static_cast<file_blockdev_data*>(bdev->bdif->p_user);
    if (data->handle == INVALID_HANDLE_VALUE)
        return EIO;
    return data->read_only || FlushFileBuffers(data->handle) ? EOK : EIO;
}

struct ext4_blockdev* create_file_blockdev(const char* path, bool read_only)
{
    if (!path || !*path)
        return nullptr;

    auto* data = new file_blockdev_data{};
    data->handle = INVALID_HANDLE_VALUE;
    data->read_only = read_only;
    data->wpath = utf8_to_wide(path);

    std::memset(&data->iface, 0, sizeof(data->iface));
    data->iface.open = file_open;
    data->iface.bread = file_bread;
    data->iface.bwrite = file_bwrite;
    data->iface.close = file_close;
    data->iface.flush = flush_file_blockdev;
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
