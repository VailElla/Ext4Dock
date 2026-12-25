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

#pragma once

#include <cstdint>

extern "C" {
#include <ext4_blockdev.h>
}

struct ext4_blockdev* create_partition_blockdev(const wchar_t* device_path,
                                                bool read_only);

struct ext4_blockdev* create_partition_blockdev_from_handle(void* handle,
                                                            bool read_only);

// Flush disk buffers for a raw partition block device.
void flush_partition_blockdev(struct ext4_blockdev* bdev);

void destroy_partition_blockdev(struct ext4_blockdev* bdev);
