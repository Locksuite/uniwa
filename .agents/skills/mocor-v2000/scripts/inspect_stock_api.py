#!/usr/bin/env python3
"""Deterministic Capstone inspector for Stock V05 EXEC_USER_IMAGE.bin.

Cross-references cataloged verified/forbidden APIs and annotates BL/BLX targets
and PC-relative LDR literals with symbols or readable ASCII/UTF-16LE strings.
"""

from __future__ import annotations

import argparse
import json
import re
import struct
import sys
from pathlib import Path

from capstone import Cs, CS_ARCH_ARM, CS_MODE_ARM, CS_MODE_THUMB

SKILL_DIR = Path(__file__).resolve().parent.parent
CATALOG_PATH = SKILL_DIR / "references" / "mocor_abi_catalog.json"
STOCK_USER_IMG = Path(__file__).resolve().parents[4] / "99_NO_FLASHEAR_DESARROLLO" / "scratch" / "fw_b28b" / "EXEC_USER_IMAGE.bin"
USER_BASE = 0x88000000


def load_catalog():
    if not CATALOG_PATH.is_file():
        return {}, {}
    cat = json.loads(CATALOG_PATH.read_text(encoding="utf-8"))
    ver = {int(e["addr"], 16) & ~1: e for e in cat.get("verified_apis", [])}
    forb = {int(e["addr"], 16) & ~1: e for e in cat.get("forbidden_apis", [])}
    return ver, forb


def try_read_string(img: bytes, va: int) -> str | None:
    if not (USER_BASE <= va < USER_BASE + len(img) - 4):
        return None
    off = va - USER_BASE
    chunk = img[off : off + 64]
    # Check UTF-16LE string first
    if len(chunk) >= 6 and chunk[1] == 0 and 0x20 <= chunk[0] < 0x7F and chunk[3] == 0 and 0x20 <= chunk[2] < 0x7F:
        u = []
        for j in range(0, len(chunk) - 1, 2):
            c = chunk[j] | (chunk[j + 1] << 8)
            if c == 0:
                break
            if 0x20 <= c < 0x7F:
                u.append(chr(c))
            else:
                u = []
                break
        if len(u) >= 3:
            return f'u"{"".join(u)}"'
    # Check ASCII string
    s = []
    for b in chunk:
        if b == 0:
            break
        if 0x20 <= b < 0x7F:
            s.append(chr(b))
        else:
            s = []
            break
    if len(s) >= 3:
        return f'"{"".join(s)}"'
    return None


def main() -> int:
    ap = argparse.ArgumentParser(description="Inspect Stock V05 EXEC_USER_IMAGE.bin using Capstone + ABI catalog.")
    ap.add_argument("addr", nargs="?", help="Hex virtual address (e.g. 0x8835c025 or 0x8835c024)")
    ap.add_argument("--count", type=int, default=30, help="Number of instructions to print (default: 30)")
    ap.add_argument("--mode", choices=("auto", "thumb", "arm"), default="auto", help="Decode mode")
    ap.add_argument("--search-str", help="Search ASCII or UTF-16LE substring in Stock EXEC_USER_IMAGE.bin")
    args = ap.parse_args()

    if not STOCK_USER_IMG.is_file():
        print(f"[ERROR] Missing Stock image: {STOCK_USER_IMG}", file=sys.stderr)
        return 1
    img = STOCK_USER_IMG.read_bytes()
    ver, forb = load_catalog()

    if args.search_str:
        q_a = args.search_str.encode("ascii", errors="ignore")
        q_u = args.search_str.encode("utf-16le")
        for label, pat in (("ASCII", q_a), ("UTF16", q_u)):
            if not pat:
                continue
            pos = 0
            hits = []
            while len(hits) < 20:
                idx = img.find(pat, pos)
                if idx < 0:
                    break
                hits.append(USER_BASE + idx)
                pos = idx + len(pat)
            print(f"{label} hits for {args.search_str!r}: {[hex(h) for h in hits]}")
        if not args.addr:
            return 0

    if not args.addr:
        ap.error("Provide hex <addr> or --search-str")

    raw_va = int(args.addr, 16)
    even_va = raw_va & ~1
    if not (USER_BASE <= even_va < USER_BASE + len(img)):
        print(f"[ERROR] Address 0x{raw_va:08x} outside Stock range 0x{USER_BASE:08x}..0x{USER_BASE + len(img):08x}", file=sys.stderr)
        return 1

    if args.mode == "arm":
        is_thumb = False
    elif args.mode == "thumb":
        is_thumb = True
    else:
        if raw_va & 1:
            is_thumb = True
        elif even_va in ver:
            is_thumb = ver[even_va].get("mode", "thumb") != "arm32"
        elif 0x8809DC00 <= even_va <= 0x8809EC00:
            is_thumb = False
        else:
            is_thumb = True

    status = "[UNKNOWN]"
    if even_va in ver:
        e = ver[even_va]
        status = f"[VERIFIED] {e.get('macro') or e['name']} : {e['signature']}"
    elif even_va in forb:
        e = forb[even_va]
        status = f"[FORBIDDEN] {e['name']} -- {e['reason']} (use: {e['replacement']})"

    print(f"Target: 0x{even_va:08x} (raw=0x{raw_va:08x}, mode={'Thumb' if is_thumb else 'ARM32'})")
    print(f"Status: {status}")
    print("-" * 78)

    cs = Cs(CS_ARCH_ARM, CS_MODE_THUMB if is_thumb else CS_MODE_ARM)
    off = even_va - USER_BASE
    slice_b = img[off : off + args.count * 4 + 16]
    shown = 0
    pc_ldr_re = re.compile(r"\[pc,\s*#(?:0x)?([0-9a-fA-F]+|-\d+)\]")
    branch_re = re.compile(r"#0x([0-9a-fA-F]+)")

    for ins in cs.disasm(slice_b, even_va):
        annot = ""
        if ins.mnemonic.startswith(("bl", "b")) and "#" in ins.op_str:
            mb = branch_re.search(ins.op_str)
            if mb:
                tgt = int(mb.group(1), 16) & ~1
                if tgt in ver:
                    annot = f" ; -> {ver[tgt].get('macro') or ver[tgt]['name']}"
                elif tgt in forb:
                    annot = f" ; -> [FORBIDDEN] {forb[tgt]['name']}"
        elif ins.mnemonic.startswith("ldr"):
            ml = pc_ldr_re.search(ins.op_str)
            if ml:
                disp = int(ml.group(1), 16) if not ml.group(1).startswith("-") else int(ml.group(1), 10)
                base_pc = (ins.address + 4) & ~3 if is_thumb else ins.address + 8
                lit_va = base_pc + disp
                if USER_BASE <= lit_va <= USER_BASE + len(img) - 4:
                    val = struct.unpack_from("<I", img, lit_va - USER_BASE)[0]
                    ev_val = val & ~1
                    if ev_val in ver:
                        annot = f" ; =0x{val:08x} ({ver[ev_val].get('macro') or ver[ev_val]['name']})"
                    elif ev_val in forb:
                        annot = f" ; =0x{val:08x} ([FORBIDDEN] {forb[ev_val]['name']})"
                    else:
                        s_hint = try_read_string(img, val)
                        annot = f" ; =0x{val:08x}" + (f" {s_hint}" if s_hint else "")

        print(f"  0x{ins.address:08x}:  {ins.bytes.hex():<8s}  {ins.mnemonic:<8s} {ins.op_str}{annot}")
        shown += 1
        if shown >= args.count:
            break
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
