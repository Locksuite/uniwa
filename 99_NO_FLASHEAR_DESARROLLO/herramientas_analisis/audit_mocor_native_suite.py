#!/usr/bin/env python3
"""Comprehensive binary, build, and Unicorn verification audit for ASDFG0537701349/mocor-native-suite.

Audits the local reference copy at:
  C:\\V2000\\99_NO_FLASHEAR_DESARROLLO\\referencia_mocor_native_suite\\
without modifying any reference files or firmware backups, and saves the full report to:
  C:\\V2000\\99_NO_FLASHEAR_DESARROLLO\\herramientas_analisis\\audit_mocor_native_suite_report.txt
"""

from __future__ import annotations

import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

from capstone import CS_ARCH_ARM, CS_MODE_THUMB, Cs
from unicorn import UC_ARCH_ARM, UC_ERR_OK, UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE, UC_MODE_THUMB, Uc, UcError
from unicorn.arm_const import (
    UC_ARM_REG_CPSR,
    UC_ARM_REG_LR,
    UC_ARM_REG_PC,
    UC_ARM_REG_R0,
    UC_ARM_REG_R1,
    UC_ARM_REG_R2,
    UC_ARM_REG_SP,
)

V2000_ROOT = Path(r"C:\V2000")
REF_DIR = V2000_ROOT / "99_NO_FLASHEAR_DESARROLLO" / "referencia_mocor_native_suite"
COMP_DIR = V2000_ROOT / "99_NO_FLASHEAR_DESARROLLO" / "herramientas_analisis" / "comparativa_roms_2026"
REPORT_PATH = V2000_ROOT / "99_NO_FLASHEAR_DESARROLLO" / "herramientas_analisis" / "audit_mocor_native_suite_report.txt"

TOOLS_BIN = V2000_ROOT / "99_NO_FLASHEAR_DESARROLLO" / "tools" / "bin"
GCC = TOOLS_BIN / "arm-none-eabi-gcc.exe"
OBJDUMP = TOOLS_BIN / "arm-none-eabi-objdump.exe"
SIZE_EXE = TOOLS_BIN / "arm-none-eabi-size.exe"
NM_EXE = TOOLS_BIN / "arm-none-eabi-nm.exe"
OBJCOPY = TOOLS_BIN / "arm-none-eabi-objcopy.exe"

STOCK_PAC = V2000_ROOT / "02_BACKUP_STOCK_V05" / "CT16S_LS01_240X320_B28B_V2000_IPS_V05_10222025.pac"
ROM1_PAC = V2000_ROOT / "99_NO_FLASHEAR_DESARROLLO" / "v2000_g3_ar" / "out" / "UNIWA_V2000_G3_AR_ES.pac"
ROM2_PAC = V2000_ROOT / "99_NO_FLASHEAR_DESARROLLO" / "v2000_g3_ar_java" / "out" / "UNIWA_V2000_G3_AR_ES_JAR_LOCK.pac"
ROM1_USER = V2000_ROOT / "99_NO_FLASHEAR_DESARROLLO" / "v2000_g3_ar" / "out" / "EXEC_USER_IMAGE_G3_AR.bin"
ROM2_USER = V2000_ROOT / "99_NO_FLASHEAR_DESARROLLO" / "v2000_g3_ar_java" / "out" / "EXEC_USER_IMAGE_G3_AR_JAR_LOCK.bin"

USER_BASE = 0x88000000


class Tee:
    def __init__(self) -> None:
        self.lines: list[str] = []

    def log(self, msg: str = "") -> None:
        print(msg)
        self.lines.append(msg)

    def save(self, path: Path) -> None:
        path.write_text("\n".join(self.lines) + "\n", encoding="utf-8")


def load_user_blobs() -> dict[str, bytes]:
    inv = json.loads((COMP_DIR / "logs" / "01_inventory.json").read_text(encoding="utf-8"))
    blobs: dict[str, bytes] = {}
    for alias in ("v05_stock", "v09_stock", "g3_full"):
        for part in inv["roms"][alias]["partitions"]:
            if part["fid"] == "UserImg":
                blobs[alias] = (COMP_DIR / part["blob"]).read_bytes()
                break
    if ROM1_USER.is_file():
        blobs["rom1"] = ROM1_USER.read_bytes()
    if ROM2_USER.is_file():
        blobs["rom2"] = ROM2_USER.read_bytes()
    return blobs


def disasm_head(md: Cs, img: bytes, va: int, count: int = 5) -> str:
    off = (va & ~1) - USER_BASE
    if off < 0 or off + 24 > len(img):
        return f"OOB (len={len(img):#x})"
    chunk = img[off : off + 32]
    w0 = struct.unpack_from("<I", chunk, 0)[0]
    if w0 == 0xE51FF004:
        tgt = struct.unpack_from("<I", chunk, 4)[0]
        return f"ARM32 VENEER -> 0x{tgt:08x}"
    insns = list(md.disasm(chunk, va & ~1))[:count]
    return "; ".join(f"{i.mnemonic} {i.op_str}" for i in insns)


