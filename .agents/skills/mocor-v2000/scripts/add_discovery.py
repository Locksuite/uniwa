#!/usr/bin/env python3
"""Safely register new MOCOR 20A findings into mocor_abi_catalog.json."""

from __future__ import annotations

import argparse
import datetime as dt
import json
import os
import sys
from pathlib import Path

SKILL_DIR = Path(__file__).resolve().parent.parent
CATALOG_PATH = SKILL_DIR / "references" / "mocor_abi_catalog.json"
STOCK_USER_IMG = Path(__file__).resolve().parents[4] / "99_NO_FLASHEAR_DESARROLLO" / "scratch" / "fw_b28b" / "EXEC_USER_IMAGE.bin"
USER_BASE = 0x88000000


def parse_va(s: str, allow_ram: bool = False) -> int:
    val = int(s, 16)
    img_sz = STOCK_USER_IMG.stat().st_size if STOCK_USER_IMG.is_file() else 0x00E00000
    in_user = USER_BASE <= (val & ~1) < USER_BASE + img_sz
    in_ram = allow_ram and (0x81000000 <= val < 0x83000000)
    if not (in_user or in_ram):
        raise ValueError(f"Address 0x{val:08x} outside Stock USER_IMAGE (and RAM)")
    return val


def save_catalog(cat: dict, dry_run: bool) -> None:
    text = json.dumps(cat, indent=2, ensure_ascii=False) + "\n"
    if dry_run:
        print("[DRY-RUN] Validated update; catalog NOT modified.")
        return
    tmp = CATALOG_PATH.with_suffix(".json.tmp")
    tmp.write_text(text, encoding="utf-8")
    os.replace(tmp, CATALOG_PATH)
    print(f"[SAVED] Updated {CATALOG_PATH}")


def today_str() -> str:
    return dt.date.today().isoformat()


