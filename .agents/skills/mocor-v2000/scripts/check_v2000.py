#!/usr/bin/env python3
"""Static & artifact safety validator for UNIWA V2000 (MOCOR 20A).

Checks:
1. mocor_abi_catalog.json integrity & zero overlap between verified and forbidden APIs.
2. C/H sources in v2000_sms_v2: zero calls/references to forbidden APIs, every 0x88xxxxxx literal cataloged, safe WIN_IDs.
3. Compiled out/sms_v2.elf & out/sms_v2_payload.bin: .data==0, .bss==0, size<=256KB, stack<=512B, zero forbidden 32-bit words.
4. Binary & stock invariants: mmi_res_240X320.bin == 11,598,348 B, NO V5/V6 PDP firewall at 0x88B093FE, stock backups intact.
"""

from __future__ import annotations

import argparse
import json
import py_compile
import re
import struct
import shutil
import subprocess
import sys
from pathlib import Path

SKILL_DIR = Path(__file__).resolve().parent.parent
CATALOG_PATH = SKILL_DIR / "references" / "mocor_abi_catalog.json"

V2000_ROOT = Path(__file__).resolve().parents[4]
SMS_DIR = V2000_ROOT / "99_NO_FLASHEAR_DESARROLLO" / "v2000_sms_v2"
STOCK_DIR = V2000_ROOT / "99_NO_FLASHEAR_DESARROLLO" / "scratch" / "fw_b28b"
STOCK_USER_IMG = STOCK_DIR / "EXEC_USER_IMAGE.bin"
STOCK_MMI_RES = STOCK_DIR / "mmi_res_240X320.bin"
STOCK_PAC = V2000_ROOT / "02_BACKUP_STOCK_V05" / "CT16S_LS01_240X320_B28B_V2000_IPS_V05_10222025.pac"

OUT_DIR = SMS_DIR / "out"
ELF_PATH = OUT_DIR / "sms_v2.elf"
BIN_PATH = OUT_DIR / "sms_v2_payload.bin"
OUT_USER_IMG = OUT_DIR / "EXEC_USER_IMAGE.bin"
OUT_MMI_RES = OUT_DIR / "mmi_res_240X320.bin"
THEME_JSON = SMS_DIR / "theme_nokia.json"
THEME_GEN_H = SMS_DIR / "include" / "sms_v2_theme_gen.h"
THEME_SHEET = OUT_DIR / "preview_theme_sheet.png"
TOOLS_BIN = V2000_ROOT / "99_NO_FLASHEAR_DESARROLLO" / "tools" / "bin"


def find_tool(gnu_name: str, llvm_name: str) -> Path:
    """arm-none-eabi-* del repo o del PATH; si no hay, el equivalente clang/LLVM."""
    for cand in (TOOLS_BIN / f"{gnu_name}.exe", TOOLS_BIN / gnu_name):
        if cand.is_file():
            return cand
    found = shutil.which(gnu_name) or shutil.which(llvm_name)
    return Path(found) if found else TOOLS_BIN / f"{gnu_name}.exe"


GCC = find_tool("arm-none-eabi-gcc", "clang")
OBJDUMP = find_tool("arm-none-eabi-objdump", "llvm-objdump")
NM = find_tool("arm-none-eabi-nm", "llvm-nm")
CC_EXTRA = ["--target=arm-none-eabi", "-mfloat-abi=soft", "-Wno-string-concatenation"] if "clang" in GCC.name else []

USER_BASE = 0x88000000
MAX_STACK_BYTES = 512


def strip_c_comments(text: str) -> str:
    """Remove /* ... */ and // ... comments preserving line numbers."""
    out = []
    i = 0
    n = len(text)
    in_str = False
    quote = ""
    while i < n:
        ch = text[i]
        if in_str:
            out.append(ch)
            if ch == "\\" and i + 1 < n:
                out.append(text[i + 1])
                i += 2
                continue
            if ch == quote:
                in_str = False
            i += 1
        elif ch in ('"', "'"):
            in_str = True
            quote = ch
            out.append(ch)
            i += 1
        elif text.startswith("/*", i):
            end = text.find("*/", i + 2)
            if end < 0:
                end = n
            else:
                end += 2
            for c in text[i:end]:
                out.append("\n" if c == "\n" else " ")
            i = end
        elif text.startswith("//", i):
            end = text.find("\n", i + 2)
            if end < 0:
                end = n
            i = end
        else:
            out.append(ch)
            i += 1
    return "".join(out)


