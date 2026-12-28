---
name: mocor-v2000
description: >-
  Guides safe firmware patching, UI/UX redesign, resource editing, and reverse
  engineering on the UNIWA V2000 (Unisoc MOCOR 20A / ThreadX, UMS9117). Use
  whenever editing C/H code in v2000_sms_v2, modifying mmi_res_240X320.bin or
  .pac builds, inspecting Stock V05 binaries, or ingesting newly discovered
  MOCOR APIs, structs, or crashers into the workspace catalog.
---

# MOCOR V2000 Development Skill

Environment & verified ABI knowledge base for **UNIWA V2000** (`UMS9117` Cortex-A7 Thumb-2, `240x320` RGB565, Stock V05 `CT16S_LS01_240X320_B28B_V2000_IPS_V05_10222025.pac`).

**Current state (2026-12-25, branch `rom-mejorada-v3`)**: ROM V3 (1,500 threaded SMS + voice dictation over 4G) is built and passes every test that needs no phone. It has **not** run on hardware. Read section 26 of `04_DOCUMENTACION/ARCHIVO_MAESTRO_V2000.md` first; `04_DOCUMENTACION/PLAN_ROM_V3.md` is the hardware test plan.

## Golden Safety Rules (Never Violate)

1. **Zero static RAM in C payload (`0x88D24000`)**: The bootloader does NOT initialize `.data` or `.bss`. Maintain **`.data == 0`**, **`.bss == 0`**, heap (`SmsV2Runtime`, `SmsV2Store` and `threads[]`, each `< 64 KB` via `SCI_ALLOCA`), and stack frames `<= 512 B` (deepest call chain `<= 1280 B`). Compile with `-O2 -Wall -Wextra -Werror -mno-unaligned-access`: `SCTLR.A = 1`, so one unaligned access reboots the phone.
2. **Never guess a Stock address**: Every `0x88xxxxxx` address in C/Python must be verified in [mocor_abi_catalog.json](./references/mocor_abi_catalog.json) or disassembled first with [inspect_stock_api.py](./scripts/inspect_stock_api.py).
3. **Never call `forbidden_apis`**: 16 Stock addresses cause crashes/reboots (`MMK_DispatchWinMsg` recursion, mid-func `IM_GetType`, `SFS_CreateFile`, `GUISTR_DrawTextByOffset`, 4 that are text strings, etc.). Run [check_v2000.py](./scripts/check_v2000.py) to enforce automatically.
4. **Preserve Stock invariants**:
   - Native StatusBar (`y = 0..17`, `18 px`) stays untouched (`UI_HDR_Y0 >= 18`, never use `WIN_TAG_HIDE_STATUS`).
   - Do NOT touch Stock backups (`01_FLASHEAR_AQUI`, `02_BACKUP_STOCK_V05`, `03_MI_BACKUP_CELULAR`, `scratch/fw_b28b/`).
   - Keep `NO V5/V6` PDP firewall (`0x88B093FE` untouched), Kosher `K1`–`K8`, VoLTE `V1`–`V4`, and `mmi_res_240X320.bin == 11,598,348 B`.

5. **Never flood or block the MMI task**: each SMS status change or delete posts one confirmation to a 500-slot queue, and overflow reboots the phone, so bulk work runs in batches (`JOB_VENTANA`). Never call `sci_gethostbyname_ext` (`0x8832f2bc`): it freezes the screen for up to 10 s.
6. **Stay on Stock V05**: V09 and every G3 ROM carry a hidden module that builds requests with the IMSI (master file, 26.1). Never contact the servers named inside a firmware.

## Decision Matrix (Read Only What You Need)