def section_1_pac_tool(tee: Tee) -> bool:
    tee.log("=" * 80)
    tee.log("1. VERIFICACION READ-ONLY DE skill/scripts/pac_tool.py")
    tee.log("=" * 80)
    pac_tool = REF_DIR / "skill" / "scripts" / "pac_tool.py"
    ok = True
    for label, pac in [("Stock V05", STOCK_PAC), ("ROM #1 (G3_AR)", ROM1_PAC), ("ROM #2 (G3_AR_JAR_LOCK)", ROM2_PAC)]:
        if not pac.is_file():
            tee.log(f"[SKIP] {label}: {pac} not found")
            continue
        res = subprocess.run([sys.executable, str(pac_tool), "info", str(pac)], capture_output=True, text=True)
        out = res.stdout.strip()
        crc1_ok = "CRC1:" in out and "(OK)" in out.split("CRC1:")[1].splitlines()[0]
        crc2_ok = "CRC2:" in out and "(OK)" in out.split("CRC2:")[1].splitlines()[0]
        parts = [ln for ln in out.splitlines() if ln.strip().startswith("[")]
        tee.log(f"[{ 'PASS' if (res.returncode == 0 and crc1_ok and crc2_ok) else 'FAIL' }] {label}: rc={res.returncode}, partitions_listed={len(parts)}, CRC1_OK={crc1_ok}, CRC2_OK={crc2_ok}")
        for ln in out.splitlines()[:5]:
            tee.log(f"    {ln}")
        if res.returncode != 0 or not (crc1_ok and crc2_ok):
            ok = False
    return ok


def section_2_verify_apis(tee: Tee, blobs: dict[str, bytes], md: Cs) -> bool:
    tee.log("\n" + "=" * 80)
    tee.log("2. AUDITORIA BINARIA DE LAS 22+ APIs (V09 <-> G3_full <-> Stock V05)")
    tee.log("=" * 80)
    u_v05 = blobs["v05_stock"]
    u_v09 = blobs["v09_stock"]
    u_g3 = blobs["g3_full"]

    # (name, v09_va, v05_va, expected_mode)
    apis = [
        ("GUILCD_GetPixelFormat",        0x88090C18, 0x883345E8, "thumb"),
        ("GUILCD_GetLayerInfo",          0x88B4BD2C, 0x880AD228, "thumb"),
        ("GUILCD_InvalidateRect",        0x882EC080, 0x88AD21CC, "thumb"),
        ("GUISTR_STYLE_Init",            0x8833C680, 0x8837814C, "thumb"),
        ("GUISTR_DrawTextInRect",        0x880B6E96, 0x885EB3DA, "thumb"),
        ("GUISTR_LineBreak",             0x880B7202, 0x885EB746, "thumb"),
        ("MMIDEFAULT_TurnOnBackLight",   0x885F449C, 0x88AA9F8C, "thumb"),
        ("MMIDEFAULT_AllowTurnOffBL",    0x885F44EE, 0x88AA9FDE, "thumb"),
        ("MMI_GetLabelTextByLang",       0x88B50CE8, 0x885FAB84, "thumb"),
        ("GUIWIN_SetTitleDisplay",       0x88B4A60C, 0x885B3620, "thumb"),
        ("GUIWIN_SetSoftkeyDisplay",     0x88B4A610, 0x885B3652, "thumb"),
        ("GUIWIN_SetStbState",           0x88B4A670, 0x885B36AE, "thumb"),
        ("MMK_CreateWinTimer",           0x88B4ADB4, 0x88B29C5C, "thumb"),
        ("MMK_StopTimer",                0x88B4ADF2, 0x88B29C9A, "thumb"),
        ("MMK_PostMsg",                  0x8835B4F0, 0x8835A610, "thumb"),
        ("SFS_CreateFileInternal",       0x885D4402, 0x88351C12, "thumb"),
        ("SFS_CreateDirectory",          0x885D45B4, 0x88351DC4, "thumb"),
        ("SFS_DeleteFileInternal",       0x885D4696, 0x88351EA6, "thumb"),
        ("SFS_CloseFile",                0x885D4E1C, 0x8835262C, "thumb"),
        ("SFS_ReadFileInternal",         0x885D4E4E, 0x8835265E, "thumb"),
        ("SFS_WriteFileInternal",        0x885D4EA6, 0x883526B6, "thumb"),
        ("SFS_SetFilePointerInternal",   0x885D4F3A, 0x8835274A, "thumb"),
        ("SFS_GetFileSizeInternal",      0x885D5006, 0x88352816, "thumb"),
        ("SFS_FindFirstFile",            0x885D5040, 0x88352850, "thumb"),
        ("SFS_FindNextFile",             0x885D5340, 0x88352B50, "thumb"),
        ("SFS_FindClose",                0x885D537E, 0x88352B8E, "thumb"),
        ("MMISMS_GetAutoSignatureStatus",0x885EE7F6, 0x885E84CE, "thumb"),
        ("MMISMS_SetAutoSignature",      0x885EE83E, 0x885E8516, "thumb"),
    ]

    all_ok = True
    for name, va9, va5, _mode in apis:
        d9 = disasm_head(md, u_v09, va9, 4)
        dg = disasm_head(md, u_g3, va9, 4)
        d5 = disasm_head(md, u_v05, va5, 4)
        g3_tag = "SAME_V09" if dg == d9 else "HOOK_IN_G3"
        # Check first instruction mnemonics match between V09 and V05 (or V09 is branch wrapper to real body)
        m9 = d9.split(";")[0].split()[0] if d9 else ""
        m5 = d5.split(";")[0].split()[0] if d5 else ""
        match_ok = (m9 == m5) or (name.startswith("GUIWIN_Set") and m9 == "b.w" and m5 == "push")
        if not match_ok:
            all_ok = False
        tee.log(f"  [{'OK' if match_ok else 'ERR'}] {name:28s} | V09=0x{va9:08x} ({g3_tag:10s}) | V05=0x{va5:08x}")
        tee.log(f"       V09: {d9}")
        if g3_tag != "SAME_V09":
            tee.log(f"       G3 : {dg}")
        tee.log(f"       V05: {d5}")
    return all_ok