def analyze_elf_stack(elf_path: Path) -> list[tuple[int, str]]:
    res = subprocess.run([str(OBJDUMP), "-d", str(elf_path)], capture_output=True, text=True, check=True)
    # Despues de la ultima funcion viene .rodata y objdump lo muestra como si fuera codigo: contar solo hasta
    # donde termina cada funcion segun la tabla de simbolos.
    ends: dict[int, int] = {}
    for line in subprocess.run([str(NM), "-S", str(elf_path)], capture_output=True, text=True, check=True).stdout.splitlines():
        parts = line.split()
        if len(parts) == 4 and parts[2] in "tT":
            ends[int(parts[0], 16) & ~1] = (int(parts[0], 16) & ~1) + int(parts[1], 16)
    addr_re = re.compile(r"^\s*([0-9a-fA-F]+):\s")
    end = None
    cur_fn = None
    cur_stack = 0
    frames: list[tuple[int, str]] = []
    fn_re = re.compile(r"^[0-9a-fA-F]+\s+<([^>]+)>:")
    push_re = re.compile(r"\bpush(?:\.w)?\s+\{([^}]+)\}")
    sub_sp_re = re.compile(r"\bsub(?:\.w)?\s+sp,\s*(?:sp,\s*)?#(0x[0-9a-fA-F]+|\d+)")
    for line in res.stdout.splitlines():
        m_fn = fn_re.match(line)
        if m_fn:
            if cur_fn is not None:
                frames.append((cur_stack, cur_fn))
            cur_fn = m_fn.group(1)
            cur_stack = 0
            end = ends.get(int(line.split()[0], 16))
            continue
        m_addr = addr_re.match(line)
        if cur_fn is None or (end is not None and m_addr and int(m_addr.group(1), 16) >= end):
            continue
        m_push = push_re.search(line)
        if m_push:
            regs = [r.strip() for r in m_push.group(1).split(",") if r.strip()]
            cur_stack += len(regs) * 4
        m_sub = sub_sp_re.search(line)
        if m_sub:
            raw = m_sub.group(1)
            cur_stack += int(raw, 16) if raw.startswith("0x") else int(raw)
    if cur_fn is not None:
        frames.append((cur_stack, cur_fn))
    frames.sort(reverse=True)
    return frames


