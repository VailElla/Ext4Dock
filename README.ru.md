<p align="center">
  <a href="./README.md">English</a> &nbsp;·&nbsp; <a href="./README.zh-CN.md">简体中文</a> &nbsp;·&nbsp; <a href="./README.zh-TW.md">繁體中文</a> &nbsp;·&nbsp; <a href="./README.ja.md">日本語</a> &nbsp;·&nbsp; <a href="./README.ko.md">한국어</a><br>
  <a href="./README.es.md">Español</a> &nbsp;·&nbsp; <a href="./README.fr.md">Français</a> &nbsp;·&nbsp; <a href="./README.de.md">Deutsch</a> &nbsp;·&nbsp; <strong>Русский</strong> &nbsp;·&nbsp; <a href="./README.pt-BR.md">Português</a>
</p>

# Ext4Dock

**Ext4Dock** — это автономный драйвер файловой системы в режиме пользователя Windows по лицензии GPL-2.0, CLI, сервис в системном лотке и GUI WebView2 для монтирования современных разделов **ext4** и образов дисков (`.img`) в Windows с помощью [WinFsp](https://winfsp.dev/).

Ext4Dock — независимый fork проекта [Mateuscruz19/Ext4Windows](https://github.com/Mateuscruz19/Ext4Windows) (`v1.3.0` базовая версия), использующий вендоризированный и широко защищённый движок [lwext4](https://github.com/gkostka/lwext4), ориентированный на **надёжность чтения-записи с высокой конкурентностью**, **современную целостность функций ext4 (`metadata_csum`, `metadata_csum_seed`, `64bit`, `dir_index`, `orphan_file`)**, **4Kn-ориентацию секторов** и **развертывание zero-VC++-редистрибутибельного формата**.

---

## Основные моменты и ключевые исправления

### Усиление движка `lwext4` с вендорингом (`external/lwext4`)
- **Кэш блоков (`ext4_bcache`)**:
  - 64-битные `lru_id`/`lru_ctr` с явным отслеживанием `on_lru` (устранение повреждений RB-дерева LRU и переполнения 32-битного диапазона).
  - Защита от двойного освобождения в релизной сборке в `ext4_bcache_free` и список битых буферов `TAILQ` с O(1) (замена O(N) `SLIST`).
  - Исправлен `ext4_bcache_invalidate_lba`: используется `RB_NFIND` вместо поиска по точному началу, чтобы частичные ининвалидации диапазонов никогда не оставляли устаревшие буферы.
  - Увеличен стандартный размер кэша до `2048` блоков (8 МиБ для блоков 4 КиБ) и слотов mount/device до `16`.
- **HTree для больших каталогов и `metadata_csum` (`ext4_dir_idx`, `ext4_dir`)**:
  - Устранили утечки владения/счёта референций `dx_blocks` на путях ошибок, `meta_csum` `node_limit`, нулевание `reserved` в конце, а также размерность контрольной суммы `sizeof(struct ext4_dir_idx_entry)`.
  - Добавили внутреннюю компаксификацию листьев (`ext4_dir_dx_compact_block`) перед разделением и перенесли точку разделения на середину байтов живого файла, ограниченную на `[1, idx - 1]`, что предотвращает сбои `sort[mid - 1]` за пределами буфера и дублирующиеся записи при интенсивных рабочих нагрузках удаления + повторного создания длинных/Unicode объектов.
  - Устранили расчёт `need_append` байтов против блоков, полное нулевание блоков при выделении индекса/листа, защиту `de_len == 0` и объединение свободных слотов в начале блока.
- **Дневка JBD2 (`ext4_journal`)**:
  - Исправлено отсутствие `to_be32` в `jbd_commit_csum_set`, эндианность последовательности `jbd_block_csum`, кодирование контрольного суммарного числа тегов v2, многодекстрэктор `JBD_FLAG_LAST_TAG`, нулевание блоков журнала и циклы контрольных точек с обращением в конец диапазона.
  - Оптимизирован `jbd_journal_flush_trans` для удаления заменённых записей контрольных точек в одном выполненном бкач-флуш и сохранения `trans_id` между остановками.
- **64-битные экстенты, спарс-записи и аллокаторы (`ext4_extent`, `ext4_fs`, `ext4_balloc`, `ext4_ialloc`, `ext4_bitmap`, `ext4_xattr`, `ext4`)**:
  - Исправлено ошибку предпоследовательности в `ext4_ext_insert_leaf` (сохраняет физический блок и обновляет индексы родительского экстента) и сопоставление незаписанных флагов перед объединением.
  - Исправлено переполнение `ext4_ext_find_goal` uint64, перенесено запись контрольной суммы extent в `ext4_ext_dirty` / `ext4_ext_split_node`, а при удалении extent заменено обычное `ext4_block_set` на `ext4_ext_drop_refs`.
  - Исправлены переполнения при умножении блок-групп в 32-битном формате на 64-битных томах, сдвиг бита `file_acl_high` (`<< 32`), `ext4_fs_inode_to_goal_block`, возвращающий ID группы вместо адреса блока, `ext4_bmap_bit_find_clr`, возвращающий `sbit` вместо `i` для неуказанных начальных точек, утечка `bg_ref` в `ext4_ialloc` / цикл ENOSPC, нулевание частичных блоков в `ext4_fwrite`, а также deadlock при двойном блокировании в `ext4_removexattr`.
  - Добавлены `ext4_raw_inode_fill_by_ino` (поиск inode O(1) во время перечисления каталогов) и `ext4_meta_set` (батч-обновления метаданных в рамках одного транзакции).

### WinFsp, исправления диска и GUI (`src/`)
- **Безопасность одновременных обработчиков и видимость в Explorer**:
  - Включено `UmFileContextIsUserContext2 = 1` в параметрах тома WinFsp, чтобы каждый открытый обработчик имел собственный `Ext4FileContext`, что устраняет сбои из-за использования обработчиков после освобождения при многопоточной нагрузке.
  - Заменено повреждённое `OnReadDirectory` пагинация на `DirectoryBuffer` WinFsp + O(1) `ext4_raw_inode_fill_by_ino`, исправляющее невидимые папки / сокращённые списки в Explorer (upstream #8).
  - Сериализованный доступ к `lwext4` с `global_ext4_mutex()`, реализация `OnGetSecurity`, принудительное применение `FILE_DIRECTORY_FILE` / `FILE_NON_DIRECTORY_FILE`, поддержка спарс-записей за пределами EOF и переименований `ReplaceIfExists`, а также интеграция очистки кэша записей обратно + `FlushFileBuffers` в `OnFlush` и `Unmount`.
- **Архитектурная выравнивание секторов 4Kn (upstream #10)**:
  - Добавлены `sector_align.hpp` и обнаружение логического размера сектора (`IOCTL_DISK_GET_DRIVE_GEOMETRY_EX` / `StorageAccessAlignmentProperty`) с выровненным быстрым путем и резервным вариантом чтение-изменение-запись для дисков с логическими секторами размером 4096 байт.
- **Поглощены PR и проблемы из upstream**:
  - Из `Mateuscruz19/Ext4Windows` перенесены PR #4 (разбор результатов сканирования с UTF-8 BOM и CRLF в графическом интерфейсе, исправления #3 и #9) и PR #5 (отдельный временный образ ext4 для `test_blockdev`).
  - По умолчанию включён статический связыватель MSVC CRT (`/MT`, `EXT4DOCK_STATIC_CRT=ON`) — так `ext4dock.exe` имеет **нулевую зависимость от `VCRUNTIME140.dll` / `MSVCP140.dll`** (upstream #7).
  - Усилена проверка `GUI_OPEN_URL` (только HTTPS) и `GUI_OPEN_DRIVE`, а также добавлена альтернативная создание лог-файла для `GUI_VIEW_LOGS`.

---

## Проверенные результаты стресс-теста

Проверено на Windows 11 x64 на основе независимого **2 ГБ** современного образа ext4, созданного с помощью `mke2fs 1.47.2`:

```
Features: has_journal ext_attr resize_inode dir_index orphan_file filetype extent 64bit
          flex_bg metadata_csum_seed sparse_super large_file huge_file dir_nlink
          extra_isize metadata_csum
Geometry: 4096-byte blocks, 256-byte inodes, 131,072 inodes, 524,288 blocks
```

Работа: 16 параллельных потоков, создающих 8 000 малых файлов в одном каталоге HTree, параллельный чтение-запись, 3 200 изменений типа увеличения/уменьшения/некорректного добавления, параллельное переименование внутри каталога + перемещение между каталогами + `MOVEFILE_REPLACE_EXISTING` + удаление/пересоздание с именами длиной 125 символов и Unicode CJK + операции с вложенными деревьями каталогов, 512 МБ последовательного RW (`FILE_FLAG_NO_BUFFERING`), и 64 МБ спарс-записей в неправильном порядке, за которыми следует гармоничное размонтирование, нативный Linux `e2fsck -f -n`, и 100% проверка хеша FNV-1a 64-битного на монтировании в режиме только чтения на Linux:

| Фаза / Проверка | Работа | Результат | Ошибки |
| :--- | :--- | :--- | :---: |
| Фаза 1 — Создание | 16 потоков × 500 файлов (8 000 файлов, 63,5 МБ) в `/bigdir` | `enum=8000/8000` (523,74 с) | **0** |
| Фаза 2A — Чтение и проверка | Полное чтение-возврат с 16 потоками и проверка хеша всех 8 000 файлов | `2,867.95 files/s`, `22.77 MB/s` (2,79 с) | **0** |
| Фаза 2B — Изменение | 1 600 перезаписей увеличения/уменьшения + 1 600 добавлений несогласованного размещения | `3,200 ops` (270,58 с) | **0** |
| Фаза 3 — Стресс директории/HTree | Переименование, перемещение между директориями, замена существующих, длинные и CJK-имена, вложенные деревья | `bigdir=5600`, `moved_dir=1600` (711,47 с) | **0** |
| Фаза 4A — Запись последовательной | Запись последовательной 512 МБ (`FILE_FLAG_NO_BUFFERING`) | **`68.77 MB/s`** (7,45 с) | **0** |
| Фаза 4B — последовательный чтение | 512 МБ последовательного чтения + проверка FNV-1a 64 | **`208.40 MB/s`**, `hash_ok=1` (2,46 с) | **0** |
| Фаза 4C — спарс OOO | 64 МБ `SetEndOfFile` + 16 записей размером 1 МБ вне порядка + проверка zero-hole | `0.52 s` | **0** |
| Фаза 5 — окончательная проверка (Win) | проверка на 16 потоков для всех оставшихся файлов | `7,330 / 7,330` (2,13 с) | **0** |
| Linux `e2fsck -f -n` | прямая офлайн-проверка файловой системы после размонтирования (не требуется повторное воспроизведение журнала) | **код выхода `0`** (`7,385`, `181,374`, `0` повреждённых блоков) | **0** |
| Linux Cross-Verify | монтирование в цикле только для чтения + 100% хеш FNV-1a 64 и проверка каталогов | `ok=7330`, `bad=0`, `missing=0`, `extra=0`, `bigdir=5600`, `moved_dir=1600` | **0** |

Тесты единиц: **9 / 9 сборок Catch2 проходят** (`scan_results`, `validation`, `string_utils`, `timestamps`, `permissions`, `format_size`, `blockdev`, `modern_ext4`, `bcache_dx`).

---

## Использование

### Требования
- Windows 10 или 11 (64-бит)
- [WinFsp](https://winfsp.dev/rel/) 2.1.25156 или новее (не требуется отдельный VC++ Redistributable при компиляции с параметром `EXT4DOCK_STATIC_CRT=ON`)

### Команды CLI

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

## Строение из источника

Откройте **x64 Native Tools Command Prompt for VS 2022** (не требуются git-подмодули — включены `external/lwext4` и `external/webview2`):

```bat
cmake -G Ninja -DCMAKE_BUILD_TYPE=Release -B build -S .
cmake --build build --config Release
ctest --test-dir build/tests --output-on-failure
```

По умолчанию `EXT4DOCK_STATIC_CRT=ON` связывает библиотеку MSVC в статическом режиме (`/MT`) и копирует `winfsp-x64.dll` рядом с `ext4dock.exe`. Передайте `-DEXT4DOCK_STATIC_CRT=OFF`, чтобы связывать её в динамическом режиме (`/MD`).

---

## Лицензия и атрибуция upstream

**Ext4Dock** лицензируется по **GNU General Public License v2.0** (см. [LICENSE](LICENSE)).

Ext4Dock сохраняет все уведомления об авторских правах из upstream и опирается на:
- [Mateuscruz19/Ext4Windows](https://github.com/Mateuscruz19/Ext4Windows) — Copyright (C) 2026 Mateus Cruz и соавторы (GPL-2.0), включая PR #4 (Adiker) и PR #5 (Robislearning)
- [gkostka/lwext4](https://github.com/gkostka/lwext4) — Copyright (C) Grzegorz Kostka, Kaho Ng, HelenOS, FreeBSD и соавторы (BSD-3-Clause / GPL-2.0 двойная лицензия)
- Кросс-ссылки на реализации ext4 по GPL-2.0 ([Linux `fs/ext4`](https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/tree/fs/ext4), [bobranten/Ext4Fsd](https://github.com/bobranten/Ext4Fsd)) и инструментарий под лицензией MIT ([althk/pengwin](https://github.com/althk/pengwin)). Включённого кода GPL-3.0 нет.
