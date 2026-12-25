# Changelog

All notable changes to Ext4Dock are documented in this file.
Ext4Dock is an independent GPL-2.0 fork of [Mateuscruz19/Ext4Windows](https://github.com/Mateuscruz19/Ext4Windows) (v1.3.0 baseline) with a vendored and hardened [lwext4](https://github.com/gkostka/lwext4) engine.

## [1.0.0] - 2026-12-26

Initial independent release of **Ext4Dock** focused on high-concurrency read-write correctness, modern ext4 integrity, 4Kn disk support, and zero-dependency Windows deployment.

### Core Filesystem & Engine Fixes (`external/lwext4`)

- **Block Cache (`ext4_bcache`)**:
  - Upgraded `lru_id` / `lru_ctr` to 64-bit with explicit `on_lru` tracking to prevent LRU tree corruption and 32-bit wraparound.
  - Added release-build double-free guard in `ext4_bcache_free` and converted `dirty_list` from O(N) `SLIST` to O(1) `TAILQ`.
  - Fixed `ext4_bcache_invalidate_lba` to use `RB_NFIND` instead of exact-start lookup so partial LBA range invalidations never leave stale buffers.
  - Raised default block cache capacity to 2,048 blocks (8 MiB for 4 KiB blocks) and mount/device slots to 16.
- **HTree Large Directories & `metadata_csum` (`ext4_dir_idx`, `ext4_dir`)**:
  - Fixed `dx_blocks` ownership and reference leaks on error paths, `meta_csum` `node_limit`, tail `reserved` zeroing, and checksum entry sizing.
  - Added in-place leaf compaction (`ext4_dir_dx_compact_block`) before splitting and switched split point to live-byte midpoint clamped to `[1, idx - 1]`, eliminating out-of-bounds `sort[mid - 1]` crashes and duplicate entries under heavy delete + long/Unicode recreate workloads.
  - Fixed `need_append` byte-vs-block calculation, full block zeroing on index/leaf allocation, `de_len == 0` guard, and head-of-block free-slot coalescing.
- **JBD2 Journaling (`ext4_journal`)**:
  - Fixed `jbd_commit_csum_set` big-endian byte-order conversion, `jbd_block_csum` sequence endianness, v2 tag checksum encoding, multi-descriptor `JBD_FLAG_LAST_TAG`, and journal block zeroing.
  - Fixed journal wraparound to loop `jbd_journal_purge_cp_trans`, preserved `trans_id` on stop, and optimized `jbd_journal_flush_trans` to retire superseded checkpoint entries in a single bcache flush.
- **64-bit Extents, Sparse Writes & Allocators (`ext4_extent`, `ext4_fs`, `ext4_balloc`, `ext4_ialloc`, `ext4_bitmap`, `ext4_xattr`, `ext4`)**:
  - Fixed `ext4_ext_insert_leaf` prepend path (now stores physical block and updates parent extent indexes) and matched unwritten flags before merging.
  - Fixed `ext4_ext_find_goal` uint64 underflow, moved extent checksum writeback into `ext4_ext_dirty` / `ext4_ext_split_node`, and used `ext4_ext_drop_refs` on extent removal.
  - Fixed 32-bit block-group multiplication overflows on 64-bit volumes, `file_acl_high` bit shift (`<< 32`), `ext4_fs_inode_to_goal_block` returning group ID instead of block address, `ext4_bitmap.c` unaligned `ext4_bmap_bit_find_clr` returning `sbit` instead of `i`, `ext4_ialloc` `bg_ref` leak/ENOSPC loop, `ext4_fwrite` partial-block zeroing, and `ext4_removexattr` double-lock deadlock.
  - Added `ext4_raw_inode_fill_by_ino` (O(1) inode lookup for directory enumeration) and `ext4_meta_set` (single-transaction batched metadata updates).

### WinFsp, Disk & GUI Fixes (`src/`)

- **Concurrent Handle Safety & Directory Enumeration**:
  - Enabled `UmFileContextIsUserContext2 = 1` in WinFsp volume params so every open handle owns an independent `Ext4FileContext`, eliminating concurrent handle use-after-free crashes under 16-thread stress.
  - Replaced broken `OnReadDirectory` pagination with WinFsp `DirectoryBuffer` + O(1) `ext4_raw_inode_fill_by_ino`, fixing invisible folders / truncated listings in Windows Explorer (upstream #8).
  - Serialized all `lwext4` operations under `global_ext4_mutex()`, implemented `OnGetSecurity`, enforced `FILE_DIRECTORY_FILE`/`FILE_NON_DIRECTORY_FILE`, supported sparse writes past EOF and `ReplaceIfExists` rename replacement, and wired write-back bcache + `FlushFileBuffers` into `OnFlush` and `Unmount`.
- **4Kn Sector Alignment (upstream #10)**:
  - Added `sector_align.hpp` and logical sector-size detection (`IOCTL_DISK_GET_DRIVE_GEOMETRY_EX` / `StorageAccessAlignmentProperty`) with aligned fast-path and read-modify-write fallback for 4096-byte logical sector disks.
- **Upstream PRs & Issues Absorbed**:
  - Absorbed `Mateuscruz19/Ext4Windows` PR #4 (UTF-8 BOM / CRLF GUI scan result parser, fixes #3 & #9) and PR #5 (self-contained `test_blockdev` temporary ext4 image).
  - Enabled static MSVC CRT (`/MT`, `EXT4DOCK_STATIC_CRT=ON`) by default so `ext4dock.exe` runs without requiring VC++ Redistributable 14.44+ (upstream #7).
  - Hardened `GUI_OPEN_URL` (HTTPS-only) and `GUI_OPEN_DRIVE` validation, and added fallback log creation for `GUI_VIEW_LOGS`.

---

## Upstream History (`Mateuscruz19/Ext4Windows`)

### [1.3.0] - Upstream Baseline
- Modern ext4 read-write support (`metadata_csum_seed`, `orphan_file` safety probe), elevated partition handle handoff, parent metadata inheritance, and timestamps.

### [1.0.0] - 2026-04-05 (Upstream Initial Release)
- Initial WinFsp + lwext4 + WebView2 GUI/tray/CLI architecture by Mateus Cruz.
