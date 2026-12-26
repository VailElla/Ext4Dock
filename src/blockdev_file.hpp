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

extern "C" {
#include <ext4_blockdev.h>
}

// Create an lwext4 block device backed by a regular image file (e.g. "test.img").
// Returns nullptr if the file cannot be opened.
// Caller must free with destroy_file_blockdev().
struct ext4_blockdev* create_file_blockdev(const char* path, bool read_only = false);

// Flush OS buffers for a file-backed block device to stable storage.
int flush_file_blockdev(struct ext4_blockdev* bdev);

// Free a block device created by create_file_blockdev().
void destroy_file_blockdev(struct ext4_blockdev* bdev);