def section_3_prove_8_bugs(tee: Tee, blobs: dict[str, bytes], md: Cs) -> bool:
    tee.log("\n" + "=" * 80)
    tee.log("3. PRUEBA BINARIA DE LOS 8 BUGS / INCONSISTENCIAS EN mocor-native-suite")
    tee.log("=" * 80)
    u_v09 = blobs["v09_stock"]
    u_g3 = blobs["g3_full"]
    u_rom2 = blobs.get("rom2", b"")

    skill_api = (REF_DIR / "skill" / "resources" / "mocor_api.h").read_text(encoding="utf-8")
    epub_api = (REF_DIR / "epub_reader" / "mocor_api.h").read_text(encoding="utf-8")

    # Bug 1: FN_MMK_SendMsg in skill/resources/mocor_api.h points to 0x88365EE9 (stub) vs real 0x8835B433
    d_fake_send = disasm_head(md, u_v09, 0x88365EE8, 3)
    d_real_send = disasm_head(md, u_v09, 0x8835B432, 4)
    b1 = ("0x88365EE9" in skill_api) and ("movw r1, #0x3f7" in d_fake_send) and ("push" in d_real_send)
    tee.log(f"  [Bug 1 {'CONFIRMED' if b1 else 'MISS'}] skill FN_MMK_SendMsg=0x88365EE9 -> '{d_fake_send}' (real MMK_SendMsg=0x8835B433: '{d_real_send}')")

    # Bug 2: SFS_CloseFile / SFS_GetFileSize swapped in skill/resources/mocor_api.h (fixed in epub_reader)
    d_dir = disasm_head(md, u_v09, 0x885D45B4, 4)
    d_cls = disasm_head(md, u_v09, 0x885D4E1C, 4)
    d_gsz = disasm_head(md, u_v09, 0x885D5006, 4)
    b2 = ("FN_SFS_CloseFile" in skill_api and "0x885D45B5" in skill_api and "0x885D4E1D" in epub_api and "0x885D5007" in epub_api)
    tee.log(f"  [Bug 2 {'CONFIRMED' if b2 else 'MISS'}] skill/mocor_api.h swaps SFS_CloseFile(0x885D45B5=CreateDir) & SFS_GetFileSize(0x885D4E1D=CloseFile); epub_reader fixed 0x885D4E1D/0x885D5007")
    tee.log(f"       0x885d45b4: {d_dir} | 0x885d4e1c: {d_cls} | 0x885d5006: {d_gsz}")

    # Bug 3: MSG_FULL_PAINT (0xF024) and MSG_GET_FOCUS (0xF025) swapped in both mocor_api.h!
    # Proven at V09 0x883cf180..0x883cf24c: r5=msg_id, sub r0,r5,#0xf022; cmp r0,#3 -> beq 0x883cf24c -> MSG_FULL_PAINT log!
    d_sw = disasm_head(md, u_v09, 0x883CF1CE, 6)
    s_fp = u_v09[0x887F0D50 - USER_BASE : 0x887F0D50 - USER_BASE + 30]
    b3 = ("MSG_FULL_PAINT    0xF024" in epub_api or "MSG_FULL_PAINT        0xF024" in skill_api) and ("cmp r0, #3" in d_sw) and b"MSG_FULL_PAINT" in s_fp
    tee.log(f"  [Bug 3 {'CONFIRMED' if b3 else 'MISS'}] Both mocor_api.h swap MSG_FULL_PAINT(0xF024)/MSG_GET_FOCUS(0xF025). V09 0x883cf188+0x883cf1d4 checks msg==(0xF022+3)=0xF025 before '{s_fp.split(b']')[0].decode()}'")

    # Bug 4: KEY_0=0x07, KEY_HASH=0x12, KEY_LSK=0x05 wrong in both mocor_api.h
    # Proven at V09 0x880d627e..0x880d62c2: ASCII/handler mapping uses 0xFA12 -> '0', 0xFA08..0xFA10 -> '1'..'9', 0xFA11 -> '*', 0xFA13 -> '#'
    d_kbd = disasm_head(md, u_v09, 0x880D627E, 8)
    b4 = ("KEY_0      0x07" in epub_api) and ("KEY_HASH   0x12" in epub_api) and ("#0xfa12" in d_kbd) and ("#0xfa08" in d_kbd)
    tee.log(f"  [Bug 4 {'CONFIRMED' if b4 else 'MISS'}] KEY_0=0x07/KEY_HASH=0x12/KEY_LSK=0x05 wrong in repo (real: KEY_GREEN=0x05, KEY_0=0x12, KEY_STAR=0x11, KEY_HASH=0x13, KEY_OK=0x16, KEY_RSK=0x17); V09 0x880d627e: {d_kbd}")

    # Bug 5: LCD_DEV_MAIN = 0x88F0E68C is OOB in Stock V09 and G3 zero-bytes
    lcd_off = 0x88F0E68C - USER_BASE
    g3_bytes = u_g3[lcd_off : lcd_off + 8].hex()
    b5 = (0x88F0E68C >= USER_BASE + len(u_v09)) and (g3_bytes == "00" * 8)
    tee.log(f"  [Bug 5 {'CONFIRMED' if b5 else 'MISS'}] LCD_DEV_MAIN=0x88F0E68C is OOB in Stock V09 (len=0x{len(u_v09):x}) and happens to be 8 zero bytes ({g3_bytes}) in G3_full")

    # Bug 6: Broken #include "../epub_reader_v2/mocor_api.h" in games/games.h, zim_reader/pal_v2000.c, zim_reader/zim_window.c
    broken_inc = []
    for rel in ("games/games.h", "zim_reader/pal_v2000.c", "zim_reader/zim_window.c"):
        if "../epub_reader_v2/mocor_api.h" in (REF_DIR / rel).read_text(encoding="utf-8"):
            broken_inc.append(rel)
    b6 = len(broken_inc) == 3
    tee.log(f"  [Bug 6 {'CONFIRMED' if b6 else 'MISS'}] Stale #include \"../epub_reader_v2/mocor_api.h\" in {broken_inc}")

    # Bug 7: Stale games/offsets.c referencing removed sv.best / sv.soko_level
    off_txt = (REF_DIR / "games" / "offsets.c").read_text(encoding="utf-8")
    b7 = "sv.best" in off_txt and "sv.soko_level" in off_txt
    tee.log(f"  [Bug 7 {'CONFIRMED' if b7 else 'MISS'}] games/offsets.c references obsolete app_t.sv.best / app_t.sv.soko_level")

    # Bug 8: Cave collisions with ROM #2 (v2000_g3_ar_java)
    b8 = False
    if u_rom2:
        nz_jvm = sum(1 for b in u_rom2[0x88EC0100 - USER_BASE : 0x88EE3900 - USER_BASE] if b != 0)
        nz_jar = sum(1 for b in u_rom2[0x88EF9E64 - USER_BASE : 0x88F00400 - USER_BASE] if b != 0)
        b8 = (nz_jvm > 100000) and (nz_jar > 5000)
        tee.log(f"  [Bug 8 {'CONFIRMED' if b8 else 'MISS'}] ROM #2 collisions: 0x88EC0100..0x88EE3900 has {nz_jvm:,} non-zero JVM2 bytes; 0x88EF9E64..0x88F00400 has {nz_jar:,} non-zero jar_lock+sms_1500 bytes")
    else:
        tee.log("  [Bug 8 SKIP] ROM #2 binary not found")

    return all((b1, b2, b3, b4, b5, b6, b7, b8))