def run_strict_type_negative_tests() -> tuple[int, list[str]]:
    """Verify GCC -Werror rejects mixing IguiCtrlPtr/MmiCtrlHandle/MmiWinId/Color565/Color888."""
    inc = SMS_DIR / "include"
    cases = [
        (
            "IguiCtrlPtr->edit_clear",
            '#include "sms_v2.h"\nvoid t(IguiCtrlPtr p){ (void)msdk_edit_clear_all_str(p); }\n',
        ),
        (
            "IguiCtrlPtr->set_active",
            '#include "sms_v2.h"\nvoid t(IguiCtrlPtr p){ (void)msdk_mmk_set_active_ctrl(p, 1u); }\n',
        ),
        (
            "Color888->fill_rect",
            '#include "sms_v2.h"\nvoid t(Color888 c){ GUI_LCD_DEV_INFO d={0,0}; GUI_RECT_T r={0,20,10,30}; msdk_gui_fill_rect(&d, r, c); }\n',
        ),
        (
            "Color565->draw_ascii",
            '#include "sms_v2.h"\nvoid t(Color565 c){ GUI_LCD_DEV_INFO d={0,0}; sms_v2_draw_ascii(&d, 0, 20, 40, 36, "x", 12u, c, ALIGN_LEFT); }\n',
        ),
        (
            "MmiWinId->set_active",
            '#include "sms_v2.h"\nvoid t(MmiWinId w){ (void)msdk_mmk_set_active_ctrl(w, 1u); }\n',
        ),
        (
            "Color888->nokia_draw_rect",
            '#include "nokia_ui.h"\nvoid t(Color888 c){ GUI_LCD_DEV_INFO d={0,0}; nokia_draw_rect(&d, 0, 20, 40, 40, c); }\n',
        ),
        (
            "Color565->nokia_draw_ascii",
            '#include "nokia_ui.h"\nvoid t(Color565 c){ GUI_LCD_DEV_INFO d={0,0}; nokia_draw_ascii(&d, 0, 20, 40, 36, "x", 12u, c, ALIGN_LEFT); }\n',
        ),
        (
            "IguiCtrlPtr->nokia_edit_set_active",
            '#include "nokia_ui.h"\nvoid t(IguiCtrlPtr p){ nokia_edit_set_active(p, 1u); }\n',
        ),
    ]
    errs: list[str] = []
    # Control positivo: sin esto, un compilador mal configurado haria "fallar" todo y pareceria PASS
    ok_src = '#include "sms_v2.h"\n#include "nokia_ui.h"\nvoid t(MmiCtrlHandle h){ (void)msdk_edit_clear_all_str(h); }\n'
    ctl = subprocess.run(
        [str(GCC), *CC_EXTRA, "-mcpu=cortex-a7", "-mthumb", "-ffreestanding", "-fsyntax-only", "-Wall", "-Wextra", "-Werror", f"-I{inc}", "-x", "c", "-"],
        input=ok_src, text=True, capture_output=True,
    )
    if ctl.returncode != 0:
        errs.append(f"Strict type positive control does not compile: {ctl.stderr.strip()[:300]}")
    for name, src in cases:
        res = subprocess.run(
            [str(GCC), *CC_EXTRA, "-mcpu=cortex-a7", "-mthumb", "-ffreestanding", "-fsyntax-only", "-Wall", "-Wextra", "-Werror", f"-I{inc}", "-x", "c", "-"],
            input=src,
            text=True,
            capture_output=True,
        )
        if res.returncode == 0:
            errs.append(f"Strict type check '{name}' compiled cleanly instead of failing!")
    return len(cases), errs


