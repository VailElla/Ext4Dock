<p align="center">
  <a href="./README.md">English</a> &nbsp;·&nbsp; <a href="./README.zh-CN.md">简体中文</a> &nbsp;·&nbsp; <a href="./README.zh-TW.md">繁體中文</a> &nbsp;·&nbsp; <a href="./README.ja.md">日本語</a> &nbsp;·&nbsp; <a href="./README.ko.md">한국어</a><br>
  <strong>Español</strong> &nbsp;·&nbsp; <a href="./README.fr.md">Français</a> &nbsp;·&nbsp; <a href="./README.de.md">Deutsch</a> &nbsp;·&nbsp; <a href="./README.ru.md">Русский</a> &nbsp;·&nbsp; <a href="./README.pt-BR.md">Português</a>
</p>

# Ext4Dock

**Ext4Dock** es un controlador de sistema de archivos independiente en modo usuario de Windows, bajo GPL 2.0, servicio en bandeja del sistema y GUI WebView2 para montar particiones **ext4** modernas e imágenes de disco (`.img`) en Windows mediante [WinFsp](https://winfsp.dev/).

Ext4Dock es una bifurcación independiente de [Mateuscruz19/Ext4Windows](https://github.com/Mateuscruz19/Ext4Windows) (`v1.3.0` baseline) con un motor [lwext4](https://github.com/gkostka/lwext4) vendored y ampliamente endurecido, centrado en **fiabilidad de lectura-escritura de alta concurrencia**, **integridad de funciones modernas de ext4 (`metadata_csum`, `metadata_csum_seed`, `64bit`, `dir_index`, `orphan_file`)**, **alineación de sectores 4Kn** y **despliegue zero-VC++-redistributable**.

---

## Destacados y correcciones clave

### Refinamiento del motor `lwext4` vendido (`external/lwext4`)
- **Caché de bloques (`ext4_bcache`)**:
  - `lru_id`/`lru_ctr` de 64 bits con seguimiento explícito `on_lru` (elimina la corrupción del RB-tree LRU y el recorrido de 32 bits).
  - Protección contra doble liberación en `ext4_bcache_free` y lista de buffers sucios `TAILQ` de O(1) (sustituyendo `SLIST` de O(N).
  - Se corrigió `ext4_bcache_invalidate_lba` para usar `RB_NFIND` en lugar de búsqueda de inicio exacto, de modo que las invalidaciones de rango parcial nunca dejan buffers caducados atrás.
  - Se aumentó el tamaño predeterminado de la caché a `2048` bloques (8 MiB para bloques de 4 KiB) y los espacios de montaje/dispositivo a `16`.
- **HTree para directorios grandes y `metadata_csum` (`ext4_dir_idx`, `ext4_dir`)**:
  - Se corrigieron fugas de propiedad/refcount de `dx_blocks` en rutas de error, `meta_csum` `node_limit`, ceroing de `reserved` en la cola y dimensionamiento del checksum de `sizeof(struct ext4_dir_idx_entry)`.
  - Se añadió compactación de hojas in-place (`ext4_dir_dx_compact_block`) antes de la división y se cambió el punto de división a la mediana de bytes vivos limitada a `[1, idx - 1]`, evitando colapsos de `sort[mid - 1]` fuera de límite y entradas duplicadas bajo cargas de trabajo intensas de eliminación + recreación larga/Unicode.
  - Se corrigió el cálculo de byte-vs-block de `need_append`, ceroing completo de bloques en la asignación de índice/hoja, la protección `de_len == 0` y la coalescencia de espacios libres de cabeza de bloque.
- **JBD2 de journaling (`ext4_journal`)**:
  - Se corrigieron `jbd_commit_csum_set`, la falta de `to_be32`, la endianidad de secuencia de `jbd_block_csum`, la codificación del checksum de etiqueta v2, el multi-descriptor `JBD_FLAG_LAST_TAG`, el cero de bloques del journal y los bucles de punto de comprobación con rotación alrededor del cero.
  - Se optimizó `jbd_journal_flush_trans` para retirar las entradas de punto de comprobación sustituidas en un único flush bcache comprometido y conservar `trans_id` a lo largo de las paradas.
- **Extensos de 64 bits, escrituras esparcidas y allocadores (`ext4_extent`, `ext4_fs`, `ext4_balloc`, `ext4_ialloc`, `ext4_bitmap`, `ext4_xattr`, `ext4`)**:
  - Se corrigió el error de preposición de `ext4_ext_insert_leaf` (almacena el bloque físico y actualiza los índices de extensos parentes) y se coincidieron las banderas no escritas antes de la fusión.
  - Se corrigió el desbordamiento de `ext4_ext_find_goal` uint64, se movió la escritura de checksum de extensión a `ext4_ext_dirty` / `ext4_ext_split_node`, y se reemplazó `ext4_block_set` sin contenido por `ext4_ext_drop_refs` al eliminar una extensión.
  - Se corrigieron los desbordamientos de multiplicación de grupos de bloques de 32 bits en volúmenes de 64 bits, el desplazamiento del bit `file_acl_high` (`<< 32`), `ext4_fs_inode_to_goal_block` que devuelve el ID de grupo en lugar de la dirección de bloque, `ext4_bmap_bit_find_clr` que devuelve `sbit` en lugar de `i` para inicios desalineados, el fuga de `bg_ref` en `ext4_ialloc` / bucle ENOSPC, el cero de bloques parciales en `ext4_fwrite`, y el bloqueo doble en `ext4_removexattr`.
  - Se añadieron `ext4_raw_inode_fill_by_ino` (búsqueda de inode O(1) durante la enumeración de directorios) y `ext4_meta_set` (actualizaciones de metadatos en batch de una sola transacción).

### WinFsp, correcciones de disco y GUI (`src/`)
- **Seguridad de manejo concurrente y visibilidad en Explorador**:
  - Se habilitó `UmFileContextIsUserContext2 = 1` en los parámetros de volumen de WinFsp para que cada manejo abierto posea su propio `Ext4FileContext`, eliminando caídas por uso de manejo concurrente después de liberación bajo carga multihilo.
  - Se reemplazó la paginación defectuosa de `OnReadDirectory` con `DirectoryBuffer` de WinFsp + O(1) `ext4_raw_inode_fill_by_ino`, corrigiendo carpetas invisibles / listados truncados en Explorador (upstream #8).
  - Acceso serializado a `lwext4` con `global_ext4_mutex()`, implementación de `OnGetSecurity`, aplicación de `FILE_DIRECTORY_FILE` / `FILE_NON_DIRECTORY_FILE`, soporte para escrituras esparcidas más allá del EOF y renombramientos con `ReplaceIfExists`, y conexión de limpieza de caché de escritura hacia atrás + `FlushFileBuffers` en `OnFlush` y `Unmount`.
- **Alineación de sector 4Kn (upstream #10)**:
  - Se añadieron `sector_align.hpp` y detección de tamaño de sector lógico (`IOCTL_DISK_GET_DRIVE_GEOMETRY_EX` / `StorageAccessAlignmentProperty`) con ruta rápida alineada y fallback de lectura-modificar-escritura para discos de tamaño de sector lógico de 4096 bytes.
- **Absorción de PRs e issues del upstream**:
  - Se absorbió el PR #4 (`Mateuscruz19/Ext4Windows`) (UTF-8 BOM / parser de resultados de escaneo GUI CRLF, correcciones #3 y #9) y el PR #5 (imagen ext4 temporal `test_blockdev` autónoma).
  - Se habilitó por defecto la vinculación estática de CRT de MSVC (`/MT`, `EXT4DOCK_STATIC_CRT=ON`) para que `ext4dock.exe` tenga **cero dependencia de `VCRUNTIME140.dll` / `MSVCP140.dll`** (upstream #7).
  - Se reforzó la validación de `GUI_OPEN_URL` (solo HTTPS) y `GUI_OPEN_DRIVE`, y se añadió la creación de archivo de registro de fallback para `GUI_VIEW_LOGS`.

---

## Resultados verificados de las pruebas de carga

Probado en Windows 11 x64 contra una imagen moderna ext4 de **2 GiB** independiente creada con `mke2fs 1.47.2`:

```
Features: has_journal ext_attr resize_inode dir_index orphan_file filetype extent 64bit
          flex_bg metadata_csum_seed sparse_super large_file huge_file dir_nlink
          extra_isize metadata_csum
Geometry: 4096-byte blocks, 256-byte inodes, 131,072 inodes, 524,288 blocks
```

Carga de trabajo: 16 hilos concurrentes que crean 8,000 archivos pequeños en un único directorio HTree, lectura/escritura concurrente, 3,200 modificaciones de crecimiento/encolchamiento/append desalineado, renombramiento intra-dir concurrente + movimiento cross-dir + `MOVEFILE_REPLACE_EXISTING` + eliminación/recreación con nombres de 125 caracteres y Unicode CJK + operaciones de árbol de directorios anidados, 512 MiB de escritura/lectura secuencial RW (`FILE_FLAG_NO_BUFFERING`), y 64 MiB de escrituras esparcidas fuera de orden, seguido de desmontaje tranquilo, `e2fsck -f -n` nativo de Linux, y verificación de hash 64 bits FNV-1a al 100% montado en modo lectura solamente en Linux:

| Fase / Comprobación | Carga de trabajo | Resultado | Errores |
| :--- | :--- | :--- | :---: |
| Fase 1 — Crear | 16 hilos × 500 archivos (8,000 archivos, 63,5 MiB) en `/bigdir` | `enum=8000/8000` (523.74 s) | **0** |
| Fase 2A — Leer y verificar | Lectura completa de 16 hilos y verificación de hash de todos los 8,000 archivos | `2,867.95 files/s`, `22.77 MB/s` (2.79 s) | **0** |
| Fase 2B — Modificar | 1,600 sobrescrituras de crecimiento/encolchamiento + 1,600 apendices desalineados | `3,200 ops` (270.58 s) | **0** |
| Fase 3 — Estrés de directorio/HTree | Renombrar, movimientos entre directorios, reemplazar existentes, nombres largos y CJK, árboles anidados | `bigdir=5600`, `moved_dir=1600` (711.47 s) | **0** |
| Fase 4A — Escritura secuencial | Escritura secuencial de 512 MiB (`FILE_FLAG_NO_BUFFERING`) | **`68.77 MB/s`** (7.45 s) | **0** |
| Fase 4B — Lectura secuencial | Lectura secuencial de 512 MiB + verificación FNV-1a 64 | **`208.40 MB/s`**, `hash_ok=1` (2.46 s) | **0** |
| Fase 4C — OOO esparcida | 64 MiB `SetEndOfFile` + 16 escrituras de 1 MiB fuera de orden + verificación de hueco cero | `0.52 s` | **0** |
| Fase 5 — Verificación final (Win) | Verificación de 16 hilos de todos los archivos supervivientes | `7,330 / 7,330` (2.13 s) | **0** |
| Linux `e2fsck -f -n` | fsck sin conexión directo tras desmontar (no es necesario replay del journal) | **Código de salida `0`** (`7,385` inodos, `181,374` bloques, `0` bloques defectuosos) | **0** |
| Cross-Verify de Linux | montaje en bucle de solo lectura + 100% hash FNV-1a 64 y comprobación de directorios | `ok=7330`, `bad=0`, `missing=0`, `extra=0`, `bigdir=5600`, `moved_dir=1600` | **0** |

Pruebas unitarias: **9 / 9 suites Catch2 aprobadas** (`scan_results`, `validation`, `string_utils`, `timestamps`, `permissions`, `format_size`, `blockdev`, `modern_ext4`, `bcache_dx`).

---

## Uso

### Requisitos previos
- Windows 10 o 11 (64 bits)
- [WinFsp](https://winfsp.dev/rel/) 2.1.25156 o superior (no se requiere VC++ Redistributable separado cuando se compila con el `EXT4DOCK_STATIC_CRT=ON` por defecto)

### Comandos CLI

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

## Compilar desde el código fuente

Abre **x64 Native Tools Command Prompt for VS 2022** (no se requieren submódulos git; `external/lwext4` y `external/webview2` están incluidos):

```bat
cmake -G Ninja -DCMAKE_BUILD_TYPE=Release -B build -S .
cmake --build build --config Release
ctest --test-dir build/tests --output-on-failure
```

Por defecto, `EXT4DOCK_STATIC_CRT=ON` vincula el tiempo de ejecución MSVC de forma estática (`/MT`) y copia `winfsp-x64.dll` junto a `ext4dock.exe`. Especifica `-DEXT4DOCK_STATIC_CRT=OFF` para vincularlo de forma dinámica (`/MD`).

---

## Licencia y créditos de los proyectos originales

**Ext4Dock** está licenciado bajo la **GNU General Public License v2.0** (véase [LICENSE](LICENSE)).

Ext4Dock conserva todos los avisos de derechos de autor de upstream y se basa en:
- [Mateuscruz19/Ext4Windows](https://github.com/Mateuscruz19/Ext4Windows) — Copyright (C) 2026 Mateus Cruz y colaboradores (GPL-2.0), incluidos PR #4 (Adiker) y PR #5 (Robislearning)
- [gkostka/lwext4](https://github.com/gkostka/lwext4) — Copyright (C) Grzegorz Kostka, Kaho Ng, HelenOS, FreeBSD y colaboradores (BSD-3-Clause / GPL-2.0 con doble licencia)
- Cruzada referencia con implementaciones ext4 bajo GPL-2.0 ([Linux `fs/ext4`](https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/tree/fs/ext4), [bobranten/Ext4Fsd](https://github.com/bobranten/Ext4Fsd)) y herramientas bajo licencia MIT ([althk/pengwin](https://github.com/althk/pengwin)). No se incluye código bajo GPL-3.0.