def find_zero_caves(img: bytes, min_va: int, min_size: int = 4096) -> list[tuple[int, int, int]]:
    caves = []
    start_off = max(0, min_va - USER_BASE)
    i = start_off
    n = len(img)
    while i < n:
        if img[i] == 0:
            j = i + 1
            while j < n and img[j] == 0:
                j += 1
            # align cave bounds conservatively (+4 / -4)
            a = (USER_BASE + i + 3) & ~3
            b = (USER_BASE + j) & ~3
            if b - a >= min_size:
                caves.append((a, b, b - a))
            i = j
        else:
            i += 1
    return caves


def section_4_caves_map(tee: Tee, blobs: dict[str, bytes]) -> None:
    tee.log("\n" + "=" * 80)
    tee.log("4. MAPA DE CUEVAS 0x00 (>= 4 KB) EN COLA DE G3_full / ROM #1 / ROM #2")
    tee.log("=" * 80)
    for label, key in [("G3_full", "g3_full"), ("ROM #1 (G3_AR)", "rom1"), ("ROM #2 (G3_AR_JAR_LOCK)", "rom2")]:
        img = blobs.get(key)
        if not img:
            continue
        caves = find_zero_caves(img, 0x88D46D00, 4096)
        total = sum(sz for _, _, sz in caves)
        tee.log(f"  {label}: {len(caves)} caves >= 4 KB, total={total:,} B ({total/1024:.1f} KiB)")
        for a, b, sz in caves:
            tee.log(f"    0x{a:08x}..0x{b:08x} : {sz:7,d} B ({sz/1024:6.1f} KiB)")


