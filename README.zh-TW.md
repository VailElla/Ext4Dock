<p align="center">
  <a href="./README.md">English</a> &nbsp;·&nbsp; <a href="./README.zh-CN.md">简体中文</a> &nbsp;·&nbsp; <strong>繁體中文</strong> &nbsp;·&nbsp; <a href="./README.ja.md">日本語</a> &nbsp;·&nbsp; <a href="./README.ko.md">한국어</a><br>
  <a href="./README.es.md">Español</a> &nbsp;·&nbsp; <a href="./README.fr.md">Français</a> &nbsp;·&nbsp; <a href="./README.de.md">Deutsch</a> &nbsp;·&nbsp; <a href="./README.ru.md">Русский</a> &nbsp;·&nbsp; <a href="./README.pt-BR.md">Português</a>
</p>

# Ext4Dock

**Ext4Dock** 是一款獨立的 GPL-2.0 Windows 使用者模式檔案系統驅動程式、命令列工具、系統托盤服務以及 WebView2 圖形介面，用於在 Windows 上透過 [WinFsp](https://winfsp.dev/) 掛載現代 **ext4** 分割槽和磁碟映象（`.img`）。

Ext4Dock 是 [Mateuscruz19/Ext4Windows](https://github.com/Mateuscruz19/Ext4Windows) 的獨立分支 (`v1.3.0` 基線)，搭載了隨專案分發並經過全面加固的 [lwext4](https://github.com/gkostka/lwext4) 引擎，專注於**高併發讀寫可靠性**、**現代 ext4 功能完整性 (`metadata_csum`, `metadata_csum_seed`, `64bit`, `dir_index`, `orphan_file`)**、**4Kn 扇區對齊**以及**零 VC++ 可分發部署**。

---

## 亮點與關鍵修復

### 內建 `lwext4` 引擎加固 (`external/lwext4`)
- **塊快取 (`ext4_bcache`)**:
  - 64 位 `lru_id`/`lru_ctr`，帶有顯式的 `on_lru` 跟蹤（消除 LRU RB 樹損壞及 32 位環繞）。
  - `ext4_bcache_free` 中的釋放構建雙重釋放防護，以及 O(1) 的 `TAILQ` 髒緩衝區列表（取代 O(N) 的 `SLIST`）。
  - 修復了 `ext4_bcache_invalidate_lba`，改為使用 `RB_NFIND` 而非精確起始查詢，以確保部分範圍無效化絕不會留下陳舊緩衝區。
  - 將預設快取大小提升至 `2048` 個塊（4 KiB 塊為 8 MiB），並將掛載/裝置槽位設為 `16`。
- **HTree 大目錄與 `metadata_csum` (`ext4_dir_idx`, `ext4_dir`)**:
  - 修復了錯誤路徑下的 `dx_blocks` 所有權/引用計數洩漏、`meta_csum` `node_limit`、尾部 `reserved` 歸零，以及 `sizeof(struct ext4_dir_idx_entry)` 校驗和大小計算問題。
  - 在拆分前新增了就地葉節點壓縮 (`ext4_dir_dx_compact_block`[1, idx - 1]`[1, idx - 1]`sort[mid - 1]` 崩潰，以及在重度刪除+長/Unicode重建工作負載下出現重複條目。
  - 修復了 `sort[mid - 1]` 位元組與塊的計算、`need_append` 分配時的完整塊歸零、`de_len == 0` 保護機制，以及塊頭部空閒槽合併問題。
- **JBD2 日誌 (`ext4_journal`)**：
  - 修復了 `jbd_commit_csum_set` 中缺失 `to_be32`、`jbd_block_csum` 序列位元組序、v2 標籤校驗和編碼、多描述符 `JBD_FLAG_LAST_TAG`、日誌塊清零以及環繞檢查點迴圈的問題。
  - 最佳化了 `jbd_journal_flush_trans`，在單次已提交 bcache 重新整理中移除已取代的檢查點條目，並在各停止點之間保留 `trans_id`。
- **64位 extent、稀疏寫入與分配器（`ext4_extent`、`ext4_fs`、`ext4_balloc`、`ext4_ialloc`、`ext4_bitmap`、`ext4_xattr`、`ext4`）**：
  - 修復了 `ext4_ext_insert_leaf` 前置 bug（儲存物理塊並更新父 extent 索引），並在合併前匹配未寫入標誌。
  - 修復了 `ext4_ext_find_goal` uint64 下溢問題，將 extent 校驗和回寫移至 `ext4_ext_dirty` / `ext4_ext_split_node`，並在 extent 移除時，將裸的 `ext4_block_set` 替換為 `ext4_ext_drop_refs`。
  - 修復了 64 位捲上 32 位 block-group 乘法溢位問題、`file_acl_high` 位移位（`<< 32`）、`ext4_fs_inode_to_goal_block` 返回組 ID 而非塊地址、`ext4_bmap_bit_find_clr` 在未對齊起始處返回 `sbit` 而非 `i`、`ext4_ialloc` `bg_ref` 洩漏/ENOSPC 迴圈、`ext4_fwrite` 部分塊清零，以及 `ext4_removexattr` 雙重鎖定死鎖問題。
  - 新增了 `ext4_raw_inode_fill_by_ino`（目錄列舉期間 O(1) inode 查詢）和 `ext4_meta_set`（單事務批次後設資料更新）。

### WinFsp、磁碟與 GUI 修復 (`src/`)
- **併發控制代碼安全性與資源管理器可見性**:
  - 在 WinFsp 卷引數中啟用 `UmFileContextIsUserContext2 = 1`，使每個開啟的控制代碼擁有其自身的 `Ext4FileContext`，從而消除多執行緒負載下的併發控制代碼使用後釋放崩潰問題。
  - 用 WinFsp `DirectoryBuffer` 和 O(1) `ext4_raw_inode_fill_by_ino` 替換損壞的 `OnReadDirectory` 分頁機制，修復資源管理器中的不可見資料夾/截斷列表問題（上游 #8）。
  - 使用 `global_ext4_mutex()` 序列化 `lwext4` 訪問，實現 `OnGetSecurity`，強制執行 `FILE_DIRECTORY_FILE` / `FILE_NON_DIRECTORY_FILE`，支援越過檔案末尾的稀疏寫入以及 `ReplaceIfExists` 重新命名，並將寫回快取重新整理 + `FlushFileBuffers` 整合到 `OnFlush` 和 `Unmount` 中。
- **4Kn 扇區對齊（上游 #10）**：
  - 新增了 `sector_align.hpp` 以及邏輯扇區大小檢測（`IOCTL_DISK_GET_DRIVE_GEOMETRY_EX` / `StorageAccessAlignmentProperty`），針對 4096 位元組邏輯扇區磁碟提供對齊快速路徑和讀-修改-寫回回退機制。
- **吸收上游 PRs 與問題**：
  - 合入 `Mateuscruz19/Ext4Windows` 的 PR #4（UTF-8 BOM / CRLF GUI 掃描結果解析器，修復 #3 和 #9）以及 PR #5（自包含的 `test_blockdev` 臨時 ext4 映象）。
  - 預設啟用靜態 MSVC CRT 連結（`/MT`、`EXT4DOCK_STATIC_CRT=ON`），使 `ext4dock.exe` 對 `VCRUNTIME140.dll` / `MSVCP140.dll` 的依賴**為零**（上游 #7）。
  - 加固了 `GUI_OPEN_URL`（僅 HTTPS）和 `GUI_OPEN_DRIVE` 驗證，併為 `GUI_VIEW_LOGS` 新增了回退日誌檔案建立機制。

---

## 驗證後的壓力測試結果

在 Windows 11 x64 上針對由 `mke2fs 1.47.2` 建立的獨立 **2 GiB** 現代 ext4 映象進行測試：

```
Features: has_journal ext_attr resize_inode dir_index orphan_file filetype extent 64bit
          flex_bg metadata_csum_seed sparse_super large_file huge_file dir_nlink
          extra_isize metadata_csum
Geometry: 4096-byte blocks, 256-byte inodes, 131,072 inodes, 524,288 blocks
```

工作負載：16個併發執行緒在單個 HTree 目錄中建立 8,000 個小檔案，併發讀回，3,200 次增長/縮小/未對齊追加修改，併發目錄內重新命名 + 跨目錄移動 + `MOVEFILE_REPLACE_EXISTING` + 刪除/重建操作，涉及 125 個字元及 Unicode CJK 名稱 + 巢狀目錄樹操作，512 MiB 順序讀寫 (`FILE_FLAG_NO_BUFFERING`)，以及 64 MiB 稀疏亂序寫入，隨後優雅解除安裝，原生 Linux `e2fsck -f -n`，以及 Linux 上掛載只讀狀態下 100% FNV-1a 64 位雜湊驗證：

| 階段 / 檢查 | 工作負載 | 結果 | 錯誤 |
| :--- | :--- | :--- | :---: |
| 階段 1 — 建立 | 16 執行緒 × 500 個檔案（8,000 個檔案，63.5 MiB）位於 `/bigdir` | `enum=8000/8000` (523.74 秒) | **0** |
| 階段 2A — 讀取驗證 | 16 執行緒全量回讀及所有 8,000 個檔案的雜湊驗證 | `2,867.95 files/s`，`22.77 MB/s` (2.79 秒) | **0** |
| 階段 2B — 修改 | 1,600 次 grow/shrink 覆蓋 + 1,600 次未對齊追加 | `3,200 ops` (270.58 秒) | **0** |
| 階段 3 — 目錄/HTree 壓力測試 | 重新命名、跨目錄移動、替換現有檔案、長名稱及 CJK 名稱、巢狀樹結構 | `bigdir=5600`，`moved_dir=1600` (711.47 秒) | **0** |
| 階段 4A — 序列寫入 | 512 MiB 順序寫入 (`FILE_FLAG_NO_BUFFERING`) | **`68.77 MB/s`** (7.45 秒) | **0** |
| 階段 4B — 順序讀取 | 512 MiB 順序讀取 + FNV-1a 64 校驗 | **`208.40 MB/s`**, `hash_ok=1` (2.46 秒) | **0** |
| 階段 4C — 稀疏 OOO | 64 MiB `SetEndOfFile` + 16 亂序 1 MiB 寫入 + 零洞校驗 | `0.52 s` | **0** |
| 階段 5 — 最終校驗 (Win) | 所有存活檔案的 16 執行緒校驗 | `7,330 / 7,330` (2.13 秒) | **0** |
| Linux `e2fsck -f -n` | 解除安裝後直接離線 fsck（無需日誌重放） | **退出碼 `0`** (`7,385` inode，`181,374` 塊，`0` 壞塊) | **0** |
| Linux 交叉校驗 | 只讀迴圈掛載 + 100% FNV-1a 64 雜湊及目錄檢查 | `ok=7330`, `bad=0`, `missing=0`, `extra=0`, `bigdir=5600`, `moved_dir=1600` | **0** |

單元測試：**9/9 Catch2套件透過**（`scan_results`、`validation`、`string_utils`、`timestamps`、`permissions`、`format_size`、`blockdev`、`modern_ext4`、`bcache_dx`）。

---

## 使用

### 前置條件
- Windows 10 或 11 (64位)
- [WinFsp](https://winfsp.dev/rel/) 2.1.25156 或更高版本（當使用預設 `EXT4DOCK_STATIC_CRT=ON` 構建時，無需單獨的 VC++  redistributable）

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

## 從原始碼構建

開啟 **x64 Native Tools Command Prompt for VS 2022**（無需 git 子模組——已包含 `external/lwext4` 和 `external/webview2`）：

```bat
cmake -G Ninja -DCMAKE_BUILD_TYPE=Release -B build -S .
cmake --build build --config Release
ctest --test-dir build/tests --output-on-failure
```

預設情況下，`EXT4DOCK_STATIC_CRT=ON` 會將 MSVC 執行時靜態連結（`/MT`）並將 `winfsp-x64.dll` 複製到 `ext4dock.exe` 旁邊。傳遞 `-DEXT4DOCK_STATIC_CRT=OFF` 以動態連結（`/MD`）。

---

## 許可與上游歸屬

**Ext4Dock** 採用 **GNU 通用公共許可證 v2.0** 授權（參見 [LICENSE](LICENSE)）。

Ext4Dock 保留所有上游版權宣告，並基於以下內容構建：
- [Mateuscruz19/Ext4Windows](https://github.com/Mateuscruz19/Ext4Windows) — 版權所有 (C) 2026 Mateus Cruz 及貢獻者 (GPL-2.0)，包括 PR #4 (Adiker) 和 PR #5 (Robislearning)
- [gkostka/lwext4](https://github.com/gkostka/lwext4) — 版權所有 (C) Grzegorz Kostka、Kaho Ng、HelenOS、FreeBSD 及貢獻者 (BSD-3-Clause / GPL-2.0 雙許可)
- 與 GPL-2.0 ext4 實現進行交叉引用 ([Linux `fs/ext4`](https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/tree/fs/ext4), [bobranten/Ext4Fsd](https://github.com/bobranten/Ext4Fsd)) 以及 MIT 許可的工具 ([althk/pengwin](https://github.com/althk/pengwin))。未包含任何 GPL-3.0 程式碼。