| Task | Read First | Key Tool / File |
| :--- | :--- | :--- |
| Edit SMS V2 UI, screens, or C logic | [mocor_architecture.md](./references/mocor_architecture.md) | `99_NO_FLASHEAR_DESARROLLO/v2000_sms_v2/src/*.c`, `include/nokia_ui.h`, `include/v2000_sdk_strict.h`, `include/sms_v2_theme_gen.h` |
| Change dictation: phone side | `99_NO_FLASHEAR_DESARROLLO/dictado/PROTOCOLO.md` | `v2000_sms_v2/src/sms_v2_voice*.c`, `src/voz/*.c`, `dictado/verificacion/firmware_e2e.py` |
| Change dictation: server | `99_NO_FLASHEAR_DESARROLLO/dictado/LEEME.md` | `dictado/servidor/vd_servidor/*.py`, `dictado/pruebas/correr.py` |
| Touch the SMS list, status or sending | [mocor_architecture.md](./references/mocor_architecture.md) section 5 | `src/sms_v2_store.c`, `src/sms_v2_main.c`, `dictado/verificacion/lista_real.py` |
| Create a new Nokia S30+ app (`0x003E0100+`) | [mocor_architecture.md](./references/mocor_architecture.md) | `99_NO_FLASHEAR_DESARROLLO/v2000_sms_v2/new_app_template/create_app.py`, `apps_registry.json`, `include/nokia_ui.h` |
| Change colors, icons, clock digits, splash, wallpaper | [mmi_res_guide.md](./references/mmi_res_guide.md) | `99_NO_FLASHEAR_DESARROLLO/v2000_sms_v2/theme_nokia.json`, `nokia_theme_res.py`, `validate_theme.py` |
| Reverse-engineer a Stock V05 function | [mocor_abi_catalog.json](./references/mocor_abi_catalog.json) | [inspect_stock_api.py](./scripts/inspect_stock_api.py) |
| Emulate UI headless, test fault detectors, or run PC GUI | [mocor_architecture.md](./references/mocor_architecture.md) | `99_NO_FLASHEAR_DESARROLLO/v2000_sms_v2/emulator/mocor_emu.py`, `sim_run.py`, `sim_gui.py` |
| Add newly learned MOCOR facts/APIs from another task | [ingest_knowledge.md](./references/ingest_knowledge.md) | [add_discovery.py](./scripts/add_discovery.py) |
| Advance environment roadmap (Phases 1–4) | `C:\V2000\04_DOCUMENTACION\PLAN_ENTORNO_MOCOR_V2000.md` | All 4 phases completed (`ARCHIVO_MAESTRO_V2000.md`) |

## Standard Build & Verification Pipeline

After **every** change to `v2000_sms_v2`:

```powershell
cd C:\V2000\99_NO_FLASHEAR_DESARROLLO\v2000_sms_v2
python build_v2000_sms_v2.py
python verify_emulation_v2.py
python sim_run.py --scenario all --verify-detectors
python sim_gui.py --smoke-test
python validate_theme.py
python C:\V2000\.agents\skills\mocor-v2000\scripts\check_v2000.py
```

`sim_gui.py` needs `tkinter` and a display. The checks that find the most bugs run on Linux or WSL (`pip install ziglang`, plus `dictado/pruebas/requirements.txt`):

```bash
cd 99_NO_FLASHEAR_DESARROLLO
sh v2000_sms_v2/host_sim/run_sim.sh          # real SMS logic, 1,500 SMS, known bugs, fuzz
sh v2000_sms_v2/host_sim/comprobar_arm.sh    # ARM gates: .data/.bss, alignment, stack
python3 dictado/pruebas/correr.py            # dictation client, server, installer
# against the ORIGINAL firmware code in Unicorn: <stock.pac> out/EXEC_USER_IMAGE.bin out/sms_v2.elf
python3 dictado/verificacion/lista_real.py ... 2 500
python3 dictado/verificacion/firmware_e2e.py ...
```

The output is `out/V2000_ROM_V3.pac`. If it changes, update its size and SHA-256 in `PLAN_ROM_V3.md`. A bug fix needs a test that fails on the old code.

Then visually inspect `out/preview_theme_sheet.png` and `out/preview_*.png` via `read_file` and update `C:\V2000\04_DOCUMENTACION\ARCHIVO_MAESTRO_V2000.md` before answering.

## Ingesting New MOCOR Knowledge

When asked *"mira este proyecto y agregale lo que aprendiste de MOCOR"* (or after verifying any new Stock API, struct offset, crasher, window ID, or `mmi_res` slot), follow [ingest_knowledge.md](./references/ingest_knowledge.md):

1. Disassemble & verify in Stock (`inspect_stock_api.py 0x88xxxxxx`).
2. Record via `add_discovery.py api|forbidden|struct|window-id|res-slot|note ...`.
3. Update the relevant markdown guide in `./references/`.
4. Run `check_v2000.py` to confirm zero schema/conflict errors.