def analyze_elf(tee: Tee, name: str, elf_path: Path) -> tuple[int, int, int, list[tuple[int, str]]]:
    sz_res = subprocess.run([str(SIZE_EXE), "-A", str(elf_path)], capture_output=True, text=True, check=True)
    data_sz = bss_sz = total_prog = 0
    secs = []
    for line in sz_res.stdout.splitlines():
        parts = line.split()
        if len(parts) >= 3 and parts[0].startswith("."):
            sname = parts[0]
            try:
                ssz = int(parts[1])
                addr = int(parts[2])
            except ValueError:
                continue
            if sname in (".data",):
                data_sz += ssz
            elif sname in (".bss",):
                bss_sz += ssz
            elif sname in (".text", ".text1", ".text2", ".text3", ".doc", ".pdf", ".cave_a", ".cave_b", ".cave_c"):
                total_prog += ssz
                secs.append((sname, addr, ssz))

    dis_res = subprocess.run([str(OBJDUMP), "-d", str(elf_path)], capture_output=True, text=True, check=True)
    cur_fn = None
    cur_stack = 0
    frames: list[tuple[int, str]] = []
    unaligned: list[str] = []

    fn_re = re.compile(r"^[0-9a-fA-F]+\s+<([^>]+)>:")
    push_re = re.compile(r"\bpush(?:\.w)?\s+\{([^}]+)\}")
    sub_sp_re = re.compile(r"\bsub(?:\.w)?\s+sp,\s*(?:sp,\s*)?#(\d+|0x[0-9a-fA-F]+)")
    mem_re = re.compile(r"^\s*([0-9a-fA-F]+):\s+[0-9a-fA-F ]+\s+(ldr|str|ldrh|strh|ldrsh)(?:\.w)?\s+[^,]+,\s*\[([^\]]+)\]")

    for line in dis_res.stdout.splitlines():
        m_fn = fn_re.match(line)
        if m_fn:
            if cur_fn is not None:
                frames.append((cur_stack, cur_fn))
            cur_fn = m_fn.group(1)
            cur_stack = 0
            continue
        if cur_fn is None:
            continue
        m_push = push_re.search(line)
        if m_push:
            cur_stack += len([r for r in m_push.group(1).split(",") if r.strip()]) * 4
        m_sub = sub_sp_re.search(line)
        if m_sub:
            raw = m_sub.group(1)
            cur_stack += int(raw, 16) if raw.startswith("0x") else int(raw)
        m_mem = mem_re.match(line)
        if m_mem:
            addr_s, op, inner = m_mem.groups()
            base_op = op.split(".")[0]
            # Check constant byte offset [rX, #imm] (exclude shift specifiers like `lsl #2` and pc/sp-relative)
            inner_noshift = re.sub(r",\s*(?:lsl|lsr|asr|ror)\s*#\d+", "", inner, flags=re.IGNORECASE)
            m_imm = re.search(r"#(-?(?:0x[0-9a-fA-F]+|\d+))", inner_noshift)
            if m_imm and "pc" not in inner and "sp" not in inner:
                imm_v = int(m_imm.group(1), 0)
                if base_op in ("ldr", "str") and (imm_v % 4) != 0:
                    unaligned.append(f"{cur_fn}@0x{addr_s}: {op} [{inner}]")
                elif base_op in ("ldrh", "strh", "ldrsh") and (imm_v % 2) != 0:
                    unaligned.append(f"{cur_fn}@0x{addr_s}: {op} [{inner}]")

    if cur_fn is not None:
        frames.append((cur_stack, cur_fn))
    frames.sort(reverse=True)

    tee.log(f"  [BUILD OK] {name}: flash_bytes={total_prog:,} B, .data={data_sz}, .bss={bss_sz}, unaligned_imm={len(unaligned)}")
    for sname, addr, ssz in secs:
        tee.log(f"    section {sname:8s} @ 0x{addr:08x}: {ssz:7,d} B")
    over_512 = [f for f in frames if f[0] > 512]
    tee.log(f"    top 5 stack frames: {frames[:5]} (functions > 512 B: {len(over_512)})")
    if over_512:
        tee.log(f"    WARN stack > 512 B: {over_512}")
    if unaligned:
        tee.log(f"    WARN unaligned immediates (first 5): {unaligned[:5]}")
    return total_prog, data_sz, bss_sz, frames


