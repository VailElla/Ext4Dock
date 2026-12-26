<p align="center">
  <a href="./README.md">English</a> &nbsp;·&nbsp; <a href="./README.zh-CN.md">简体中文</a> &nbsp;·&nbsp; <a href="./README.zh-TW.md">繁體中文</a> &nbsp;·&nbsp; <a href="./README.ja.md">日本語</a> &nbsp;·&nbsp; <strong>한국어</strong><br>
  <a href="./README.es.md">Español</a> &nbsp;·&nbsp; <a href="./README.fr.md">Français</a> &nbsp;·&nbsp; <a href="./README.de.md">Deutsch</a> &nbsp;·&nbsp; <a href="./README.ru.md">Русский</a> &nbsp;·&nbsp; <a href="./README.pt-BR.md">Português</a>
</p>

# Ext4Dock

**Ext4Dock**은 독립형이며 GPL-2.0 Windows 사용자 모드 파일 시스템 드라이버, CLI, 시스템 트레이 서비스, 그리고 WebView2 GUI로, [WinFsp](https://winfsp.dev/)를 통해 Windows에서 현대적인 **ext4** 파티션과 디스크 이미지(`.img`)를 마운트하는 데 사용됩니다.

Ext4Dock은 [Mateuscruz19/Ext4Windows](https://github.com/Mateuscruz19/Ext4Windows)의 `v1.3.0`에서 독립적으로 분기한 프로젝트로, 대폭 강화한 내장 [lwext4](https://github.com/gkostka/lwext4) 엔진을 갖추고 있으며, **동시 읽기 및 쓰기 안정성**, **현대 ext4 기능 무결성 (`metadata_csum`, `metadata_csum_seed`, `64bit`, `dir_index`, `orphan_file`)**, **4Kn 섹터 정렬**, 그리고 **VC++ 재배포 패키지 없이 배포**에 중점을 둡니다.

---

## 주요 기능 및 수정 사항

### 내장 `lwext4` 엔진 강화 (`external/lwext4`)
- **블록 캐시 (`ext4_bcache`)**:
  - 명시적인 `on_lru` 추적을 갖춘 64비트 `lru_id`/`lru_ctr` (LRU RB트리 손상 및 32비트 와라퍼런을 제거).
  - `ext4_bcache_free`에서의 릴리스 빌드 이중 해제 보호 및 O(1) `TAILQ` 더러운 버퍼 목록 (O(N) `SLIST`를 대체).
  - `ext4_bcache_invalidate_lba`를 정확한 시작 조회 대신 `RB_NFIND`를 사용하도록 수정하여, 부분 범위 무효화가 더러운 버퍼를 남기지 않도록 함.
  - 기본 캐시 크기를 `2048` 블록으로 상향 (4 KiB 블록에 대해 8 MiB) 및 마운트/디바이스 슬롯을 `16`로 설정.
- **HTree 대용량 디렉터리 및 `metadata_csum` (`ext4_dir_idx`, `ext4_dir`)**:
  - 오류 경로에서 `dx_blocks` 소유권/리퍼카운트 누수를 수정했으며, `meta_csum` `node_limit`, 테일 `reserved` 제로화, `sizeof(struct ext4_dir_idx_entry)` 체크섬 크기 설정도 수정했습니다.
  - 분할 전 in-place 리프 압축(`ext4_dir_dx_compact_block`)을 추가했고, 분할 지점을 `[1, idx - 1]`로 클램프되는 실제 바이트 중간점으로 변경하여, 범위를 벗어난 `sort[mid - 1]` 충돌과 강한 삭제 + 긴/Unicode 재생성 워크로드에서 중복 항목 발생을 방지했습니다.
  - `need_append` 바이트-대-블록 계산, 인덱스/리프 할당 시 전체 블록 제로화, `de_len == 0` 보호, 블록 헤드의 free 슬롯 병합을 수정했습니다.
- **JBD2 저널링(`ext4_journal`)**:
  - `jbd_commit_csum_set`의 `to_be32`, `jbd_block_csum` 시퀀스 엔디안, v2 태그 체크섬 인코딩, 멀티-디스크립터 `JBD_FLAG_LAST_TAG`, 저널 블록 제로화, 그리고 와라퍼런드 체크포인트 루프를 수정했습니다.
  - `jbd_journal_flush_trans`을 최적화하여, 단일 커밋된 bcache flush에서 대체된 체크포인트 항목을 제거하고 중단 간에 `trans_id`를 보존하도록 했습니다.
- **64비트 엑스테ント, 스파스 쓰기 및 할당자 (`ext4_extent`, `ext4_fs`, `ext4_balloc`, `ext4_ialloc`, `ext4_bitmap`, `ext4_xattr`, `ext4`)**:
  - `ext4_ext_insert_leaf`의 앞붙기 버그를 수정했습니다(물리 블록을 저장하고 부모 엑스테ント 인덱스를 업데이트함) 및 병합 전에 미쓰기된 플래그를 일치시켰습니다.
  - `ext4_ext_find_goal` uint64 아래로 감소 오류를 수정하고, extent 체크섬 쓰기 반환을 `ext4_ext_dirty` / `ext4_ext_split_node`로 이동했으며, extent 제거 시 노출된 `ext4_block_set`을 `ext4_ext_drop_refs`로 대체했습니다.
  - 64비트 볼륨에서 32비트 블록그룹 곱셈 오버플로를 수정하고, `file_acl_high` 비트 시프트(`<< 32`), `ext4_fs_inode_to_goal_block`이 블록 주소 대신 그룹 ID를 반환하는 문제, 불연속 시작 시 `ext4_bmap_bit_find_clr`이 `i` 대신 `sbit`를 반환하는 문제, `ext4_ialloc` `bg_ref` 누수/ENOSPC 루프, `ext4_fwrite` 부분 블록 제로화, `ext4_removexattr` 이중 잠금 데드락을 수정했습니다.
  - `ext4_raw_inode_fill_by_ino` (디렉터리 탐색 중 O(1) inode 조회)과 `ext4_meta_set` (단일 트랜잭션 단위로 처리되는 메타데이터 업데이트)을 추가했습니다.

### WinFsp, 디스크 및 GUI 수정 (`src/`)
- **동시 핸들 안전성 및 탐색기 가시성**:
  - WinFsp 볼륨 매개변수에서 `UmFileContextIsUserContext2 = 1`을 활성화하여, 열린 모든 핸들은 각각 자신의 `Ext4FileContext`를 소유하게 함으로써 멀티스레드 부하 상황에서 동시 핸들 사용 후 해제로 인한 충돌을 방지함.
  - 고장난 `OnReadDirectory` 페이징을 WinFsp `DirectoryBuffer` + O(1) `ext4_raw_inode_fill_by_ino`로 대체하여, 탐색기에서 보이지 않는 폴더/단축된 목록 문제를 해결함 (업스트림 #8).
  - `global_ext4_mutex()`로 시리얼라이즈된 `lwext4` 접근을 구현하고, `OnGetSecurity`를 구현하며, `FILE_DIRECTORY_FILE` / `FILE_NON_DIRECTORY_FILE`를 강제 적용하고, EOF를 넘어서 이루어지는 스파스 쓰기와 `ReplaceIfExists` 이름 변경을 지원하며, 쓰기 백앤드 캐시 터뷴 + `FlushFileBuffers`를 `OnFlush` 및 `Unmount`에 연결했습니다.
- **4Kn 섹터 정렬 (업스트림 #10)**:
  - `sector_align.hpp`와 4096바이트 논리 섹터 디스크를 위한 정렬된 빠른 경로 및 읽기-수정-쓰기 대체 경로로의 전환을 위한 논리 섹터 크기 감지(`IOCTL_DISK_GET_DRIVE_GEOMETRY_EX` / `StorageAccessAlignmentProperty`)를 추가했습니다.
- **업스트림 PR 및 문제 흡수**:
  - `Mateuscruz19/Ext4Windows` PR #4 (UTF-8 BOM / CRLF GUI 스캔 결과 파서, #3 및 #9 수정) 및 PR #5 (독립형 `test_blockdev` 임시 ext4 이미지)를 흡수함.
  - 기본적으로 static MSVC CRT 링킹을 활성화함 (`/MT`, `EXT4DOCK_STATIC_CRT=ON`)하여 `ext4dock.exe`가 **`VCRUNTIME140.dll` / `MSVCP140.dll`에 대한 종속성을 0개** 갖도록 함 (upstream #7).
  - `GUI_OPEN_URL` (HTTPS 전용) 및 `GUI_OPEN_DRIVE` 검증을 강화했으며, `GUI_VIEW_LOGS`를 위한 대체 로그 파일 생성 기능을 추가함.

---

## 검증된 스트레스 테스트 결과

Windows 11 x64에서 `mke2fs 1.47.2`로 생성된 독립적인 **2 GiB** 현대형 ext4 이미지에 대하여 테스트됨:

```
Features: has_journal ext_attr resize_inode dir_index orphan_file filetype extent 64bit
          flex_bg metadata_csum_seed sparse_super large_file huge_file dir_nlink
          extra_isize metadata_csum
Geometry: 4096-byte blocks, 256-byte inodes, 131,072 inodes, 524,288 blocks
```

워크로드: 동시 16개 스레드가 단일 HTree 디렉터리에서 8,000개의 소규모 파일을 생성하고, 동시 읽기/복사, 3,200개의 성장/축소/알고리즘 오프라인 추가 수정, 동시 내디렉터 이름 변경 + 다른 디렉터리 이동 + `MOVEFILE_REPLACE_EXISTING` + 125자 및 유니코드 CJK 이름을 사용한 삭제/재생성, 중첩된 디렉터리 트리 작업, 512 MiB 순차 RW (`FILE_FLAG_NO_BUFFERING`), 그리고 64 MiB 희소 오더오프 쓰기, 그 후 순조로운 마운트 해제, 네이티브 Linux `e2fsck -f -n`, 그리고 Linux에서 읽기 전용으로 마운트된 상태에서 100% FNV-1a 64비트 해시 검증:

| 단계 / 검사 | 작업 부하 | 결과 | 오류 |
| :--- | :--- | :--- | :---: |
| 단계 1 — 생성 | `/bigdir` 내 16스레드 × 500파일 (8,000파일, 63.5 MiB) | `enum=8000/8000` (523.74 s) | **0** |
| 단계 2A — 읽기 검증 | 모든 8,000파일에 대한 16스레드 전체 읽기 반복 및 해시 검증 | `2,867.95 files/s`, `22.77 MB/s` (2.79 s) | **0** |
| 단계 2B — 수정 | 1,600회 크기 증가/감소 덮어쓰기 + 1,600회 비정렬 부가 | `3,200 ops` (270.58 s) | **0** |
| 단계 3 — 디렉터리/HTree 스트레스 | 이름 변경, 디렉터리 간 이동, 기존 파일 대체, 긴 이름 및 CJK 이름, 중첩 트리 | `bigdir=5600`, `moved_dir=1600` (711.47 s) | **0** |
| 단계 4A — 시퀀스 쓰기 | 512 MiB 시퀀스 쓰기 (`FILE_FLAG_NO_BUFFERING`) | **`68.77 MB/s`** (7.45 s) | **0** |
| Phase 4B — Seq Read | 512 MiB 순차 읽기 + FNV-1a 64 검증 | **`208.40 MB/s`**, `hash_ok=1` (2.46 s) | **0** |
| Phase 4C — Sparse OOO | 64 MiB `SetEndOfFile` + 16 오름차순이 아닌 1 MiB 쓰기 + zero-hole 검증 | `0.52 s` | **0** |
| Phase 5 — 최종 검증 (Win) | 생존한 모든 파일의 16스레드 검증 | `7,330 / 7,330` (2.13 s) | **0** |
| Linux `e2fsck -f -n` | 마운트 해제 후 직접 오프라인 fsck (저널 재플레이 필요 없음) | **종료 코드 `0`** (`7,385` 인덱스, `181,374` 블록, `0` 나쁜 블록) | **0** |
| Linux Cross-Verify | 읽기 전용 루프 마운트 + 100% FNV-1a 64 해시 및 디렉터리 검사 | `ok=7330`, `bad=0`, `missing=0`, `extra=0`, `bigdir=5600`, `moved_dir=1600` | **0** |

단위 테스트: **9 / 9 Catch2 세트 통과** (`scan_results`, `validation`, `string_utils`, `timestamps`, `permissions`, `format_size`, `blockdev`, `modern_ext4`, `bcache_dx`).

---

## 사용법

### 선행 조건
- Windows 10 또는 11 (64비트)
- [WinFsp](https://winfsp.dev/rel/) 2.1.25156 이상 (기본 `EXT4DOCK_STATIC_CRT=ON`로 빌드할 때 별도의 VC++ Redistributable는 필요하지 않음)

### CLI 명령어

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

## 소스에서 빌드

**VS 2022용 x64 Native Tools Command Prompt**를 열기 (git 서브모듈은 필요 없음 — `external/lwext4`와 `external/webview2`가 포함됨):

```bat
cmake -G Ninja -DCMAKE_BUILD_TYPE=Release -B build -S .
cmake --build build --config Release
ctest --test-dir build/tests --output-on-failure
```

기본적으로 `EXT4DOCK_STATIC_CRT=ON`은 MSVC 런타임을 정적로 연결하고 (`/MT`) `winfsp-x64.dll`을 `ext4dock.exe` 옆에 복사합니다. `-DEXT4DOCK_STATIC_CRT=OFF`을 전달하면 동적로 연결하도록 합니다 (`/MD`).

---

## 라이선스 및 원본 프로젝트 출처

**Ext4Dock**은 **GNU 일반 공중 사용 허가서 v2.0**에 따라 라이선스가 부여되었습니다([LICENSE](LICENSE) 참조).

Ext4Dock은 모든 upstream 저작권 표시를 보존하며 다음을 기반으로 구축됩니다:
- [Mateuscruz19/Ext4Windows](https://github.com/Mateuscruz19/Ext4Windows) — 저작권 (C) 2026 Mateus Cruz 및 기여자들 (GPL-2.0), 여기에는 PR #4 (Adiker) 및 PR #5 (Robislearning) 포함
- [gkostka/lwext4](https://github.com/gkostka/lwext4) — 저작권 (C) Grzegorz Kostka, Kaho Ng, HelenOS, FreeBSD 및 기여자들 (BSD-3-Clause / GPL-2.0 이중 라이선스)
- GPL-2.0 ext4 구현([Linux `fs/ext4`](https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/tree/fs/ext4), [bobranten/Ext4Fsd](https://github.com/bobranten/Ext4Fsd)) 및 MIT 라이선스 도구([althk/pengwin](https://github.com/althk/pengwin))와 교차 참조됨. GPL-3.0 코드는 포함되어 있지 않습니다.
