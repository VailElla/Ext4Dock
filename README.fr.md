<p align="center">
  <a href="./README.md">English</a> &nbsp;·&nbsp; <a href="./README.zh-CN.md">简体中文</a> &nbsp;·&nbsp; <a href="./README.zh-TW.md">繁體中文</a> &nbsp;·&nbsp; <a href="./README.ja.md">日本語</a> &nbsp;·&nbsp; <a href="./README.ko.md">한국어</a><br>
  <a href="./README.es.md">Español</a> &nbsp;·&nbsp; <strong>Français</strong> &nbsp;·&nbsp; <a href="./README.de.md">Deutsch</a> &nbsp;·&nbsp; <a href="./README.ru.md">Русский</a> &nbsp;·&nbsp; <a href="./README.pt-BR.md">Português</a>
</p>

# Ext4Dock

**Ext4Dock** est un pilote de système de fichiers en mode utilisateur Windows autonome, sous GPL v2.0, service dans la barre de système, interface graphique WebView2 pour monter des partitions **ext4** modernes et des images de disque (`.img`) sur Windows via [WinFsp](https://winfsp.dev/).

Ext4Dock est une fork indépendante de [Mateuscruz19/Ext4Windows](https://github.com/Mateuscruz19/Ext4Windows) (`v1.3.0` baseline) dotée d’un moteur [lwext4](https://github.com/gkostka/lwext4) vendorisé et largement renforcé, axée sur la **fiabilité de lecture-écriture à haute concurrence**, l’**intégrité des fonctionnalités ext4 modernes (`metadata_csum`, `metadata_csum_seed`, `64bit`, `dir_index`, `orphan_file`)**, l’**alignement des secteurs 4Kn**, et la **déploiement zero-VC++-redistributable**.

---

## Points forts & corrections clés

### Renforcement de l’environnement `lwext4` vendu (`external/lwext4`)
- **Cache bloquant (`ext4_bcache`)**:
  - `lru_id`/`lru_ctr` 64 bits avec suivi explicite `on_lru` (élimine les corruption du RB-tree LRU et le wrap-around à 32 bits).
  - Protection contre les double-free dans `ext4_bcache_free` et liste de tampons sales `TAILQ` en O(1) (remplacement de `SLIST` en O(N).
  - Correction de `ext4_bcache_invalidate_lba` pour utiliser `RB_NFIND` au lieu de recherche par début exact, afin que les invalidations de plages partielles ne laissent jamais de tampons invalides derrière.
  - Augmentation de la taille par défaut du cache à `2048` blocs (8 MiB pour des blocs de 4 KiB) et des emplacements de montage/appareils à `16`.
- **HTree pour les répertoires volumineux et `metadata_csum` (`ext4_dir_idx`, `ext4_dir`)**:
  - Corrigé les fuites d’appartenance/recensement de `dx_blocks` sur les chemins d’erreur, `meta_csum` `node_limit`, zérotage de tail `reserved`, et dimensionnement du checksum `sizeof(struct ext4_dir_idx_entry)`.
  - Ajout de la compaction des feuilles en place (`ext4_dir_dx_compact_block`) avant la division, et changement du point de division vers le milieu des octets vivants borné à `[1, idx - 1]`, ce qui empêche les plantages `sort[mid - 1]` hors limites et les entrées dupliquées sous des charges de travail lourdes de suppression + reconstruction longues/Unicode.
  - Corrigé le calcul byte-vs-block de `need_append`, le zérotage complet des blocs lors de l’allocation index/feuille, la garde `de_len == 0`, et la coalescence des emplacements libres à la tête du bloc.
- **Journaling JBD2 (`ext4_journal`)** :
  - Corrigé `jbd_commit_csum_set` : manque de `to_be32`, endianité de la séquence de `jbd_block_csum`, encodage du checksum de l’étiquette v2, `JBD_FLAG_LAST_TAG` multi-description, zéroing des blocs du journal, et boucles de point de contrôle à retour arrière.
  - Optimisé `jbd_journal_flush_trans` pour retirer les entrées de point de contrôle remplacées dans un seul flushe bcache commit et pour conserver `trans_id` entre les arrêts.
- **Extents 64 bits, écritures éparse et allocateurs (`ext4_extent`, `ext4_fs`, `ext4_balloc`, `ext4_ialloc`, `ext4_bitmap`, `ext4_xattr`, `ext4`)** :
  - Corrigé le bug de prépositionnement de `ext4_ext_insert_leaf` (stocke le bloc physique et met à jour les index d’extents parent) et ajusté les flags non écrits avant la fusion.
  - Corrigé l’overflow sous-dimensionnement de `ext4_ext_find_goal` uint64, déplacé l’écriture de la checksum d’étendue dans `ext4_ext_dirty` / `ext4_ext_split_node`, et remplacé `ext4_block_set` brut par `ext4_ext_drop_refs` lors de la suppression d’une étendue.
  - Corrigé les overflows de multiplication de groupes de blocs de 32 bits sur des volumes de 64 bits, le décalage de bit `file_acl_high` (`<< 32`), `ext4_fs_inode_to_goal_block` qui renvoie l’ID de groupe au lieu de l’adresse de bloc, `ext4_bmap_bit_find_clr` qui renvoie `sbit` au lieu de `i` pour les débuts non alignés, le leak de `bg_ref` dans `ext4_ialloc` / boucle ENOSPC, le zéroing partiel de bloc dans `ext4_fwrite`, et le blocage à double verrouillage dans `ext4_removexattr`.
  - Ajouté `ext4_raw_inode_fill_by_ino` (recherche d’inode O(1) lors de l’enumération des répertoires) et `ext4_meta_set` (mises à jour métadonnées par lots en une seule transaction).

### WinFsp, corrections de disque et de GUI (`src/`)
- **Sécurité des handles concurrents et visibilité dans l’Explorateur** :
  - Activation de `UmFileContextIsUserContext2 = 1` dans les paramètres de volume de WinFsp afin que chaque handle ouvert possède son propre `Ext4FileContext`, éliminant les plantages dus à l’utilisation de handles concurrents après libération sous charge multithreadée.
  - Remplacement de la pagination défaillante `OnReadDirectory` par `DirectoryBuffer` de WinFsp + O(1) `ext4_raw_inode_fill_by_ino`, corrigeant les dossiers invisibles / les listes tronquées dans l’Explorateur (upstream #8).
  - Accès sérialisé `lwext4` avec `global_ext4_mutex()`, implémentation `OnGetSecurity`, application de `FILE_DIRECTORY_FILE` / `FILE_NON_DIRECTORY_FILE`, prise en charge des écritures éparse passant au-delà de EOF et des renommages `ReplaceIfExists`, et intégration du nettoyage de la cache écriture-retour + `FlushFileBuffers` dans `OnFlush` et `Unmount`.
- **Alignement des secteurs 4Kn (upstream #10)**:
  - Ajout de `sector_align.hpp` et détection de la taille de secteur logique (`IOCTL_DISK_GET_DRIVE_GEOMETRY_EX` / `StorageAccessAlignmentProperty`) avec un chemin rapide aligné et un fallback écriture-modification-lecture pour les disques de taille de secteur logique de 4096 octets.
- **Absorption des PRs et des problèmes de l’upstream**:
  - Absorption du PR #4 (`Mateuscruz19/Ext4Windows`) (UTF-8 BOM / parser de résultats de scan GUI CRLF, corrections #3 & #9) et du PR #5 (image ext4 temporaire `test_blockdev` autonome).
  - Activation par défaut de l’association statique MSVC CRT (`/MT`, `EXT4DOCK_STATIC_CRT=ON`) afin que `ext4dock.exe` ait **aucune dépendance à `VCRUNTIME140.dll` / `MSVCP140.dll`** (upstream #7).
  - Renforcement de la validation de `GUI_OPEN_URL` (seulement HTTPS) et `GUI_OPEN_DRIVE`, et ajout de création de fichier de journal de fallback pour `GUI_VIEW_LOGS`.

---

## Résultats du test de stress vérifiés

Testé sur Windows 11 x64 contre une image ext4 moderne de **2 GiB** créée avec `mke2fs 1.47.2` :

```
Features: has_journal ext_attr resize_inode dir_index orphan_file filetype extent 64bit
          flex_bg metadata_csum_seed sparse_super large_file huge_file dir_nlink
          extra_isize metadata_csum
Geometry: 4096-byte blocks, 256-byte inodes, 131,072 inodes, 524,288 blocks
```

Charge de travail : 16 threads concurrents créant 8 000 petits fichiers dans un seul répertoire HTree, lecture/rappel concurrentes, 3 200 modifications de croissance/réduction/ajout/ajout décalé, renommage intra-dir concurrent + déplacement entre répertoires + `MOVEFILE_REPLACE_EXISTING` + suppression/recréation avec des noms de 125 caractères et Unicode CJK + opérations sur arbres de répertoires imbriqués, 512 MiB lecture/écriture séquentielle (`FILE_FLAG_NO_BUFFERING`), et 64 MiB écritures éparsees hors ordre, suivies d’un démontage gracieux, `e2fsck -f -n` natif Linux, et vérification de hachage 64 bits FNV-1a à 100 % sur lecture seule montée sur Linux :

| Phase / Vérification | Charge de travail | Résultat | Erreurs |
| :--- | :--- | :--- | :---: |
| Phase 1 — Création | 16 threads × 500 fichiers (8 000 fichiers, 63,5 Mo) dans `/bigdir` | `enum=8000/8000` (523,74 s) | **0** |
| Phase 2A — Lecture et vérification | Lecture complète à 16 threads et vérification des hachages de l’ensemble des 8 000 fichiers | `2,867.95 files/s`, `22.77 MB/s` (2,79 s) | **0** |
| Phase 2B — Modification | 1 600 écritures d’ajout/retrait + 1 600 ajouts non alignés | `3,200 ops` (270,58 s) | **0** |
| Phase 3 — Stress Dir/HTree | Renommages, déplacements entre dossiers, remplacement de fichiers existants, noms longs et CJK, arbres imbriqués | `bigdir=5600`, `moved_dir=1600` (711,47 s) | **0** |
| Phase 4A — Écriture séquentielle | Écriture séquentielle de 512 Mo (`FILE_FLAG_NO_BUFFERING`) | **`68.77 MB/s`** (7,45 s) | **0** |
| Phase 4B — Lecture séquentielle | Lecture séquentielle de 512 MiB + vérification FNV-1a 64 | **`208.40 MB/s`**, `hash_ok=1` (2,46 s) | **0** |
| Phase 4C — Sparse OOO | 64 MiB `SetEndOfFile` + 16 écritures de 1 MiB hors ordre + vérification zero-hole | `0.52 s` | **0** |
| Phase 5 — Vérification finale (Win) | Vérification à 16 threads de tous les fichiers survivants | `7,330 / 7,330` (2,13 s) | **0** |
| Linux `e2fsck -f -n` | FSck hors ligne direct après démontage (pas besoin de relecture du journal) | **Code d’exécution `0`** (`7,385`, `181,374`, `0` blocs corrompus) | **0** |
| Linux Cross-Verify | Montage en boucle en lecture seule + vérification 100 % du hash FNV-1a 64 et des répertoires | `ok=7330`, `bad=0`, `missing=0`, `extra=0`, `bigdir=5600`, `moved_dir=1600` | **0** |

Tests unitaires : **9 / 9 suites Catch2 passées** (`scan_results`, `validation`, `string_utils`, `timestamps`, `permissions`, `format_size`, `blockdev`, `modern_ext4`, `bcache_dx`).

---

## Utilisation

### Prérequis
- Windows 10 ou 11 (64 bits)
- [WinFsp](https://winfsp.dev/rel/) 2.1.25156 ou plus récent (aucun redistributable VC++ distinct n’est nécessaire lors de la compilation avec la valeur par défaut `EXT4DOCK_STATIC_CRT=ON`)

### Commandes CLI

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

## Construire à partir de la source

Ouvrez **x64 Native Tools Command Prompt for VS 2022** (aucun sous-module git n'est requis — `external/lwext4` et `external/webview2` sont inclus) :

```bat
cmake -G Ninja -DCMAKE_BUILD_TYPE=Release -B build -S .
cmake --build build --config Release
ctest --test-dir build/tests --output-on-failure
```

Par défaut, `EXT4DOCK_STATIC_CRT=ON` lie le runtime MSVC de manière statique (`/MT`) et copie `winfsp-x64.dll` à côté de `ext4dock.exe`. Passer `-DEXT4DOCK_STATIC_CRT=OFF` pour lier dynamiquement (`/MD`).

---

## Licence et attribution upstream

**Ext4Dock** est soumis à la **GNU General Public License v2.0** (voir [LICENSE](LICENSE)).

Ext4Dock conserve tous les avis de droits d’auteur en amont et s’appuie sur :
- [Mateuscruz19/Ext4Windows](https://github.com/Mateuscruz19/Ext4Windows) — Copyright (C) 2026 Mateus Cruz et contributeurs (GPL-2.0), y compris PR #4 (Adiker) et PR #5 (Robislearning)
- [gkostka/lwext4](https://github.com/gkostka/lwext4) — Copyright (C) Grzegorz Kostka, Kaho Ng, HelenOS, FreeBSD et contributeurs (BSD-3-Clause / GPL-2.0 sous double licence)
- Croisée avec les implémentations ext4 sous GPL-2.0 ([Linux `fs/ext4`](https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/tree/fs/ext4), [bobranten/Ext4Fsd](https://github.com/bobranten/Ext4Fsd)) et les outils sous licence MIT ([althk/pengwin](https://github.com/althk/pengwin)). Aucun code sous GPL-3.0 n’est inclus.
