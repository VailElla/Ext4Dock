<p align="center">
  <strong>English</strong> &nbsp;·&nbsp; <a href="./README.zh-CN.md">简体中文</a> &nbsp;·&nbsp; <a href="./README.zh-TW.md">繁體中文</a> &nbsp;·&nbsp; <a href="./README.ja.md">日本語</a> &nbsp;·&nbsp; <a href="./README.ko.md">한국어</a><br>
  <a href="./README.es.md">Español</a> &nbsp;·&nbsp; <a href="./README.fr.md">Français</a> &nbsp;·&nbsp; <a href="./README.de.md">Deutsch</a> &nbsp;·&nbsp; <a href="./README.ru.md">Русский</a> &nbsp;·&nbsp; <a href="./README.pt-BR.md">Português</a>
</p>

# Ext4Dock

**Ext4Dock** is a standalone, GPL-2.0 Windows user-mode filesystem driver, CLI, system tray service, and WebView2 GUI for mounting modern **ext4** partitions and disk images (`.img`) on Windows via [WinFsp](https://winfsp.dev/).

Ext4Dock is an independent fork of [Mateuscruz19/Ext4Windows](https://github.com/Mateuscruz19/Ext4Windows) (`v1.3.0` baseline) with a vendored and extensively hardened [lwext4](https://github.com/gkostka/lwext4) engine, focused on **high-concurrency read-write reliability**, **modern ext4 feature integrity (`metadata_csum`, `metadata_csum_seed`, `64bit`, `dir_index`, `orphan_file`)**, **4Kn sector alignment**, and **zero-VC++-redistributable deployment**.

---

## Highlights & Key Fixes

### Vendored `lwext4` Engine Hardening (`external/lwext4`)
- **Block cache (`ext4_bcache`)**:
  - 64-bit `lru_id`/`lru_ctr` with explicit `on_lru` tracking (eliminates LRU RB-tree corruption and 32-bit wraparound).
  - Release-build double-free guard in `ext4_bcache_free` and O(1) `TAILQ` dirty-buffer list (replacing O(N) `SLIST`).
  - Fixed `ext4_bcache_invalidate_lba` to use `RB_NFIND` instead of exact-start lookup so partial range invalidations never leave stale buffers behind.
  - Raised default cache size to `2048` blocks (8 MiB for 4 KiB blocks) and mount/device slots to `16`.
- **HTree large directories & `metadata_csum` (`ext4_dir_idx`, `ext4_dir`)**:
  - Fixed `dx_blocks` ownership/refcount leaks on error paths, `meta_csum` `node_limit`, tail `reserved` zeroing, and `sizeof(struct ext4_dir_idx_entry)` checksum sizing.
  - Added in-place leaf compaction (`ext4_dir_dx_compact_block`) before splitting and switched split point to live-byte midpoint clamped to `[1, idx - 1]`, preventing out-of-bounds `sort[mid - 1]` crashes and duplicate entries under heavy delete + long/Unicode recreate workloads.
  - Fixed `need_append` byte-vs-block calculation, full block zeroing on index/leaf allocation, `de_len == 0` guard, and head-of-block free-slot coalescing.
- **JBD2 journaling (`ext4_journal`)**:
  - Fixed `jbd_commit_csum_set` missing `to_be32`, `jbd_block_csum` sequence endianness, v2 tag checksum encoding, multi-descriptor `JBD_FLAG_LAST_TAG`, journal block zeroing, and wraparound checkpoint loops.
  - Optimized `jbd_journal_flush_trans` to retire superseded checkpoint entries in a single committed bcache flush and preserved `trans_id` across stops.
- **64-bit extents, sparse writes & allocators (`ext4_extent`, `ext4_fs`, `ext4_balloc`, `ext4_ialloc`, `ext4_bitmap`, `ext4_xattr`, `ext4`)**:
  - Fixed `ext4_ext_insert_leaf` prepend bug (stores physical block and updates parent extent indexes) and matched unwritten flags before merging.
  - Fixed `ext4_ext_find_goal` uint64 underflow, moved extent checksum writeback into `ext4_ext_dirty` / `ext4_ext_split_node`, and replaced bare `ext4_block_set` with `ext4_ext_drop_refs` on extent removal.
  - Fixed 32-bit block-group multiplication overflows on 64-bit volumes, `file_acl_high` bit shift (`<< 32`), `ext4_fs_inode_to_goal_block` returning group ID instead of block address, `ext4_bmap_bit_find_clr` returning `sbit` instead of `i` for unaligned starts, `ext4_ialloc` `bg_ref` leak/ENOSPC loop, `ext4_fwrite` partial-block zeroing, and `ext4_removexattr` double-lock deadlock.
  - Added `ext4_raw_inode_fill_by_ino` (O(1) inode lookup during directory enumeration) and `ext4_meta_set` (single-transaction batched metadata updates).

### WinFsp, Disk & GUI Fixes (`src/`)
- **Concurrent handle safety & Explorer visibility**:
  - Enabled `UmFileContextIsUserContext2 = 1` in WinFsp volume parameters so every open handle owns its own `Ext4FileContext`, eliminating concurrent handle use-after-free crashes under multi-threaded load.
  - Replaced broken `OnReadDirectory` pagination with WinFsp `DirectoryBuffer` + O(1) `ext4_raw_inode_fill_by_ino`, fixing invisible folders / truncated listings in Explorer (upstream #8).
  - Serialized `lwext4` access with `global_ext4_mutex()`, implemented `OnGetSecurity`, enforced `FILE_DIRECTORY_FILE` / `FILE_NON_DIRECTORY_FILE`, supported sparse writes past EOF and `ReplaceIfExists` renames, and wired write-back cache flush + `FlushFileBuffers` into `OnFlush` and `Unmount`.
- **4Kn sector alignment (upstream #10)**:
  - Added `sector_align.hpp` and logical sector-size detection (`IOCTL_DISK_GET_DRIVE_GEOMETRY_EX` / `StorageAccessAlignmentProperty`) with aligned fast-path and read-modify-write fallback for 4096-byte logical sector disks.
- **Absorbed upstream PRs & issues**:
  - Absorbed `Mateuscruz19/Ext4Windows` PR #4 (UTF-8 BOM / CRLF GUI scan result parser, fixes #3 & #9) and PR #5 (self-contained `test_blockdev` temporary ext4 image).
  - Enabled static MSVC CRT linking (`/MT`, `EXT4DOCK_STATIC_CRT=ON`) by default so `ext4dock.exe` has **zero dependency on `VCRUNTIME140.dll` / `MSVCP140.dll`** (upstream #7).
  - Hardened `GUI_OPEN_URL` (HTTPS-only) and `GUI_OPEN_DRIVE` validation, and added fallback log file creation for `GUI_VIEW_LOGS`.

---

## Verified Stress Test Results

Tested on Windows 11 x64 against an independent **2 GiB** modern ext4 image created with `mke2fs 1.47.2`:

```
Features: has_journal ext_attr resize_inode dir_index orphan_file filetype extent 64bit
          flex_bg metadata_csum_seed sparse_super large_file huge_file dir_nlink
          extra_isize metadata_csum
Geometry: 4096-byte blocks, 256-byte inodes, 131,072 inodes, 524,288 blocks
```

Workload: 16 concurrent threads creating 8,000 small files in a single HTree directory, concurrent readback, 3,200 grow/shrink/unaligned-append modifications, concurrent intra-dir rename + cross-dir move + `MOVEFILE_REPLACE_EXISTING` + delete/recreate with 125-char & Unicode CJK names + nested directory tree ops, 512 MiB sequential RW (`FILE_FLAG_NO_BUFFERING`), and 64 MiB sparse out-of-order writes, followed by graceful unmount, native Linux `e2fsck -f -n`, and 100% FNV-1a 64-bit hash verification mounted read-only on Linux:

| Phase / Check | Workload | Result | Errors |
| :--- | :--- | :--- | :---: |
| Phase 1 — Create | 16 threads × 500 files (8,000 files, 63.5 MiB) in `/bigdir` | `enum=8000/8000` (523.74 s) | **0** |
| Phase 2A — Read Verify | 16-thread full readback & hash verify of all 8,000 files | `2,867.95 files/s`, `22.77 MB/s` (2.79 s) | **0** |
| Phase 2B — Modify | 1,600 grow/shrink overwrites + 1,600 unaligned appends | `3,200 ops` (270.58 s) | **0** |
| Phase 3 — Dir/HTree Stress | Renames, cross-dir moves, replace-existing, long & CJK names, nested trees | `bigdir=5600`, `moved_dir=1600` (711.47 s) | **0** |
| Phase 4A — Seq Write | 512 MiB sequential write (`FILE_FLAG_NO_BUFFERING`) | **`68.77 MB/s`** (7.45 s) | **0** |
| Phase 4B — Seq Read | 512 MiB sequential read + FNV-1a 64 verification | **`208.40 MB/s`**, `hash_ok=1` (2.46 s) | **0** |
| Phase 4C — Sparse OOO | 64 MiB `SetEndOfFile` + 16 out-of-order 1 MiB writes + zero-hole verify | `0.52 s` | **0** |
| Phase 5 — Final Verify (Win) | 16-thread verification of all surviving files | `7,330 / 7,330` (2.13 s) | **0** |
| Linux `e2fsck -f -n` | Direct offline fsck after unmount (no journal replay needed) | **Exit code `0`** (`7,385` inodes, `181,374` blocks, `0` bad blocks) | **0** |
| Linux Cross-Verify | Read-only loop mount + 100% FNV-1a 64 hash & directory check | `ok=7330`, `bad=0`, `missing=0`, `extra=0`, `bigdir=5600`, `moved_dir=1600` | **0** |

Unit tests: **9 / 9 Catch2 suites passing** (`scan_results`, `validation`, `string_utils`, `timestamps`, `permissions`, `format_size`, `blockdev`, `modern_ext4`, `bcache_dx`).

---

## Usage

### Prerequisites
- Windows 10 or 11 (64-bit)
- [WinFsp](https://winfsp.dev/rel/) 2.1.25156 or newer (no separate VC++ Redistributable required when built with default `EXT4DOCK_STATIC_CRT=ON`)

### CLI Commands

```bat
:: Mount an ext4 image or partition via background server (read-only by default)
ext4dock mount C:\path\to\disk.img Z:
ext4dock mount C:\path\to\disk.img Z: --rw

:: Inspect and unmount
ext4dock status
ext4dock unmount Z:
ext4dock quit

:: Launch GUI (default with no args) or interactive terminal
ext4dock
ext4dock --tui

:: Legacy blocking mode
ext4dock C:\path\to\disk.img Z: --rw
ext4dock --scan
```

---

## Building from Source

Open a **x64 Native Tools Command Prompt for VS 2022** (no git submodules required — `external/lwext4` and `external/webview2` are included):

```bat
cmake -G Ninja -DCMAKE_BUILD_TYPE=Release -B build -S .
cmake --build build --config Release
ctest --test-dir build/tests --output-on-failure
```

By default, `EXT4DOCK_STATIC_CRT=ON` links the MSVC runtime statically (`/MT`) and copies `winfsp-x64.dll` next to `ext4dock.exe`. Pass `-DEXT4DOCK_STATIC_CRT=OFF` to link dynamically (`/MD`).

---

## License & Upstream Attribution

**Ext4Dock** is licensed under the **GNU General Public License v2.0** (see [LICENSE](LICENSE)).

Ext4Dock preserves all upstream copyright notices and builds upon:
- [Mateuscruz19/Ext4Windows](https://github.com/Mateuscruz19/Ext4Windows) — Copyright (C) 2026 Mateus Cruz and contributors (GPL-2.0), including PR #4 (Adiker) and PR #5 (Robislearning)
- [gkostka/lwext4](https://github.com/gkostka/lwext4) — Copyright (C) Grzegorz Kostka, Kaho Ng, HelenOS, FreeBSD, and contributors (BSD-3-Clause / GPL-2.0 dual-licensed)
- Cross-referenced against GPL-2.0 ext4 implementations ([Linux `fs/ext4`](https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/tree/fs/ext4), [bobranten/Ext4Fsd](https://github.com/bobranten/Ext4Fsd)) and MIT-licensed tooling ([althk/pengwin](https://github.com/althk/pengwin)). No GPL-3.0 code is included.