def main() -> int:
    ap = argparse.ArgumentParser(description="Register new MOCOR discoveries into mocor_abi_catalog.json.")
    sub = ap.add_subparsers(dest="cmd", required=True)

    p_api = sub.add_parser("api", help="Add or update a verified Stock V05 API")
    p_api.add_argument("--addr", required=True)
    p_api.add_argument("--mode", choices=("thumb", "arm32", "data"), required=True)
    p_api.add_argument("--name", required=True)
    p_api.add_argument("--sig", required=True)
    p_api.add_argument("--category", required=True)
    p_api.add_argument("--macro", default="")
    p_api.add_argument("--notes", default="")
    p_api.add_argument("--dry-run", action="store_true")

    p_forb = sub.add_parser("forbidden", help="Register a forbidden/crasher Stock address")
    p_forb.add_argument("--addr", required=True)
    p_forb.add_argument("--name", required=True)
    p_forb.add_argument("--reason", required=True)
    p_forb.add_argument("--replacement", required=True)
    p_forb.add_argument("--dry-run", action="store_true")

    p_st = sub.add_parser("struct", help="Register or update a verified struct & field offsets")
    p_st.add_argument("--name", required=True)
    p_st.add_argument("--size", type=int, required=True)
    p_st.add_argument("--verified-at", required=True)
    p_st.add_argument("--fields", required=True, help="Comma-separated key:+0xNN (desc)")
    p_st.add_argument("--dry-run", action="store_true")

    p_win = sub.add_parser("window-id", help="Reserve a WIN_ID or CTRL_ID in module 0x003E")
    p_win.add_argument("--id", required=True)
    p_win.add_argument("--name", required=True)
    p_win.add_argument("--dry-run", action="store_true")

    p_res = sub.add_parser("res-slot", help="Document a mod[0] resource slot")
    p_res.add_argument("--slot", required=True)
    p_res.add_argument("--desc", required=True)
    p_res.add_argument("--dry-run", action="store_true")

    p_note = sub.add_parser("note", help="Append a dated discovery log note")
    p_note.add_argument("--category", required=True)
    p_note.add_argument("--summary", required=True)
    p_note.add_argument("--dry-run", action="store_true")

    args = ap.parse_args()
    cat = json.loads(CATALOG_PATH.read_text(encoding="utf-8"))
    ver_by_even = {int(e["addr"], 16) & ~1: i for i, e in enumerate(cat["verified_apis"])}
    forb_by_even = {int(e["addr"], 16) & ~1: i for i, e in enumerate(cat["forbidden_apis"])}

    if args.cmd == "api":
        val = parse_va(args.addr, allow_ram=(args.mode == "data"))
        even = val & ~1
        if even in forb_by_even:
            print(f"[ERROR] 0x{even:08x} is in forbidden_apis!", file=sys.stderr)
            return 1
        call_val = (even | 1) if args.mode == "thumb" else even
        entry = {
            "addr": f"0x{even:08x}",
            "call_addr": f"0x{call_val:08x}",
            "mode": args.mode,
            "macro": args.macro,
            "name": args.name,
            "signature": args.sig,
            "category": args.category,
            "notes": args.notes,
        }
        if even in ver_by_even:
            print(f"[INFO] Updating existing verified_apis entry 0x{even:08x} ({args.name})")
            cat["verified_apis"][ver_by_even[even]] = entry
        else:
            cat["verified_apis"].append(entry)
            cat["discoveries_log"].append({"date": today_str(), "category": f"api:{args.category}", "summary": f"Added {args.name} @ 0x{even:08x}"})
            print(f"[ADD] verified_apis += {args.name} @ 0x{even:08x}")

    elif args.cmd == "forbidden":
        val = parse_va(args.addr)
        even = val & ~1
        if even in ver_by_even:
            print(f"[ERROR] 0x{even:08x} already exists in verified_apis; remove/resolve conflict first.", file=sys.stderr)
            return 1
        entry = {"addr": f"0x{even:08x}", "name": args.name, "reason": args.reason, "replacement": args.replacement}
        if even in forb_by_even:
            cat["forbidden_apis"][forb_by_even[even]] = entry
        else:
            cat["forbidden_apis"].append(entry)
            cat["discoveries_log"].append({"date": today_str(), "category": "forbidden", "summary": f"Blocked 0x{even:08x} ({args.name})"})
        print(f"[ADD] forbidden_apis += 0x{even:08x} ({args.name})")

    elif args.cmd == "struct":
        fields = {}
        for part in args.fields.split(","):
            if ":" not in part:
                raise ValueError(f"Expected key:value in --fields, got {part!r}")
            k, v = part.split(":", 1)
            fields[k.strip()] = v.strip()
        cat["structs"][args.name] = {
            "size": args.size,
            "hex_size": f"0x{args.size:x}",
            "verified_at": args.verified_at,
            "critical_fields": fields,
        }
        cat["discoveries_log"].append({"date": today_str(), "category": "struct", "summary": f"Cataloged struct {args.name} ({args.size} B)"})
        print(f"[ADD] structs[{args.name}] ({args.size} B)")

    elif args.cmd == "window-id":
        wid = int(args.id, 16)
        if not (0x003E0000 <= wid <= 0x003EFFFF):
            raise ValueError(f"Window ID 0x{wid:08x} must stay in safe 0x003E0000..0x003EFFFF range")
        key = f"0x{wid:08X}"
        cat["window_id_registry"]["allocated"][key] = args.name
        cat["discoveries_log"].append({"date": today_str(), "category": "window_id", "summary": f"Reserved {key} = {args.name}"})
        print(f"[ADD] window_id_registry[{key}] = {args.name}")

    elif args.cmd == "res-slot":
        cat["mmi_res_slots"]["key_mod0_slots"][args.slot] = args.desc
        cat["discoveries_log"].append({"date": today_str(), "category": "res_slot", "summary": f"Documented slot {args.slot}: {args.desc}"})
        print(f"[ADD] res_slot[{args.slot}] = {args.desc}")

    elif args.cmd == "note":
        cat["discoveries_log"].append({"date": today_str(), "category": args.category, "summary": args.summary})
        print(f"[ADD] note [{args.category}] {args.summary}")

    save_catalog(cat, args.dry_run)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