def main() -> int:
    ap = argparse.ArgumentParser(description="Validate MOCOR V2000 ABI catalog, C sources, ELF, and binary invariants.")
    ap.add_argument("--skip-out", action="store_true", help="Skip compiled out/ artifact checks")
    ap.add_argument("--skip-type-tests", action="store_true", help="Skip GCC strict-type negative compilation checks")
    args = ap.parse_args()

    errors: list[str] = []
    warnings: list[str] = []

    if not CATALOG_PATH.is_file():
        print(f"[FAIL] Missing catalog: {CATALOG_PATH}", file=sys.stderr)
        return 1

    cat = json.loads(CATALOG_PATH.read_text(encoding="utf-8"))
    for key in ("target", "verified_apis", "forbidden_apis", "structs", "messages_and_keys", "window_id_registry", "protected_patches"):
        if key not in cat:
            errors.append(f"Catalog missing required key: {key}")

    verified_map: dict[int, dict] = {}
    for entry in cat.get("verified_apis", []):
        ev = int(entry["addr"], 16) & ~1
        verified_map[ev] = entry

    forbidden_map: dict[int, dict] = {}
    for entry in cat.get("forbidden_apis", []):
        ev = int(entry["addr"], 16) & ~1
        forbidden_map[ev] = entry

    overlap = sorted(set(verified_map) & set(forbidden_map))
    if overlap:
        errors.append(f"Catalog overlap between verified_apis and forbidden_apis: {[hex(x) for x in overlap]}")

    hook_sites = {int(a, 16) & ~1 for a in cat.get("protected_patches", {}).get("hook_sites_user_image", [])}
    allowed_set = set(verified_map) | hook_sites

    # Scan C and H sources (comments stripped)
    apps_dir = SMS_DIR / "apps"
    app_files = sorted(list(apps_dir.rglob("*.h")) + list(apps_dir.rglob("*.c"))) if apps_dir.is_dir() else []
    c_files = sorted(list((SMS_DIR / "include").glob("*.h")) + list((SMS_DIR / "src").glob("*.c")) + app_files)
    if not c_files:
        errors.append(f"No C/H files found under {SMS_DIR}")

    allocated_ids = cat.get("window_id_registry", {}).get("allocated", {})
    for path in c_files:
        stripped = strip_c_comments(path.read_text(encoding="utf-8", errors="replace"))
        for lineno, line in enumerate(stripped.splitlines(), 1):
            for m in re.finditer(r"\b0x88[0-9a-fA-F]{6}\b", line):
                val = int(m.group(0), 16)
                ev = val & ~1
                if ev in forbidden_map:
                    # Only sdk_SFS_CreateFile declaration in v2000_sdk.h is permitted; never in src/*.c!
                    if path.name == "v2000_sdk.h" and ev == 0x88351CF2 and "sdk_SFS_CreateFile" in line:
                        continue
                    errors.append(f"{path.name}:{lineno}: forbidden Stock addr {m.group(0)} ({forbidden_map[ev]['name']})")
                elif ev not in allowed_set:
                    errors.append(f"{path.name}:{lineno}: uncataloged 0x88 addr {m.group(0)} (inspect & catalog first)")
            if path.parent.name == "src" and re.search(r"\bsdk_SFS_CreateFile\b", line):
                errors.append(f"{path.name}:{lineno}: calls forbidden sdk_SFS_CreateFile")
            if path.name == "sms_v2.h":
                if re.search(r"#define\s+(WIN_SMSV2_|CTRL_SMSV2_)\w+\s+0x00070[fF]", line):
                    errors.append(f"sms_v2.h:{lineno}: unsafe WIN/CTRL ID in 0x00070Fxx range")
            if apps_dir in path.parents and path.suffix == ".h":
                m_id = re.search(r"#define\s+((?:WIN|CTRL)_[A-Z0-9_]+)\s+(0x[0-9a-fA-F]+)u?\b", line)
                if m_id:
                    sym_name, raw_hex = m_id.group(1), m_id.group(2)
                    wid_val = int(raw_hex, 16)
                    norm_hex = f"0x{wid_val:08X}"
                    if not (0x003E0100 <= wid_val <= 0x003EFFFF):
                        errors.append(f"{path.name}:{lineno}: {sym_name}={norm_hex} outside app range 0x003E0100..0x003EFFFF")
                    elif norm_hex not in allocated_ids:
                        errors.append(f"{path.name}:{lineno}: {sym_name}={norm_hex} not registered in mocor_abi_catalog.json")

    print(f"[OK] Catalog ({len(verified_map)} verified, {len(forbidden_map)} forbidden) & {len(c_files)} C/H files checked")

    # Strict type negative compilation checks
    if not args.skip_type_tests:
        if not GCC.is_file():
            warnings.append(f"GCC not found at {GCC}; skipped strict-type negative checks")
        else:
            n_cases, t_errs = run_strict_type_negative_tests()
            errors.extend(t_errs)
            if not t_errs:
                print(f"[OK] Strict-type safety ({n_cases}/{n_cases} negative GCC -Werror checks rejected)")

    # Theme JSON <-> generated C header sync & WCAG RGB565 contrast check (read-only)
    if str(SMS_DIR) not in sys.path:
        sys.path.insert(0, str(SMS_DIR))
    import nokia_theme_res
    import validate_theme

    if not THEME_JSON.is_file():
        errors.append(f"Missing declarative theme: {THEME_JSON}")
    elif not THEME_GEN_H.is_file():
        errors.append(f"Missing generated theme header: {THEME_GEN_H} (run nokia_theme_res.py --gen-header)")
    else:
        expected_h = nokia_theme_res.render_c_theme_header(nokia_theme_res.load_theme(THEME_JSON))
        actual_h = THEME_GEN_H.read_text(encoding="utf-8")
        if expected_h != actual_h:
            errors.append(f"theme_nokia.json and {THEME_GEN_H.name} are out of sync; run build or nokia_theme_res.py --gen-header")
        else:
            print(f"[OK] theme_nokia.json <-> {THEME_GEN_H.name} in sync")

        wcag_ok, wcag_results, wcag_warnings = validate_theme.validate_theme_contrast(
            THEME_JSON,
            OUT_MMI_RES if not args.skip_out else None,
            STOCK_MMI_RES,
        )
        warnings.extend(wcag_warnings)
        if not wcag_ok:
            failed_ids = [r["id"] for r in wcag_results if not r["passed"]]
            errors.append(f"WCAG/RGB565 contrast check failed on: {failed_ids}")
        else:
            print(f"[OK] WCAG/RGB565 contrast ({len(wcag_results)}/{len(wcag_results)} pairs passed)")

    # Stock backups presence
    for p in (STOCK_USER_IMG, STOCK_MMI_RES, STOCK_PAC):
        if not p.is_file():
            errors.append(f"Missing Stock reference file: {p}")

    if not args.skip_out:
        # 3a. ELF section sizes & stack frames
        if not ELF_PATH.is_file() or not BIN_PATH.is_file():
            errors.append(f"Missing compiled output ({ELF_PATH} / {BIN_PATH}); run build_v2000_sms_v2.py")
        else:
            if not OBJDUMP.is_file():
                warnings.append(f"OBJDUMP not found at {OBJDUMP}; skipped .data/.bss/stack check")
            else:
                hdrs = subprocess.run([str(OBJDUMP), "-h", str(ELF_PATH)], capture_output=True, text=True, check=True).stdout
                text_sz = data_sz = bss_sz = 0
                for line in hdrs.splitlines():
                    parts = line.split()
                    if len(parts) >= 3 and parts[1] in (".text", ".data", ".bss"):
                        sz = int(parts[2], 16)
                        if parts[1] == ".text":
                            text_sz = sz
                        elif parts[1] == ".data":
                            data_sz = sz
                        elif parts[1] == ".bss":
                            bss_sz = sz
                if data_sz != 0 or bss_sz != 0:
                    errors.append(f"Non-zero static RAM sections in ELF: .data=0x{data_sz:x}, .bss=0x{bss_sz:x}")
                frames = analyze_elf_stack(ELF_PATH)
                top5 = frames[:5]
                if top5 and top5[0][0] > MAX_STACK_BYTES:
                    errors.append(f"Max stack frame {top5[0][0]} B ({top5[0][1]}) exceeds {MAX_STACK_BYTES} B limit")
                print(f"[OK] ELF .text=0x{text_sz:x}, .data=0, .bss=0, top stack={top5[:3]}")

            payload = BIN_PATH.read_bytes()
            max_p = cat["target"]["payload_max_bytes"]
            if len(payload) == 0 or len(payload) > max_p:
                errors.append(f"Payload size {len(payload)} out of range (1..{max_p})")
            for off in range(0, len(payload) - 3, 4):
                w = struct.unpack_from("<I", payload, off)[0]
                if (w & ~1) in forbidden_map:
                    errors.append(f"sms_v2_payload.bin+0x{off:x}: embeds forbidden word 0x{w:08x} ({forbidden_map[w & ~1]['name']})")
            print(f"[OK] Payload {len(payload):,} B <= {max_p:,} B, zero forbidden literals")

        # 3b. mmi_res exact size & NO V5/V6 PDP firewall
        expected_res_sz = cat["target"]["mmi_res_exact_size"]
        if not OUT_MMI_RES.is_file():
            errors.append(f"Missing {OUT_MMI_RES}")
        else:
            sz = OUT_MMI_RES.stat().st_size
            if sz != expected_res_sz:
                errors.append(f"mmi_res_240X320.bin size {sz} != expected {expected_res_sz}")
            else:
                print(f"[OK] mmi_res_240X320.bin size == {sz:,} B")

        if OUT_USER_IMG.is_file() and STOCK_USER_IMG.is_file():
            pdp_off = int(cat["protected_patches"]["no_pdp_firewall"]["addr"], 16) - USER_BASE
            with STOCK_USER_IMG.open("rb") as f1, OUT_USER_IMG.open("rb") as f2:
                f1.seek(pdp_off)
                f2.seek(pdp_off)
                b_stock = f1.read(16)
                b_out = f2.read(16)
            if b_stock != b_out:
                errors.append(f"NO-V5/V6 invariant violated at 0x{USER_BASE + pdp_off:08x}: stock={b_stock.hex()} out={b_out.hex()}")
            else:
                print(f"[OK] NO V5/V6 PDP firewall preserved at 0x{USER_BASE + pdp_off:08x}")
        elif not OUT_USER_IMG.is_file():
            errors.append(f"Missing {OUT_USER_IMG}")

        if not THEME_SHEET.is_file():
            errors.append(f"Missing theme contact sheet {THEME_SHEET}; run verify_emulation_v2.py or validate_theme.py")
        else:
            print(f"[OK] Theme contact sheet present: {THEME_SHEET.name}")

    phase3_files = [
        SMS_DIR / "emulator" / "__init__.py",
        SMS_DIR / "emulator" / "symbols.py",
        SMS_DIR / "emulator" / "mocor_emu.py",
        SMS_DIR / "sim_run.py",
        SMS_DIR / "sim_gui.py",
    ]
    missing_p3 = [p.name for p in phase3_files if not p.is_file()]
    if missing_p3:
        errors.append(f"Missing Phase 3 emulator files: {missing_p3}")
    else:
        for p3 in phase3_files:
            try:
                py_compile.compile(str(p3), doraise=True)
            except py_compile.PyCompileError as exc:
                errors.append(f"Syntax error in {p3.name}: {exc}")
        if not any("Syntax error in" in e for e in errors):
            print("[OK] Phase 3 semi-native emulator suite present (emulator/, sim_run.py, sim_gui.py)")

    # Phase 4 reusable library, template generator & registered apps
    phase4_files = [
        SMS_DIR / "include" / "nokia_ui.h",
        SMS_DIR / "src" / "nokia_ui.c",
        SMS_DIR / "apps_registry.json",
        SMS_DIR / "new_app_template" / "create_app.py",
        SMS_DIR / "new_app_template" / "app_template.h.in",
        SMS_DIR / "new_app_template" / "app_template.c.in",
        SMS_DIR / "new_app_template" / "README.md",
    ]
    missing_p4 = [p.name for p in phase4_files if not p.is_file()]
    if missing_p4:
        errors.append(f"Missing Phase 4 files: {missing_p4}")
    else:
        create_app_py = SMS_DIR / "new_app_template" / "create_app.py"
        try:
            py_compile.compile(str(create_app_py), doraise=True)
            dry = subprocess.run(
                [sys.executable, str(create_app_py), "check_dry", "--title", "Check", "--dry-run"],
                capture_output=True,
                text=True,
            )
            if dry.returncode != 0:
                errors.append(f"create_app.py --dry-run failed: {dry.stderr.strip() or dry.stdout.strip()}")
        except py_compile.PyCompileError as exc:
            errors.append(f"Syntax error in create_app.py: {exc}")

        reg_data = json.loads((SMS_DIR / "apps_registry.json").read_text(encoding="utf-8"))
        reg_apps = reg_data.get("apps", [])
        if not args.skip_out and ELF_PATH.is_file():
            nm_exe = NM
            if nm_exe.is_file():
                nm_out = subprocess.run([str(nm_exe), str(ELF_PATH)], capture_output=True, text=True, check=True).stdout
                elf_syms = {parts[2] for line in nm_out.splitlines() if len(parts := line.split()) >= 3}
                for app in reg_apps:
                    if app.get("enabled", True):
                        esym = app.get("entry_symbol", "")
                        if esym and esym not in elf_syms:
                            errors.append(f"Registered app {app.get('name')} entry symbol {esym} missing from sms_v2.elf")
        if not any("create_app.py" in e or "Phase 4" in e or "entry symbol" in e for e in errors):
            print(f"[OK] Phase 4 nokia_ui + new_app_template + {len(reg_apps)} registered app(s) verified")

    for w in warnings:
        print(f"[WARN] {w}")
    if errors:
        for e in errors:
            print(f"[FAIL] {e}", file=sys.stderr)
        return 1
    print("CHECK V2000: ALL SAFETY INVARIANTS PASSED!")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
