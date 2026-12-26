<p align="center">
  <a href="./README.md">English</a> &nbsp;·&nbsp; <strong>简体中文</strong> &nbsp;·&nbsp; <a href="./README.zh-TW.md">繁體中文</a> &nbsp;·&nbsp; <a href="./README.ja.md">日本語</a> &nbsp;·&nbsp; <a href="./README.ko.md">한국어</a><br>
  <a href="./README.es.md">Español</a> &nbsp;·&nbsp; <a href="./README.fr.md">Français</a> &nbsp;·&nbsp; <a href="./README.de.md">Deutsch</a> &nbsp;·&nbsp; <a href="./README.ru.md">Русский</a> &nbsp;·&nbsp; <a href="./README.pt-BR.md">Português</a>
</p>

# Ext4Dock

**Ext4Dock** 是一款独立的 GPL-2.0 Windows 用户模式文件系统驱动程序、命令行工具、系统托盘服务以及 WebView2 图形界面，用于在 Windows 上通过 [WinFsp](https://winfsp.dev/) 挂载现代 **ext4** 分区和磁盘镜像（`.img`）。

Ext4Dock 是 [Mateuscruz19/Ext4Windows](https://github.com/Mateuscruz19/Ext4Windows) 的独立分支 (`v1.3.0` 基线)，搭载了随项目分发并经过全面加固的 [lwext4](https://github.com/gkostka/lwext4) 引擎，专注于**高并发读写可靠性**、**现代 ext4 功能完整性 (`metadata_csum`, `metadata_csum_seed`, `64bit`, `dir_index`, `orphan_file`)**、**4Kn 扇区对齐**以及**零 VC++ 可分发部署**。

---

## 亮点与关键修复

### 内置 `lwext4` 引擎加固 (`external/lwext4`)
- **块缓存 (`ext4_bcache`)**:
  - 64 位 `lru_id`/`lru_ctr`，带有显式的 `on_lru` 跟踪（消除 LRU RB 树损坏及 32 位环绕）。
  - `ext4_bcache_free` 中的释放构建双重释放防护，以及 O(1) 的 `TAILQ` 脏缓冲区列表（取代 O(N) 的 `SLIST`）。
  - 修复了 `ext4_bcache_invalidate_lba`，改为使用 `RB_NFIND` 而非精确起始查找，以确保部分范围无效化绝不会留下陈旧缓冲区。
  - 将默认缓存大小提升至 `2048` 个块（4 KiB 块为 8 MiB），并将挂载/设备槽位设为 `16`。
- **HTree 大目录与 `metadata_csum` (`ext4_dir_idx`, `ext4_dir`)**:
  - 修复了错误路径下的 `dx_blocks` 所有权/引用计数泄漏、`meta_csum` `node_limit`、尾部 `reserved` 归零，以及 `sizeof(struct ext4_dir_idx_entry)` 校验和大小计算问题。
  - 在拆分前添加了就地叶节点压缩 (`ext4_dir_dx_compact_block`[1, idx - 1]`[1, idx - 1]`sort[mid - 1]` 崩溃，以及在重度删除+长/Unicode重建工作负载下出现重复条目。
  - 修复了 `sort[mid - 1]` 字节与块的计算、`need_append` 分配时的完整块归零、`de_len == 0` 保护机制，以及块头部空闲槽合并问题。
- **JBD2 日志 (`ext4_journal`)**：
  - 修复了 `jbd_commit_csum_set` 中缺失 `to_be32`、`jbd_block_csum` 序列字节序、v2 标签校验和编码、多描述符 `JBD_FLAG_LAST_TAG`、日志块清零以及环绕检查点循环的问题。
  - 优化了 `jbd_journal_flush_trans`，在单次已提交 bcache 刷新中移除已取代的检查点条目，并在各停止点之间保留 `trans_id`。
- **64位 extent、稀疏写入与分配器（`ext4_extent`、`ext4_fs`、`ext4_balloc`、`ext4_ialloc`、`ext4_bitmap`、`ext4_xattr`、`ext4`）**：
  - 修复了 `ext4_ext_insert_leaf` 前置 bug（存储物理块并更新父 extent 索引），并在合并前匹配未写入标志。
  - 修复了 `ext4_ext_find_goal` uint64 下溢问题，将 extent 校验和回写移至 `ext4_ext_dirty` / `ext4_ext_split_node`，并在 extent 移除时，将裸的 `ext4_block_set` 替换为 `ext4_ext_drop_refs`。
  - 修复了 64 位卷上 32 位 block-group 乘法溢出问题、`file_acl_high` 位移位（`<< 32`）、`ext4_fs_inode_to_goal_block` 返回组 ID 而非块地址、`ext4_bmap_bit_find_clr` 在未对齐起始处返回 `sbit` 而非 `i`、`ext4_ialloc` `bg_ref` 泄漏/ENOSPC 循环、`ext4_fwrite` 部分块清零，以及 `ext4_removexattr` 双重锁定死锁问题。
  - 添加了 `ext4_raw_inode_fill_by_ino`（目录枚举期间 O(1) inode 查找）和 `ext4_meta_set`（单事务批量元数据更新）。

### WinFsp、磁盘与 GUI 修复 (`src/`)
- **并发句柄安全性与资源管理器可见性**:
  - 在 WinFsp 卷参数中启用 `UmFileContextIsUserContext2 = 1`，使每个打开的句柄拥有其自身的 `Ext4FileContext`，从而消除多线程负载下的并发句柄使用后释放崩溃问题。
  - 用 WinFsp `DirectoryBuffer` 和 O(1) `ext4_raw_inode_fill_by_ino` 替换损坏的 `OnReadDirectory` 分页机制，修复资源管理器中的不可见文件夹/截断列表问题（上游 #8）。
  - 使用 `global_ext4_mutex()` 序列化 `lwext4` 访问，实现 `OnGetSecurity`，强制执行 `FILE_DIRECTORY_FILE` / `FILE_NON_DIRECTORY_FILE`，支持越过文件末尾的稀疏写入以及 `ReplaceIfExists` 重命名，并将写回缓存刷新 + `FlushFileBuffers` 集成到 `OnFlush` 和 `Unmount` 中。
- **4Kn 扇区对齐（上游 #10）**：
  - 添加了 `sector_align.hpp` 以及逻辑扇区大小检测（`IOCTL_DISK_GET_DRIVE_GEOMETRY_EX` / `StorageAccessAlignmentProperty`），针对 4096 字节逻辑扇区磁盘提供对齐快速路径和读-修改-写回回退机制。
- **吸收上游 PRs 与问题**：
  - 合入 `Mateuscruz19/Ext4Windows` 的 PR #4（UTF-8 BOM / CRLF GUI 扫描结果解析器，修复 #3 和 #9）以及 PR #5（自包含的 `test_blockdev` 临时 ext4 镜像）。
  - 默认启用静态 MSVC CRT 链接（`/MT`、`EXT4DOCK_STATIC_CRT=ON`），使 `ext4dock.exe` 对 `VCRUNTIME140.dll` / `MSVCP140.dll` 的依赖**为零**（上游 #7）。
  - 加固了 `GUI_OPEN_URL`（仅 HTTPS）和 `GUI_OPEN_DRIVE` 验证，并为 `GUI_VIEW_LOGS` 添加了回退日志文件创建机制。

---

## 验证后的压力测试结果

在 Windows 11 x64 上针对由 `mke2fs 1.47.2` 创建的独立 **2 GiB** 现代 ext4 镜像进行测试：

```
Features: has_journal ext_attr resize_inode dir_index orphan_file filetype extent 64bit
          flex_bg metadata_csum_seed sparse_super large_file huge_file dir_nlink
          extra_isize metadata_csum
Geometry: 4096-byte blocks, 256-byte inodes, 131,072 inodes, 524,288 blocks
```

工作负载：16个并发线程在单个 HTree 目录中创建 8,000 个小文件，并发读回，3,200 次增长/缩小/未对齐追加修改，并发目录内重命名 + 跨目录移动 + `MOVEFILE_REPLACE_EXISTING` + 删除/重建操作，涉及 125 个字符及 Unicode CJK 名称 + 嵌套目录树操作，512 MiB 顺序读写 (`FILE_FLAG_NO_BUFFERING`)，以及 64 MiB 稀疏乱序写入，随后优雅卸载，原生 Linux `e2fsck -f -n`，以及 Linux 上挂载只读状态下 100% FNV-1a 64 位哈希验证：

| 阶段 / 检查 | 工作负载 | 结果 | 错误 |
| :--- | :--- | :--- | :---: |
| 阶段 1 — 创建 | 16 线程 × 500 个文件（8,000 个文件，63.5 MiB）位于 `/bigdir` | `enum=8000/8000` (523.74 秒) | **0** |
| 阶段 2A — 读取验证 | 16 线程全量回读及所有 8,000 个文件的哈希验证 | `2,867.95 files/s`，`22.77 MB/s` (2.79 秒) | **0** |
| 阶段 2B — 修改 | 1,600 次 grow/shrink 覆盖 + 1,600 次未对齐追加 | `3,200 ops` (270.58 秒) | **0** |
| 阶段 3 — 目录/HTree 压力测试 | 重命名、跨目录移动、替换现有文件、长名称及 CJK 名称、嵌套树结构 | `bigdir=5600`，`moved_dir=1600` (711.47 秒) | **0** |
| 阶段 4A — 序列写入 | 512 MiB 顺序写入 (`FILE_FLAG_NO_BUFFERING`) | **`68.77 MB/s`** (7.45 秒) | **0** |
| 阶段 4B — 顺序读取 | 512 MiB 顺序读取 + FNV-1a 64 校验 | **`208.40 MB/s`**, `hash_ok=1` (2.46 秒) | **0** |
| 阶段 4C — 稀疏 OOO | 64 MiB `SetEndOfFile` + 16 乱序 1 MiB 写入 + 零洞校验 | `0.52 s` | **0** |
| 阶段 5 — 最终校验 (Win) | 所有存活文件的 16 线程校验 | `7,330 / 7,330` (2.13 秒) | **0** |
| Linux `e2fsck -f -n` | 卸载后直接离线 fsck（无需日志重放） | **退出码 `0`** (`7,385` inode，`181,374` 块，`0` 坏块) | **0** |
| Linux 交叉校验 | 只读循环挂载 + 100% FNV-1a 64 哈希及目录检查 | `ok=7330`, `bad=0`, `missing=0`, `extra=0`, `bigdir=5600`, `moved_dir=1600` | **0** |

单元测试：**9/9 Catch2套件通过**（`scan_results`、`validation`、`string_utils`、`timestamps`、`permissions`、`format_size`、`blockdev`、`modern_ext4`、`bcache_dx`）。

---

## 使用

### 前置条件
- Windows 10 或 11 (64位)
- [WinFsp](https://winfsp.dev/rel/) 2.1.25156 或更高版本（当使用默认 `EXT4DOCK_STATIC_CRT=ON` 构建时，无需单独的 VC++  redistributable）

### CLI 命令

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

## 从源码构建

打开 **x64 Native Tools Command Prompt for VS 2022**（无需 git 子模块——已包含 `external/lwext4` 和 `external/webview2`）：

```bat
cmake -G Ninja -DCMAKE_BUILD_TYPE=Release -B build -S .
cmake --build build --config Release
ctest --test-dir build/tests --output-on-failure
```

默认情况下，`EXT4DOCK_STATIC_CRT=ON` 会将 MSVC 运行时静态链接（`/MT`）并将 `winfsp-x64.dll` 复制到 `ext4dock.exe` 旁边。传递 `-DEXT4DOCK_STATIC_CRT=OFF` 以动态链接（`/MD`）。

---

## 许可与上游归属

**Ext4Dock** 采用 **GNU 通用公共许可证 v2.0** 授权（参见 [LICENSE](LICENSE)）。

Ext4Dock 保留所有上游版权声明，并基于以下内容构建：
- [Mateuscruz19/Ext4Windows](https://github.com/Mateuscruz19/Ext4Windows) — 版权所有 (C) 2026 Mateus Cruz 及贡献者 (GPL-2.0)，包括 PR #4 (Adiker) 和 PR #5 (Robislearning)
- [gkostka/lwext4](https://github.com/gkostka/lwext4) — 版权所有 (C) Grzegorz Kostka、Kaho Ng、HelenOS、FreeBSD 及贡献者 (BSD-3-Clause / GPL-2.0 双许可)
- 与 GPL-2.0 ext4 实现进行交叉引用 ([Linux `fs/ext4`](https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/tree/fs/ext4), [bobranten/Ext4Fsd](https://github.com/bobranten/Ext4Fsd)) 以及 MIT 许可的工具 ([althk/pengwin](https://github.com/althk/pengwin))。未包含任何 GPL-3.0 代码。
