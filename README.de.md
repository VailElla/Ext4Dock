<p align="center">
  <a href="./README.md">English</a> &nbsp;·&nbsp; <a href="./README.zh-CN.md">简体中文</a> &nbsp;·&nbsp; <a href="./README.zh-TW.md">繁體中文</a> &nbsp;·&nbsp; <a href="./README.ja.md">日本語</a> &nbsp;·&nbsp; <a href="./README.ko.md">한국어</a><br>
  <a href="./README.es.md">Español</a> &nbsp;·&nbsp; <a href="./README.fr.md">Français</a> &nbsp;·&nbsp; <strong>Deutsch</strong> &nbsp;·&nbsp; <a href="./README.ru.md">Русский</a> &nbsp;·&nbsp; <a href="./README.pt-BR.md">Português</a>
</p>

# Ext4Dock

**Ext4Dock** ist ein eigenständiger, GPL-2.0 Windows-Benutzermodus-Filesystem-Treiber, CLI, System-Tray-Dienst und WebView2-GUI zur Montage moderner **ext4**-Partitionen und Datenträgerbilder (`.img`) auf Windows über [WinFsp](https://winfsp.dev/).

Ext4Dock ist eine unabhängige Fork von [Mateuscruz19/Ext4Windows](https://github.com/Mateuscruz19/Ext4Windows) (`v1.3.0`-Baseline) mit einem vendorierten und umfassend gehärteten [lwext4](https://github.com/gkostka/lwext4)-Motor, der auf **hohe Zuverlässigkeit bei Lesen-/Schreibvorgängen mit hoher Konkurrenzbelastung**, **moderne Integrität ext4-Funktionen (`metadata_csum`, `metadata_csum_seed`, `64bit`, `dir_index`, `orphan_file`)**, **4Kn-Sektorausrichtung** und **Zero-VC++-redistributable-Implementierung** ausgerichtet ist.

---

## Highlights & wichtige Korrekturen

### Vendored `lwext4`-Engine-Hardening (`external/lwext4`)
- **Blockcache (`ext4_bcache`)**:
  - 64-Bit-`lru_id`/`lru_ctr` mit expliziter `on_lru`-Verfolgung (eliminiert LRU-RB-Tree-Korruption und 32-Bit-Wraps-around).
  - Release-build-Double-Free-Schutz in `ext4_bcache_free` und O(1)-`TAILQ`-dirt-Buffer-Liste (ersetzt O(N)-`SLIST`).
  - Fix für `ext4_bcache_invalidate_lba`: Verwendung von `RB_NFIND` statt exakter Startabfrage, damit Teilbereichs-Invalidierungen niemals veraltete Buffers zurücklassen.
  - Erhöhung der Standard-Cachegröße auf `2048` Blöcke (8 MiB für 4 KiB-Blöcke) sowie Mount-/Device-Slots auf `16`.
- **HTree für große Verzeichnisse & `metadata_csum` (`ext4_dir_idx`, `ext4_dir`)**:
  - Behebt Leaks bei Eigentums-/Refzählungen von `dx_blocks` auf Fehlerpfaden, `meta_csum` `node_limit`, Nullsetzen von tail `reserved` sowie die Größenberechnung des Checksums von `sizeof(struct ext4_dir_idx_entry)`.
  - Hinzugefügt: in-place-Leaf-Kompaktierung (`ext4_dir_dx_compact_block`) vor dem Splitten und der Split-Punkt wurde auf den Live-Bytes-Mittelpunkt umgestellt, begrenzt auf `[1, idx - 1]`, wodurch Absturze von `sort[mid - 1]` außerhalb des Bereichs verhindert werden und duplizierte Einträge unter starken Deleerungs- sowie langen/Unicode-Neuerschaffungslasten vermieden werden.
  - Behebt die Berechnung von `need_append` Byte-zu-Block, das vollständige Nullsetzen von Blöcken bei Index-/Leaf-Allokation, den Schutz `de_len == 0` sowie die Koaleszierung von freien Slots am Blockanfang.
- **JBD2-Journaling (`ext4_journal`)**:
  - Behebt `jbd_commit_csum_set`: fehlende `to_be32`, Endianness der Sequenz von `jbd_block_csum`, Kodierung des Tags v2 für CSUM, multi-deskriptor `JBD_FLAG_LAST_TAG`, Nullen von Journalblöcken und umschließende Checkpoint-Schleifen.
  - Optimiert `jbd_journal_flush_trans`, um überladene Checkpoint-Einträge in einem einzigen committed bcache-Flush zu entfernen und `trans_id` über Stopps hinweg beizubehalten.
- **64-Bit-Extents, sparse-Writings & Allokatoren (`ext4_extent`, `ext4_fs`, `ext4_balloc`, `ext4_ialloc`, `ext4_bitmap`, `ext4_xattr`, `ext4`)**:
  - Behebt den Bug bei `ext4_ext_insert_leaf` beim Voranstellen (speichert den physischen Block und aktualisiert die Indexe des übergeordneten Extents) sowie die vor dem Merge abgeglichenen nicht geschriebenen Flags.
  - Behebt das Underflow von `ext4_ext_find_goal` uint64, verschiebt das Writeback der Extent-Checksumme in `ext4_ext_dirty` / `ext4_ext_split_node` und ersetzt das bare `ext4_block_set` durch `ext4_ext_drop_refs` beim Entfernen von Extents.
  - Behebt 32-Bit-Blockgruppen-Multiplikation-Overflows bei 64-Bit-Volumes, den Bit-Shift `file_acl_high` (`<< 32`), `ext4_fs_inode_to_goal_block`, das den Gruppennamen statt des Blockadressen zurückgibt, `ext4_bmap_bit_find_clr`, das für ungleichmäßige Startpunkte `sbit` statt `i` zurückgibt, den Leak von `bg_ref` in `ext4_ialloc` / den ENOSPC-Loop, das partielle Block-Zerlegen in `ext4_fwrite` und das Deadlock durch doppelte Sperre in `ext4_removexattr`.
  - Hinzugefügt: `ext4_raw_inode_fill_by_ino` (O(1)-Inode-Aufsuchung während der Verzeichniszählung) und `ext4_meta_set` (einzeltransaktionelle, batchierte Metadatenaktualisierungen).

### WinFsp, Disk- und GUI-Fixes (`src/`)
- **Sicherheit bei parallelen Handles und Sichtbarkeit im Explorer**:
  - `UmFileContextIsUserContext2 = 1` in den WinFsp-Volumenparametern aktiviert, sodass jedes geöffnete Handle sein eigenes `Ext4FileContext` besitzt, wodurch Abstürze durch gleichzeitigen Handle-Nutz nach Freigabe bei mehreren Threads unter Last vermieden werden.
  - Das defekte `OnReadDirectory`-Pagination durch WinFsp `DirectoryBuffer` + O(1) `ext4_raw_inode_fill_by_ino` ersetzt, wodurch unsichtbare Ordner / abgeschnittene Listen im Explorer behoben werden (upstream #8).
  - Serialisierter Zugriff auf `lwext4` mit `global_ext4_mutex()`, Implementierung von `OnGetSecurity`, Durchsetzung von `FILE_DIRECTORY_FILE` / `FILE_NON_DIRECTORY_FILE`, Unterstützung von Sparse-Schreibvorgängen über EOF und `ReplaceIfExists`-Umbenennungen, sowie Verknüpfung von Write-back-Cache-Flush + `FlushFileBuffers` in `OnFlush` und `Unmount`.
- **4Kn-Sektorausrichtung (upstream #10)**:
  - Hinzugefügt: `sector_align.hpp` und logische Sektorgrößenerkennung (`IOCTL_DISK_GET_DRIVE_GEOMETRY_EX` / `StorageAccessAlignmentProperty`) mit ausgerichteter schneller Pfad und Read-Modify-Write-Fallback für 4096-Bit-Logiksektordisken.
- **Aufgenommene upstream-PRs & Probleme**:
  - Aus `Mateuscruz19/Ext4Windows` übernommen: PR #4 (UTF-8 BOM / CRLF Parser für GUI-Scanergebnisse, Korrekturen zu #3 & #9) und PR #5 (selbstständiges temporäres ext4-Abbild mit `test_blockdev`).
  - Statische MSVC-CRT-Linking (`/MT`, `EXT4DOCK_STATIC_CRT=ON`) wurde standardmäßig aktiviert, sodass `ext4dock.exe` **keine Abhängigkeit von `VCRUNTIME140.dll` / `MSVCP140.dll`** hat (upstream #7).
  - Die Validierung von `GUI_OPEN_URL` (nur HTTPS) und `GUI_OPEN_DRIVE` wurde verstärkt, und für `GUI_VIEW_LOGS` wurde die Fallback-Erstellung einer Log-Datei hinzugefügt.

---

## Verifizierte Stress-Test-Ergebnisse

Getestet unter Windows 11 x64 gegen ein unabhängiges **2 GiB** modernes ext4-Image, das mit `mke2fs 1.47.2` erstellt wurde:

```
Features: has_journal ext_attr resize_inode dir_index orphan_file filetype extent 64bit
          flex_bg metadata_csum_seed sparse_super large_file huge_file dir_nlink
          extra_isize metadata_csum
Geometry: 4096-byte blocks, 256-byte inodes, 131,072 inodes, 524,288 blocks
```

Arbeitslast: 16 gleichzeitige Threads, die 8.000 kleine Dateien in einem einzigen HTree-Verzeichnis erstellen, gleichzeitige Readback-Aufrufe, 3.200 Modifikationen zum Wachsen/Schrumpfen/Unaligned-Append, gleichzeitige intra-Verzeichnis-Rename + cross-Verzeichnis-Bewegungen + `MOVEFILE_REPLACE_EXISTING` + Löschen/Wiederherstellen mit 125-Zeichen- & Unicode-CJK-Namen + eingebettete Verzeichnistree-Operationen, 512 MiB sequenzieller RW (`FILE_FLAG_NO_BUFFERING`), sowie 64 MiB spärliche, out-of-order-Schreibvorgänge, gefolgt von einem sanften Unmount, native Linux-`e2fsck -f -n`, und 100%ige FNV-1a-64-Bit-Hash-Verifizierung, montiert als Read-Only auf Linux:

| Phase / Prüfung | Arbeitslast | Ergebnis | Fehler |
| :--- | :--- | :--- | :---: |
| Phase 1 — Erstellen | 16 Threads × 500 Dateien (8.000 Dateien, 63,5 MiB) in `/bigdir` | `enum=8000/8000` (523,74 s) | **0** |
| Phase 2A — Lesen & Verifizieren | Vollständiger Leseback mit 16 Threads und Hashverifizierung aller 8.000 Dateien | `2,867.95 files/s`, `22.77 MB/s` (2,79 s) | **0** |
| Phase 2B — Ändern | 1.600 Ersetzungen durch Vergrößern/Verkleinern + 1.600 ungleichmäßige Anhänge | `3,200 ops` (270,58 s) | **0** |
| Phase 3 — Dir-/HTree-Stress | Umbenennen, Wechseln zwischen Verzeichnissen, Ersetzen vorhandener Dateien, lange und CJK-Namen, verknüpfte Bäume | `bigdir=5600`, `moved_dir=1600` (711,47 s) | **0** |
| Phase 4A — Sequenzschreiben | 512 MiB sequenzielles Schreiben (`FILE_FLAG_NO_BUFFERING`) | **`68.77 MB/s`** (7,45 s) | **0** |
| Phase 4B — Sequenzielle Lesung | 512 MiB sequenzielle Lesung + FNV-1a 64-Validierung | **`208.40 MB/s`**, `hash_ok=1` (2,46 s) | **0** |
| Phase 4C — Sparse OOO | 64 MiB `SetEndOfFile` + 16 außerreihenweise 1 MiB-Schreibvorgänge + Zero-Hole-Validierung | `0.52 s` | **0** |
| Phase 5 — Endliche Validierung (Win) | 16-Thread-Validierung aller überlebenden Dateien | `7,330 / 7,330` (2,13 s) | **0** |
| Linux `e2fsck -f -n` | Direkte Offline-Fsck nach Entmontage (keine Journal-Replay erforderlich) | **Ausgabecode `0`** (`7,385` Inodes, `181,374` Blöcke, `0` schlechte Blöcke) | **0** |
| Linux Cross-Verify | Nur-Lese-Mount-Loop + 100% FNV-1a 64-Hash & Verzeichnisprüfung | `ok=7330`, `bad=0`, `missing=0`, `extra=0`, `bigdir=5600`, `moved_dir=1600` | **0** |

Unit-Tests: **9 / 9 Catch2-Suiten durchlaufen** (`scan_results`, `validation`, `string_utils`, `timestamps`, `permissions`, `format_size`, `blockdev`, `modern_ext4`, `bcache_dx`).

---

## Verwendung

### Voraussetzungen
- Windows 10 oder 11 (64-Bit)
- [WinFsp](https://winfsp.dev/rel/) 2.1.25156 oder neuer (kein separates VC++ Redistributable erforderlich, wenn mit der Standardeinstellung `EXT4DOCK_STATIC_CRT=ON` gebaut wird)

### CLI-Befehle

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

## Aufbau aus Quelle

Öffnen Sie **x64 Native Tools Command Prompt for VS 2022** (keine git Submodules erforderlich – `external/lwext4` und `external/webview2` sind enthalten):

```bat
cmake -G Ninja -DCMAKE_BUILD_TYPE=Release -B build -S .
cmake --build build --config Release
ctest --test-dir build/tests --output-on-failure
```

Standardmäßig verknüpft `EXT4DOCK_STATIC_CRT=ON` den MSVC-Runtime statisch (`/MT`) und kopiert `winfsp-x64.dll` neben `ext4dock.exe`. Geben Sie `-DEXT4DOCK_STATIC_CRT=OFF` an, um dynamisch zu verknüpfen (`/MD`).

---

## Lizenz & upstream-Attribution

**Ext4Dock** ist lizenziert unter der **GNU General Public License v2.0** (siehe [LICENSE](LICENSE)).

Ext4Dock bewahrt alle Copyright-Hinweise der Vorläufer und baut auf:
- [Mateuscruz19/Ext4Windows](https://github.com/Mateuscruz19/Ext4Windows) — Copyright (C) 2026 Mateus Cruz und Mitwirkende (GPL-2.0), einschließlich PR #4 (Adiker) und PR #5 (Robislearning)
- [gkostka/lwext4](https://github.com/gkostka/lwext4) — Copyright (C) Grzegorz Kostka, Kaho Ng, HelenOS, FreeBSD und Mitwirkende (BSD-3-Clause / GPL-2.0 doppelt lizenziert)
- Kreuzverweis auf GPL-2.0-Ext4-Implementierungen ([Linux `fs/ext4`](https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/tree/fs/ext4), [bobranten/Ext4Fsd](https://github.com/bobranten/Ext4Fsd)) und MIT-lizenziertes Tooling ([althk/pengwin](https://github.com/althk/pengwin)). Kein GPL-3.0-Code ist enthalten.