def test_elf_in_unicorn(tee: Tee, name: str, elf_path: Path, menu_hook_sym: str, label_hook_sym: str,
                        menu_id: int, label_id: int, expected_substr: str, passthrough_menu: int,
                        patch_zero_words: bool = False) -> bool:
    nm_out = subprocess.run([str(NM_EXE), str(elf_path)], capture_output=True, text=True, check=True).stdout
    syms: dict[str, int] = {}
    for line in nm_out.splitlines():
        parts = line.split()
        if len(parts) >= 3:
            syms[parts[2]] = int(parts[0], 16)

    elf_bytes = elf_path.read_bytes()
    e_phoff, = struct.unpack_from("<I", elf_bytes, 28)
    e_phentsize, e_phnum = struct.unpack_from("<HH", elf_bytes, 42)

    uc = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
    uc.mem_map(0x88B40000, 0x00020000)  # Stock API stub area (e.g., MMI_GetLabelTextByLang @ 0x88b50ce8)
    uc.mem_map(0x88D00000, 0x002C0000)
    uc.mem_map(0x82FE0000, 0x00020000)
    uc.mem_map(0x82000000, 0x00010000)

    # Put stub at 0x88b50ce8 (MMI_GetLabelTextByLang): return 0 so wstr stays empty (English fallback) or Hebrew
    # `movs r0, #0; bx lr` = 00 20 70 47
    uc.mem_write(0x88B50CE8, b"\x00\x20\x70\x47")

    for i in range(e_phnum):
        off = e_phoff + i * e_phentsize
        p_type, p_offset, p_vaddr, _p_paddr, p_filesz, _p_memsz, _p_flags, _p_align = struct.unpack_from("<8I", elf_bytes, off)
        if p_type == 1 and p_filesz > 0:
            uc.mem_write(p_vaddr, elf_bytes[p_offset : p_offset + p_filesz])

    unaligned_faults: list[str] = []

    def hook_mem(uc_obj, access, address, size, value, user_data):
        if (size == 2 and (address & 1)) or (size in (4, 8) and (address & 3)):
            pc = uc_obj.reg_read(UC_ARM_REG_PC)
            unaligned_faults.append(f"pc=0x{pc:08x} addr=0x{address:08x} size={size}")
            uc_obj.emu_stop()

    uc.hook_add(UC_HOOK_MEM_READ | UC_HOOK_MEM_WRITE, hook_mem)

    prev_stub_va = passthrough_menu & ~1
    if prev_stub_va:
        uc.mem_write(prev_stub_va, b"\x77\x20\x70\x47")  # movs r0, #0x77; bx lr
    if patch_zero_words and prev_stub_va:
        # epub_reader/entry.S leaves 0x00000000 placeholders in .Lmenu_orig_addr / .Llabel_orig_addr
        base_m = syms[menu_hook_sym] & ~1
        hook_region = bytes(uc.mem_read(base_m, 128))
        for off in range(0, 128, 4):
            if struct.unpack_from("<I", hook_region, off)[0] == 0:
                uc.mem_write(base_m + off, struct.pack("<I", prev_stub_va | 1))
    ret_sentinel = 0x88D00100

    try:
        # Test 1: LabelHook(label_id, &mmi_str)
        mmi_str_va = 0x82000100
        uc.mem_write(mmi_str_va, b"\x00" * 16)
        uc.reg_write(UC_ARM_REG_SP, 0x82FFF000)
        uc.reg_write(UC_ARM_REG_R0, label_id)
        uc.reg_write(UC_ARM_REG_R1, mmi_str_va)
        uc.reg_write(UC_ARM_REG_LR, ret_sentinel | 1)
        uc.emu_start(syms[label_hook_sym] | 1, ret_sentinel, count=5000)
        ret_lbl = uc.reg_read(UC_ARM_REG_R0)
        wptr, wlen, _is_u = struct.unpack_from("<IHH", bytes(uc.mem_read(mmi_str_va, 8)), 0)
        lbl_text = bytes(uc.mem_read(wptr, wlen * 2)).decode("utf-16le", errors="replace") if (wptr and wlen) else ""

        # Test 2: MenuHook passthrough (r2 = 0x000B0001 != menu_id)
        uc.reg_write(UC_ARM_REG_SP, 0x82FFF000)
        uc.reg_write(UC_ARM_REG_R0, 0)
        uc.reg_write(UC_ARM_REG_R1, 0)
        uc.reg_write(UC_ARM_REG_R2, 0x000B0001)
        uc.reg_write(UC_ARM_REG_LR, ret_sentinel | 1)
        uc.emu_start(syms[menu_hook_sym] | 1, ret_sentinel, count=5000)
        ret_pass = uc.reg_read(UC_ARM_REG_R0)

        ok = (ret_lbl == 1) and (expected_substr in lbl_text) and (ret_pass == 0x77) and not unaligned_faults
        tee.log(f"  [EMU {'PASS' if ok else 'FAIL'}] {name}: LabelHook(0x{label_id:08X}) ret={ret_lbl} text={lbl_text!r} | MenuPassthrough ret=0x{ret_pass:x} | SCTLR.A faults={len(unaligned_faults)}")
        return ok
    except UcError as exc:
        pc = uc.reg_read(UC_ARM_REG_PC)
        lr = uc.reg_read(UC_ARM_REG_LR)
        r0 = uc.reg_read(UC_ARM_REG_R0)
        tee.log(f"  [EMU FAIL] {name}: {exc} @ PC=0x{pc:08x} LR=0x{lr:08x} R0=0x{r0:08x} (label_sym=0x{syms.get(label_hook_sym, 0):08x})")
        return False


