// Ext4Dock — Mount ext4 partitions and images on Windows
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

#pragma once

#include <cstdint>

struct AlignedIoRange {
    uint64_t aligned_offset = 0;
    uint32_t aligned_length = 0;
    uint32_t head_offset = 0;
    bool already_aligned = false;
};

inline bool is_valid_sector_size(uint32_t sector_size)
{
    return sector_size >= 512u && sector_size <= 65536u &&
           (sector_size & (sector_size - 1u)) == 0u;
}

// Compute a sector-aligned byte window covering [byte_offset, byte_offset + byte_length).
// Supports 512e, 4Kn (4096-byte logical sector), and larger power-of-2 sector disks.
inline bool compute_aligned_io_range(uint64_t byte_offset,
                                     uint32_t byte_length,
                                     uint32_t sector_size,
                                     uint64_t device_size,
                                     AlignedIoRange& out)
{
    if (!is_valid_sector_size(sector_size) || byte_length == 0)
        return false;

    if (byte_offset > device_size || byte_length > device_size - byte_offset)
        return false;

    const uint64_t mask = static_cast<uint64_t>(sector_size) - 1ULL;
    const uint64_t aligned_start = byte_offset & ~mask;
    const uint64_t raw_end = byte_offset + byte_length;
    const uint64_t aligned_end = (raw_end + mask) & ~mask;

    if (aligned_end < aligned_start || aligned_end > device_size)
        return false;

    const uint64_t aligned_len64 = aligned_end - aligned_start;
    if (aligned_len64 == 0 || aligned_len64 > 0xFFFFFFFFULL)
        return false;

    out.aligned_offset = aligned_start;
    out.aligned_length = static_cast<uint32_t>(aligned_len64);
    out.head_offset = static_cast<uint32_t>(byte_offset - aligned_start);
    out.already_aligned =
        (out.head_offset == 0 && out.aligned_length == byte_length);
    return true;
}

// FILE_FLAG_NO_BUFFERING needs both an aligned range and an aligned buffer.
inline bool can_use_direct_io(const AlignedIoRange& range, const void* buffer,
                              uint32_t sector_size)
{
    return range.already_aligned && buffer && is_valid_sector_size(sector_size) &&
           reinterpret_cast<uintptr_t>(buffer) % sector_size == 0;
}
