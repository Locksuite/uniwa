# Unisoc UMS9117 / Mocor RTOS — Native Apps & Modding Skill

Open-source native Thumb-2 C applications and firmware modding skill for Unisoc UMS9117 / Mocor RTOS (240x320) feature phones.

## Contents

- `skill/` — `unisoc-mocor-modding` skill (`SKILL.md`, `scripts/pac_tool.py`, `resources/mocor_api.h`, `resources/linker.ld`, `references/firmware_map.md`) for inspecting `.pac` files, extracting partitions, searching strings, hooking menus/labels, and patching CRCs.
- `epub_reader/` — Document reader (EPUB, PDF including scanned-PDF decoders, DOCX, DOC, TXT, RTF, HTML) with Hebrew/nikud font rendering.
- `games/` — Native games collection (15 games, hub UI, per-game records, statistics, animations, chess engine).
- `zim_reader/` — Offline ZIM / Kiwix reader with Zstd decompression and Hebrew HTML rendering.

## Requirements

- `arm-none-eabi-gcc` (Arm GNU Toolchain)
- Python 3 (with `pillow` for asset/font generation scripts)
- Your own target `.pac` firmware file (inspect with `python3 skill/scripts/pac_tool.py info <your.pac>` and verify free `0x00` caves before linking).

## Compilation Flags

All native modules compile as freestanding Thumb-2 C with no writable `.data`/`.bss`:

```bash
arm-none-eabi-gcc -mcpu=cortex-a7 -mthumb -mno-unaligned-access -Os -ffreestanding -fno-builtin -nostdlib -T linker.ld ... -lgcc -o app.elf
```