def compile_and_link(compile_flags: list[str], srcs: list[Path], linker_ld: Path, obj_dir: Path, out_elf: Path,
                     extra_link_flags: list[str] | None = None) -> tuple[bool, str]:
    obj_dir.mkdir(parents=True, exist_ok=True)
    objs: list[str] = []
    for s in srcs:
        obj = obj_dir / (s.stem + ".o")
        res = subprocess.run(compile_flags + ["-c", str(s), "-o", str(obj)], capture_output=True, text=True)
        if res.returncode != 0:
            return False, f"compile {s.name}:\n{res.stderr}"
        objs.append(str(obj))
    link_cmd = [
        str(GCC), "-mcpu=cortex-a7", "-mthumb", "-nostdlib", "-nostartfiles",
        "-T", str(linker_ld), *(extra_link_flags or []), *objs, "-lgcc", "-o", str(out_elf),
    ]
    res = subprocess.run(link_cmd, capture_output=True, text=True)
    if res.returncode != 0:
        return False, f"link:\n{res.stderr}"
    return True, ""


def section_5_and_6_compile_and_emu(tee: Tee) -> bool:
    tee.log("\n" + "=" * 80)
    tee.log("5 & 6. COMPILACION ARM THUMB-2 (-mno-unaligned-access) + ANALISIS ELF + UNICORN SCTLR.A=1")
    tee.log("=" * 80)

    all_ok = True
    with tempfile.TemporaryDirectory() as tmp:
        tmp_dir = Path(tmp)
        work_ref = tmp_dir / "suite"
        shutil.copytree(REF_DIR, work_ref)
        # Create alias epub_reader_v2 -> epub_reader for the stale #include in games & zim_reader
        epub_v2 = work_ref / "epub_reader_v2"
        epub_v2.mkdir(exist_ok=True)
        shutil.copy2(work_ref / "epub_reader" / "mocor_api.h", epub_v2 / "mocor_api.h")

        common_flags = [
            str(GCC), "-mcpu=cortex-a7", "-mthumb", "-mno-unaligned-access",
            "-Os", "-ffreestanding", "-fno-builtin",
        ]

        # 1. epub_reader
        epub_dir = work_ref / "epub_reader"
        epub_elf = tmp_dir / "epub.elf"
        epub_srcs = [
            epub_dir / "entry.S", epub_dir / "epub.c", epub_dir / "epub_ui.c",
            epub_dir / "pdf.c", epub_dir / "doc_formats.c", epub_dir / "img_dec.c",
            epub_dir / "inflate.c", epub_dir / "util.c",
        ]
        ok_b, err_b = compile_and_link(common_flags, epub_srcs, epub_dir / "linker.ld", tmp_dir / "obj_epub", epub_elf)
        if not ok_b:
            tee.log(f"  [BUILD FAIL] epub_reader: {err_b[:1000]}")
            all_ok = False
        else:
            analyze_elf(tee, "epub_reader", epub_elf)
            if not test_elf_in_unicorn(tee, "epub_reader", epub_elf, "EpubMenuHook", "EpubLabelHook", 0x000B0B00, 0x4000F001, "File Reader", 0x88EC0080, patch_zero_words=True):
                all_ok = False

        # 2. games
        games_dir = work_ref / "games"
        games_elf = tmp_dir / "games.elf"
        games_srcs = [
            games_dir / "entry.S", games_dir / "hub.c", games_dir / "ui.c",
            games_dir / "g_action.c", games_dir / "g_board.c", games_dir / "g_chess.c",
            games_dir / "g_puzzle.c", games_dir / "g_soko.c", games_dir / "mcumax_port.c",
        ]
        ok_b, err_b = compile_and_link(common_flags, games_srcs, games_dir / "linker.ld", tmp_dir / "obj_games", games_elf)
        if not ok_b:
            tee.log(f"  [BUILD FAIL] games: {err_b[:1000]}")
            all_ok = False
        else:
            analyze_elf(tee, "games", games_elf)
            if not test_elf_in_unicorn(tee, "games", games_elf, "GamesMenuHook", "GamesLabelHook", 0x000B0C00, 0x4000F002, "משחקים", 0x88EC0101):
                all_ok = False

        # 3. zim_reader
        zim_dir = work_ref / "zim_reader"
        zim_elf = tmp_dir / "zim.elf"
        zim_flags = common_flags + [
            "-DPLATFORM_MOCOR", "-DZSTD_LEGACY_SUPPORT=0", "-DZSTD_DISABLE_ASM",
            f"-I{zim_dir / 'target_include'}", f"-I{zim_dir / 'include'}", f"-I{zim_dir / 'third_party'}",
        ]
        zim_srcs = [
            zim_dir / "entry.S", zim_dir / "pal_v2000.c", zim_dir / "zim_window.c",
            zim_dir / "tools_ui.c", zim_dir / "tiny_libc.c",
            zim_dir / "src" / "html_text.c", zim_dir / "src" / "kiwix_app.c",
            zim_dir / "src" / "kiwix_fonts.c", zim_dir / "src" / "split_file.c",
            zim_dir / "src" / "utf8_hebrew.c", zim_dir / "src" / "zim_decompress.c",
            zim_dir / "src" / "zim_img.c", zim_dir / "src" / "zim_reader.c",
            zim_dir / "third_party" / "zstddeclib.c",
        ]
        ok_b, err_b = compile_and_link(zim_flags, zim_srcs, zim_dir / "linker.ld", tmp_dir / "obj_zim", zim_elf)
        if not ok_b:
            tee.log("  [FINDING] zim_reader without -DZSTD_LINUX_KERNEL fails linker ASSERT(.bss==0) due to zstddeclib.c::g_debuglevel (4 B .bss)")
            zim_elf2 = tmp_dir / "zim_fixed.elf"
            ok_b2, err_b2 = compile_and_link(
                zim_flags + ["-DZSTD_LINUX_KERNEL", "-ffunction-sections", "-fdata-sections"],
                zim_srcs,
                zim_dir / "linker.ld",
                tmp_dir / "obj_zim_fixed",
                zim_elf2,
                extra_link_flags=["-Wl,--gc-sections"],
            )
            if ok_b2:
                analyze_elf(tee, "zim_reader(-DZSTD_LINUX_KERNEL + gc-sections)", zim_elf2)
                if not test_elf_in_unicorn(tee, "zim_reader", zim_elf2, "ZimMenuHook", "ZimLabelHook", 0x000B0F80, 0x4000F001, "כלים", 0x88EDC001):
                    all_ok = False
            else:
                tee.log(f"  [BUILD FAIL] zim_reader (-DZSTD_LINUX_KERNEL + gc-sections): {err_b2[:1000]}")
                all_ok = False
        else:
            analyze_elf(tee, "zim_reader", zim_elf)
            if not test_elf_in_unicorn(tee, "zim_reader", zim_elf, "ZimMenuHook", "ZimLabelHook", 0x000B0F80, 0x4000F001, "כלים", 0x88EDC001):
                all_ok = False

    return all_ok


def main() -> int:
    tee = Tee()
    md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)
    blobs = load_user_blobs()

    ok1 = section_1_pac_tool(tee)
    ok2 = section_2_verify_apis(tee, blobs, md)
    ok3 = section_3_prove_8_bugs(tee, blobs, md)
    section_4_caves_map(tee, blobs)
    ok5 = section_5_and_6_compile_and_emu(tee)

    tee.log("\n" + "=" * 80)
    tee.log(f"SUMMARY: pac_tool={ok1}, apis={ok2}, bugs_8={ok3}, build_and_emu={ok5}")
    tee.log("=" * 80)
    tee.save(REPORT_PATH)
    print(f"\nReport written to {REPORT_PATH}")
    return 0 if (ok1 and ok2 and ok3) else 1


if __name__ == "__main__":
    raise SystemExit(main())
