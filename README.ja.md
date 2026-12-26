<p align="center">
  <a href="./README.md">English</a> &nbsp;·&nbsp; <a href="./README.zh-CN.md">简体中文</a> &nbsp;·&nbsp; <a href="./README.zh-TW.md">繁體中文</a> &nbsp;·&nbsp; <strong>日本語</strong> &nbsp;·&nbsp; <a href="./README.ko.md">한국어</a><br>
  <a href="./README.es.md">Español</a> &nbsp;·&nbsp; <a href="./README.fr.md">Français</a> &nbsp;·&nbsp; <a href="./README.de.md">Deutsch</a> &nbsp;·&nbsp; <a href="./README.ru.md">Русский</a> &nbsp;·&nbsp; <a href="./README.pt-BR.md">Português</a>
</p>

# Ext4Dock

**Ext4Dock**は、独立型のGPL-2.0 Windowsユーザーモードファイルシステムドライバー、CLI、システムトレイサービス、およびWebView2 GUIであり、[WinFsp](https://winfsp.dev/)を介してWindows上で現代的な**ext4**パーティションおよびディスクイメージ（`.img`）をマウントするためのものである。

Ext4Dockは、[Mateuscruz19/Ext4Windows](https://github.com/Mateuscruz19/Ext4Windows)の `v1.3.0` から独立したフォークです。大幅に強化した同梱の[lwext4](https://github.com/gkostka/lwext4)エンジンを搭載しており、**高並行性読み書きの信頼性**、**現代的なext4機能の完全性（`metadata_csum`、`metadata_csum_seed`、`64bit`、`dir_index`、`orphan_file`）**、**4Knセクターアライメント**、**zero-VC++-redistributable展開**に焦点を当てている。

---

## ハイライト & 主な修正点

### 同梱の `lwext4`エンジンのハードニング (`external/lwext4`)
- **ブロックキャッシュ (`ext4_bcache`)**:
  - 64ビットの`lru_id`/`lru_ctr`に、`on_lru`トラッキングを明示的に付与（LRU RBツリーの破損および32ビットのワラパウンドを排除）。
  - `ext4_bcache_free`におけるリリースビルドのダブルフリーガード、およびO(1)の`TAILQ`ダーティバッファリスト（O(N)の`SLIST`を置き換える）。
  - `ext4_bcache_invalidate_lba`を修正し、`RB_NFIND`を正確な開始の検索の代わりに使用することにしたため、部分範囲の無効化は決して古いバッファを残さないようになった。
  - デフォルトキャッシュサイズを`2048`ブロック（4 KiBブロックに対して8 MiB）に引き上げ、マウント/デバイススロットを`16`にした。
- **HTreeの大ディレクトリおよび`metadata_csum` (`ext4_dir_idx`, `ext4_dir`)**:
  - エラーパスにおける `dx_blocks` の所有権/参照カウントのリークを修正、`meta_csum` `node_limit`、末尾の `reserved` ゼロ化、および `sizeof(struct ext4_dir_idx_entry)` チェックサーのサイズ設定を修正。
  - 分割前のインプレースリーブ圧縮 (`ext4_dir_dx_compact_block`) を追加し、分割ポイントを `[1, idx - 1]` に制限されたライブバイト中点に切り替え、境界外の `sort[mid - 1]` クラッシュや、大量の削除＋長時間/Unicode再作成ワークロード下での重複エントリを防ぐ。
  - `need_append` バイト対ブロック計算、インデックス/リーブ割り当て時の全ブロックゼロ化、`de_len == 0` 保護、およびブロック先頭の解放スロットのコアグルメーションを修正。
- **JBD2ジャーナリング (`ext4_journal`)**:
  - `jbd_commit_csum_set` における `to_be32` の欠落、`jbd_block_csum` のシーケンスエンディアン、v2タグチェックサーのエンコード、マルチディスクリプタ `JBD_FLAG_LAST_TAG`、ジャーナルブロックのゼロ化、およびwrap-aroundチェックポイントループを修正。
  - `jbd_journal_flush_trans` を最適化し、単一のコミット済みbcacheフラッシュで置き換えられたチェックポイントエントリを削除し、停止間で`trans_id`を保持するようにした。
- **64ビット拡張領域、スパース書き込み & 割り当て器（`ext4_extent`、`ext4_fs`、`ext4_balloc`、`ext4_ialloc`、`ext4_bitmap`、`ext4_xattr`、`ext4`）**:
  - `ext4_ext_insert_leaf` のプリエンプバグを修正（物理ブロックを格納し、親拡張領域インデックスを更新）し、マージ前に未書き込みフラグを一致させた。
  - `ext4_ext_find_goal`のuint64下位オーバーフローを修正し、extentチェックサーの書き戻し処理を`ext4_ext_dirty` / `ext4_ext_split_node`に移し、extent削除時の裸の`ext4_block_set`を`ext4_ext_drop_refs`に置き換えた。
  - 64ビットボリュームにおける32ビットブロックグループ乗算のオーバーフロー、`file_acl_high`ビットシフト（`<< 32`）、`ext4_fs_inode_to_goal_block`がブロックアドレスではなくグループIDを返す、未アラインメントの開始時に対応する`i`ではなく`sbit`を返す`ext4_bmap_bit_find_clr`、`ext4_ialloc`の`bg_ref`リーク/ENOSPCループ、`ext4_fwrite`の部分ブロックゼロ化、および`ext4_removexattr`の二重ロックデッドロックを修正した。
  - `ext4_raw_inode_fill_by_ino`（ディレクトリ列挙中のO(1) inode検索）および`ext4_meta_set`（単一トランザクションのバッチ化メタデータ更新）を追加した。

### WinFsp、Disk & GUI 修正 (`src/`)
- **同時ハンドル安全性およびエクスプローラーの可視性**:
  - WinFspボリュームパラメータで`UmFileContextIsUserContext2 = 1`を有効化し、すべての開かれたハンドルがそれぞれ`Ext4FileContext`を所有するようにすることで、マルチスレッド負荷下での同時ハンドル使用後の解放後のクラッシュを回避。
  - 壊れた`OnReadDirectory`のページングをWinFspの`DirectoryBuffer` + O(1)の`ext4_raw_inode_fill_by_ino`に置き換え、エクスプローラー内の見えないフォルダーや切り詰められた一覧を修正（上流 #8）。
  - `global_ext4_mutex()`による`lwext4`アクセスのシリアル化、`OnGetSecurity`の実装、`FILE_DIRECTORY_FILE` / `FILE_NON_DIRECTORY_FILE`の強制、EOFを超えたスパース書き込みと`ReplaceIfExists`の名前変更のサポート、書き戻しキャッシュのフラッシュと`FlushFileBuffers`を`OnFlush`および`Unmount`に結びつける。
- **4Knセクターアライメント（upstream #10）**:
  - `sector_align.hpp`および論理セクターサイズ検出（`IOCTL_DISK_GET_DRIVE_GEOMETRY_EX` / `StorageAccessAlignmentProperty`）を追加し、4096バイトの論理セクターディスク向けにアラインメントされた高速パスと読み書き変更のフォールバックを実装。
- **upstream PRsおよび問題の吸収**:
  - `Mateuscruz19/Ext4Windows` PR #4 (UTF-8 BOM / CRLF GUIスキャン結果パーサー、修正 #3 & #9) および PR #5 (自己完結型 `test_blockdev` 一時的なext4イメージ) を吸収。
  - デフォルトで静的MSVC CRTリンク (`/MT`, `EXT4DOCK_STATIC_CRT=ON`) を有効化し、`ext4dock.exe` が **`VCRUNTIME140.dll` / `MSVCP140.dll` に依存しない**ようにした (upstream #7)。
  - `GUI_OPEN_URL` (HTTPSのみ) および `GUI_OPEN_DRIVE` の検証を強化し、`GUI_VIEW_LOGS` のためのフォールバックログファイル作成を追加した。

---

## 検証済みストレステスト結果

Windows 11 x64上でテスト済み、独立した**2 GiB**の現代的なext4イメージに対して、`mke2fs 1.47.2`で作成されたもの：

```
Features: has_journal ext_attr resize_inode dir_index orphan_file filetype extent 64bit
          flex_bg metadata_csum_seed sparse_super large_file huge_file dir_nlink
          extra_isize metadata_csum
Geometry: 4096-byte blocks, 256-byte inodes, 131,072 inodes, 524,288 blocks
```

ワークロード：16同時スレッドが単一のHTreeディレクトリ内で8,000個の小ファイルを生成、同時読み戻し、3,200件のgrow/shrink/unaligned-append変更、同時ディレクトリ内再命名＋クロスディレクトリ移動＋`MOVEFILE_REPLACE_EXISTING`＋125文字およびUnicode CJK名による削除/再作成＋ネストされたディレクトリツリー操作、512 MiBの順次RW（`FILE_FLAG_NO_BUFFERING`）、および64 MiBのスパースオフオーダー書き込み、続いてスムーズなマウント解除、ネイティブLinuxの`e2fsck -f -n`、およびLinux上でマウント読み取り専用状態で実行された100% FNV-1a 64ビットハッシュ検証：

| フェーズ / チェック | ワークロード | 結果 | エラー |
| :--- | :--- | :--- | :---: |
| フェーズ 1 — 作成 | 16スレッド × 500ファイル（8,000ファイル、63.5 MiB） `/bigdir` 内 | `enum=8000/8000` (523.74 s) | **0** |
| フェーズ 2A — 読み取り検証 | 16スレッドによる全8,000ファイルの完全読み取り戻しおよびハッシュ検証 | `2,867.95 files/s`, `22.77 MB/s` (2.79 s) | **0** |
| フェーズ 2B — 変更 | 1,600回のgrow/shrink書き込み + 1,600回のアンディレーション追加 | `3,200 ops` (270.58 s) | **0** |
| フェーズ 3 — ディレクトリ/HTreeストレス | 名前変更、ディレクトリ間移動、既存ファイルの置換、長い名前および CJK 名前、ネストされたツリー | `bigdir=5600`, `moved_dir=1600` (711.47 s) | **0** |
| フェーズ 4A — シーケンス書き込み | 512 MiBシーケンス書き込み (`FILE_FLAG_NO_BUFFERING`) | **`68.77 MB/s`** (7.45 s) | **0** |
| フェーズ4B — シーク読み取り | 512 MiB シーク読み取り + FNV-1a 64検証 | **`208.40 MB/s`**、`hash_ok=1` (2.46 s) | **0** |
| フェーズ4C — Sparse OOO | 64 MiB `SetEndOfFile` + 16オフオーダーの1 MiB書き込み + zero-hole検証 | `0.52 s` | **0** |
| フェーズ5 — 最終検証 (Win) | 生き残ったすべてのファイルの16スレッド検証 | `7,330 / 7,330` (2.13 s) | **0** |
| Linux `e2fsck -f -n` | マウント解除後の直接オフライン fsck (ジャーナルのリプレイは不要) | **終了コード `0`** (`7,385`インデックス、`181,374`ブロック、`0`不良ブロック) | **0** |
| Linux Cross-Verify | 読み取り専用ループマウント + 100% FNV-1a 64ハッシュ & ディレクトリチェック | `ok=7330`, `bad=0`, `missing=0`, `extra=0`, `bigdir=5600`, `moved_dir=1600` | **0** |

ユニットテスト: **9 / 9 Catch2スイート通過** (`scan_results`, `validation`, `string_utils`, `timestamps`, `permissions`, `format_size`, `blockdev`, `modern_ext4`, `bcache_dx`).

---

## 使用法

### 前提条件
- Windows 10 または 11 (64-bit)
- [WinFsp](https://winfsp.dev/rel/) 2.1.25156 以上 (デフォルトの `EXT4DOCK_STATIC_CRT=ON` でビルドする場合、別途 VC++ Redistributable は不要)

### CLIコマンド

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

## ソースからビルド

**x64 Native Tools Command Prompt for VS 2022** を開く（gitサブモジュールは不要 — `external/lwext4` と `external/webview2` が含まれている）：

```bat
cmake -G Ninja -DCMAKE_BUILD_TYPE=Release -B build -S .
cmake --build build --config Release
ctest --test-dir build/tests --output-on-failure
```

デフォルトでは、`EXT4DOCK_STATIC_CRT=ON`により MSVCランタイムを静的リンク（`/MT`）し、`winfsp-x64.dll`を`ext4dock.exe`の隣にコピーする。`-DEXT4DOCK_STATIC_CRT=OFF`を指定すると、動的リンク（`/MD`）にする。

---

## ライセンスと上流プロジェクトの著作権表示

**Ext4Dock**は、**GNU General Public License v2.0**のライセンスの下で提供されています（[LICENSE](LICENSE)を参照）。

Ext4Dockはすべての上流の著作権表示を保持し、以下を基に構築している：
- [Mateuscruz19/Ext4Windows](https://github.com/Mateuscruz19/Ext4Windows) — Copyright (C) 2026 Mateus Cruz and contributors (GPL-2.0)、PR #4 (Adiker) および PR #5 (Robislearning) を含む
- [gkostka/lwext4](https://github.com/gkostka/lwext4) — Copyright (C) Grzegorz Kostka, Kaho Ng, HelenOS, FreeBSD, and contributors (BSD-3-Clause / GPL-2.0 デュアルライセンス)
- GPL-2.0のext4実装([Linux `fs/ext4`](https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/tree/fs/ext4)、[bobranten/Ext4Fsd](https://github.com/bobranten/Ext4Fsd))およびMITライセンスのツール([althk/pengwin](https://github.com/althk/pengwin))と相互参照されている。GPL-3.0コードは含まれていない。
