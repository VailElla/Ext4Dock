<p align="center">
  <a href="./README.md">English</a> &nbsp;·&nbsp; <a href="./README.zh-CN.md">简体中文</a> &nbsp;·&nbsp; <a href="./README.zh-TW.md">繁體中文</a> &nbsp;·&nbsp; <a href="./README.ja.md">日本語</a> &nbsp;·&nbsp; <a href="./README.ko.md">한국어</a><br>
  <a href="./README.es.md">Español</a> &nbsp;·&nbsp; <a href="./README.fr.md">Français</a> &nbsp;·&nbsp; <a href="./README.de.md">Deutsch</a> &nbsp;·&nbsp; <a href="./README.ru.md">Русский</a> &nbsp;·&nbsp; <strong>Português</strong>
</p>

# Ext4Dock

**Ext4Dock** é um driver de sistema de arquivos independente, em modo de usuário do Windows com GPL-2.0, serviço de bandeja de sistema e GUI WebView2 para montar partições **ext4** modernas e imagens de disco (`.img`) no Windows por meio de [WinFsp](https://winfsp.dev/).

Ext4Dock é uma fork independente de [Mateuscruz19/Ext4Windows](https://github.com/Mateuscruz19/Ext4Windows) (`v1.3.0` baseline), com um motor [lwext4](https://github.com/gkostka/lwext4) vendored e extensivamente reforçado, focado em **confiabilidade de leitura/escrita de alta concorrência**, **integridade das funcionalidades modernas do ext4 (`metadata_csum`, `metadata_csum_seed`, `64bit`, `dir_index`, `orphan_file`)**, **alinhamento de setor 4Kn** e **desenvolvimento zero-VC++-redistributável**.

---

## Destaques & Correções Principais

### Fortalecimento do motor `lwext4` vendido (`external/lwext4`)
- **Cache de bloqueio (`ext4_bcache`)**:
  - `lru_id`/`lru_ctr` de 64 bits com rastreamento explícito `on_lru` (elimina corrupção do RB-tree LRU e wrap-around de 32 bits).
  - Proteção contra double-free no build de liberação em `ext4_bcache_free` e lista de buffer sujo `TAILQ` de O(1) (substituindo `SLIST` de O(N).
  - Corrigido `ext4_bcache_invalidate_lba` para usar `RB_NFIND` em vez de busca por início exato, para que invalidações de intervalo parciais nunca deixem buffers velhos para trás.
  - Aumentado o tamanho padrão do cache para `2048` blocos (8 MiB para blocos de 4 KiB) e os slots de montagem/dispositivo para `16`.
- **HTree para diretórios grandes e `metadata_csum` (`ext4_dir_idx`, `ext4_dir`)**:
  - Corrigido vazamentos de propriedade/refcount de `dx_blocks` em caminhos de erro, `meta_csum` `node_limit`, zeragem de `reserved` no tail e dimensionamento do checksum de `sizeof(struct ext4_dir_idx_entry)`.
  - Adicionado compactação de folhas em lote (`ext4_dir_dx_compact_block`) antes da divisão e trocado o ponto de divisão para o meio dos bytes vivos limitado a `[1, idx - 1]`, evitando falhas `sort[mid - 1]` fora dos limites e entradas duplicadas sob cargas de trabalho pesadas de exclusão + recriação longa/Unicode.
  - Corrigido o cálculo de byte-vs-bloco de `need_append`, zeragem completa de blocos na alocação de índice/folha, proteção `de_len == 0` e coalescimento de espaços livres da cabeça do bloco.
- **JBD2 journaling (`ext4_journal`)**:
  - Corrigido `jbd_commit_csum_set` por falta de `to_be32`, endianidade da sequência de `jbd_block_csum`, codificação do checksum do tag v2, multi-descriptor `JBD_FLAG_LAST_TAG`, zeragem de blocos do journal e loops de checkpoint com wrap-around.
  - Otimizado `jbd_journal_flush_trans` para remover entradas de checkpoint substituídas em um único flush bcache com commit e preservar `trans_id` entre paradas.
- **Extensões de 64 bits, escritas esparsas e allocadores (`ext4_extent`, `ext4_fs`, `ext4_balloc`, `ext4_ialloc`, `ext4_bitmap`, `ext4_xattr`, `ext4`)**:
  - Corrigido bug de préposição de `ext4_ext_insert_leaf` (armazena o bloco físico e atualiza os índices de extensão pai) e combinou flags não escritas antes da fusão.
  - Corrigido o underflow de `ext4_ext_find_goal` uint64, movido o writeback da verificação de checksum de extensão para `ext4_ext_dirty` / `ext4_ext_split_node`, e substituído `ext4_block_set` bruto por `ext4_ext_drop_refs` na remoção de extensão.
  - Corrigidos os overflows de multiplicação de grupo de blocos de 32 bits em volumes de 64 bits, `file_acl_high` shift de bit (`<< 32`), `ext4_fs_inode_to_goal_block` que retorna ID de grupo em vez de endereço de bloco, `ext4_bmap_bit_find_clr` que retorna `sbit` em vez de `i` para inícios não alinhados, `ext4_ialloc` vazamento de `bg_ref`/loop ENOSPC, `ext4_fwrite` zerando blocos parciais, e deadlock de duplo bloqueio de `ext4_removexattr`.
  - Adicionados `ext4_raw_inode_fill_by_ino` (busca de inode O(1) durante enumeração de diretórios) e `ext4_meta_set` (atualizações de metadados em lote de transação única).

### WinFsp, correções de disco e GUI (`src/`)
- **Segurança de manipuladores concorrentes e visibilidade no Explorador**:
  - Habilitou `UmFileContextIsUserContext2 = 1` nos parâmetros de volume do WinFsp para que cada manipulador aberto tenha seu próprio `Ext4FileContext`, eliminando falhas de crash por uso de manipulador concorrente após liberação sob carga multi-threaded.
  - Substituiu a paginação corrompida de `OnReadDirectory` por `DirectoryBuffer` do WinFsp + `ext4_raw_inode_fill_by_ino` de O(1), corrigindo pastas invisíveis / listagens truncadas no Explorador (upstream #8).
  - Acesso serializado `lwext4` com `global_ext4_mutex()`, implementação de `OnGetSecurity`, aplicação de `FILE_DIRECTORY_FILE` / `FILE_NON_DIRECTORY_FILE`, suporte a escritas esparsas após EOF e renomeamentos `ReplaceIfExists`, e conexão de enfileiramento de cache de escrita de volta + `FlushFileBuffers` em `OnFlush` e `Unmount`.
- **Alinhamento de setor 4Kn (upstream #10)**:
  - Adicionado `sector_align.hpp` e detecção de tamanho de setor lógico (`IOCTL_DISK_GET_DRIVE_GEOMETRY_EX` / `StorageAccessAlignmentProperty`) com caminho rápido alinhado e fallback de leitura-modificar-escrever para discos de setor lógico de 4096 bytes.
- **Absorção de PRs e problemas upstream**:
  - Absorveu o PR #4 (`Mateuscruz19/Ext4Windows`) (UTF-8 BOM / parser de resultado de varredura GUI CRLF, correções #3 e #9) e o PR #5 (imagem ext4 temporária `test_blockdev` autônoma).
  - Ativou a vinculação estática do CRT MSVC por padrão (`/MT`, `EXT4DOCK_STATIC_CRT=ON`) para que `ext4dock.exe` tenha **nenhuma dependência de `VCRUNTIME140.dll` / `MSVCP140.dll`** (upstream #7).
  - Fortaleceu a validação de `GUI_OPEN_URL` (apenas HTTPS) e `GUI_OPEN_DRIVE`, e adicionou criação de arquivo de log de fallback para `GUI_VIEW_LOGS`.

---

## Resultados Verificados do Teste de Estresse

Testado no Windows 11 x64 contra uma imagem moderna ext4 independente de **2 GiB** criada com `mke2fs 1.47.2`:

```
Features: has_journal ext_attr resize_inode dir_index orphan_file filetype extent 64bit
          flex_bg metadata_csum_seed sparse_super large_file huge_file dir_nlink
          extra_isize metadata_csum
Geometry: 4096-byte blocks, 256-byte inodes, 131,072 inodes, 524,288 blocks
```

Carga de trabalho: 16 threads concorrentes criando 8.000 arquivos pequenos em um único diretório HTree, leitura/escrita concorrente, 3.200 modificações de crescimento/encolhimento/append desalinhado, renomeamento intra-diretório concorrente + movimentação entre diretórios + `MOVEFILE_REPLACE_EXISTING` + exclusão/recriação com nomes de 125 caracteres e Unicode CJK + operações de árvore de diretórios aninhadas, 512 MiB leitura/escrita sequencial (`FILE_FLAG_NO_BUFFERING`), e 64 MiB escritas esparsas fora de ordem, seguido por desmontagem graciosa, `e2fsck -f -n` nativo do Linux, e verificação de hash 64 bits FNV-1a 100% montado em leitura somente para escrita no Linux:

| Fase / Verificação | Carga de Trabalho | Resultado | Erros |
| :--- | :--- | :--- | :---: |
| Fase 1 — Criar | 16 threads × 500 arquivos (8.000 arquivos, 63,5 MiB) em `/bigdir` | `enum=8000/8000` (523,74 s) | **0** |
| Fase 2A — Leitura de Verificação | Leitura completa de 16 threads e verificação de hash de todos os 8.000 arquivos | `2,867.95 files/s`, `22.77 MB/s` (2,79 s) | **0** |
| Fase 2B — Modificar | 1.600 sobrescritas de crescimento/encolhimento + 1.600 adição não alinhada | `3,200 ops` (270,58 s) | **0** |
| Fase 3 — Estresse de Dir/HTree | Renomear, movimentar entre diretórios, substituir existentes, nomes longos e CJK, árvores aninhadas | `bigdir=5600`, `moved_dir=1600` (711,47 s) | **0** |
| Fase 4A — Escrita Sequencial | Escrita sequencial de 512 MiB (`FILE_FLAG_NO_BUFFERING`) | **`68.77 MB/s`** (7,45 s) | **0** |
| Fase 4B — Leitura Sequencial | Leitura sequencial de 512 MiB + verificação FNV-1a 64 | **`208.40 MB/s`**, `hash_ok=1` (2,46 s) | **0** |
| Fase 4C — OOO Espaçada | 64 MiB `SetEndOfFile` + 16 escritas de 1 MiB fora de ordem + verificação zero-hole | `0.52 s` | **0** |
| Fase 5 — Verificação Final (Win) | Verificação de 16 threads de todos os arquivos sobreviventes | `7,330 / 7,330` (2,13 s) | **0** |
| Linux `e2fsck -f -n` | fsck offline direto após desmontagem (não é necessário replay do journal) | **Código de saída `0`** (`7,385` inodes, `181,374` blocos, `0` blocos defeituosos) | **0** |
| Cross-Verify do Linux | Montagem loop somente leitura + 100% hash FNV-1a 64 e verificação de diretórios | `ok=7330`, `bad=0`, `missing=0`, `extra=0`, `bigdir=5600`, `moved_dir=1600` | **0** |

Testes unitários: **9 / 9 suites Catch2 passando** (`scan_results`, `validation`, `string_utils`, `timestamps`, `permissions`, `format_size`, `blockdev`, `modern_ext4`, `bcache_dx`).

---

## Uso

### Requisitos
- Windows 10 ou 11 (64-bit)
- [WinFsp](https://winfsp.dev/rel/) 2.1.25156 ou superior (não é necessário VC++ Redistributable separado quando compilado com o `EXT4DOCK_STATIC_CRT=ON` padrão)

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

## Compilar a partir do código-fonte

Abra um **x64 Native Tools Command Prompt for VS 2022** (não é necessário git submodules — `external/lwext4` e `external/webview2` estão incluídos):

```bat
cmake -G Ninja -DCMAKE_BUILD_TYPE=Release -B build -S .
cmake --build build --config Release
ctest --test-dir build/tests --output-on-failure
```

Por padrão, `EXT4DOCK_STATIC_CRT=ON` vincula o tempo de execução MSVC de forma estática (`/MT`) e copia `winfsp-x64.dll` ao lado de `ext4dock.exe`. Passe `-DEXT4DOCK_STATIC_CRT=OFF` para vincular de forma dinâmica (`/MD`).

---

## Licença e créditos dos projetos de origem

**Ext4Dock** está licenciado sob a **GNU General Public License v2.0** (ver [LICENSE](LICENSE)).

Ext4Dock preserva todas as notificações de direitos autorais upstream e se baseia em:
- [Mateuscruz19/Ext4Windows](https://github.com/Mateuscruz19/Ext4Windows) — Copyright (C) 2026 Mateus Cruz e colaboradores (GPL-2.0), incluindo PR #4 (Adiker) e PR #5 (Robislearning)
- [gkostka/lwext4](https://github.com/gkostka/lwext4) — Copyright (C) Grzegorz Kostka, Kaho Ng, HelenOS, FreeBSD e colaboradores (BSD-3-Clause / GPL-2.0 com dupla licença)
- Cruzada referência com implementações ext4 sob GPL-2.0 ([Linux `fs/ext4`](https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/tree/fs/ext4), [bobranten/Ext4Fsd](https://github.com/bobranten/Ext4Fsd)) e ferramentas licenciadas sob MIT ([althk/pengwin](https://github.com/althk/pengwin)). Nenhum código GPL-3.0 está incluído.
