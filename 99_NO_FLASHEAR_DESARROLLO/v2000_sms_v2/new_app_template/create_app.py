#!/usr/bin/env python3
"""Generator for new safe MOCOR 20A Nokia S30+ apps on UNIWA V2000."""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import subprocess
import sys
from pathlib import Path

TEMPLATE_DIR = Path(__file__).resolve().parent
SMS_ROOT = TEMPLATE_DIR.parent
V2000_ROOT = SMS_ROOT.parent.parent
CATALOG_PATH = V2000_ROOT / ".agents" / "skills" / "mocor-v2000" / "references" / "mocor_abi_catalog.json"
ADD_DISCOVERY = V2000_ROOT / ".agents" / "skills" / "mocor-v2000" / "scripts" / "add_discovery.py"
REGISTRY_PATH = SMS_ROOT / "apps_registry.json"


def to_pascal_case(snake: str) -> str:
    return "".join(part.capitalize() for part in snake.split("_") if part)


def validate_app_name(name: str) -> str:
    if not re.fullmatch(r"[a-z][a-z0-9_]{1,23}", name):
        raise ValueError(
            f"Invalid app_name {name!r}: use 2-24 chars [a-z0-9_], starting with a lowercase letter."
        )
    return name


def collect_used_ids(catalog: dict, registry: dict) -> set[int]:
    used: set[int] = set()
    allocated = catalog.get("window_id_registry", {}).get("allocated", {})
    for hex_str in allocated:
        used.add(int(hex_str, 16))
    for app in registry.get("apps", []):
        for key in ("win_id", "ctrl_id"):
            val = app.get(key)
            if val:
                used.add(int(val, 16))
    return used


def pick_win_id_block(used: set[int], requested_hex: str | None) -> int:
    if requested_hex:
        base = int(requested_hex, 16)
        if not (0x003E0100 <= base <= 0x003EFFF0):
            raise ValueError(f"Requested --win-id 0x{base:08X} outside safe app range 0x003E0100..0x003EFFF0")
        if base in used or (base + 8) in used:
            raise ValueError(f"Requested IDs 0x{base:08X} / 0x{base + 8:08X} collide with existing registry!")
        return base

    for base in range(0x003E0100, 0x003E0FF0, 0x10):
        block = range(base, base + 0x10)
        if all(x not in used for x in block):
            return base
    raise RuntimeError("No free 16-ID block left in 0x003E0100..0x003E0FF0")


def render_template(src: Path, mapping: dict[str, str]) -> str:
    text = src.read_text(encoding="utf-8")
    for k, v in mapping.items():
        text = text.replace("{{" + k + "}}", v)
    return text


def run_add_discovery(wid_hex: str, name: str, dry_run: bool) -> None:
    cmd = [sys.executable, str(ADD_DISCOVERY), "window-id", "--id", wid_hex, "--name", name]
    if dry_run:
        cmd.append("--dry-run")
    res = subprocess.run(cmd, capture_output=True, text=True)
    if res.stdout:
        print(res.stdout.strip())
    if res.stderr:
        print(res.stderr.strip(), file=sys.stderr)
    if res.returncode != 0:
        raise RuntimeError(f"add_discovery.py failed with exit code {res.returncode}")


def main() -> int:
    ap = argparse.ArgumentParser(description="Create a new MOCOR 20A Nokia S30+ app from template.")
    ap.add_argument("app_name", help="Snake-case identifier (e.g. demo_s30, hebrew_cal, notes_app)")
    ap.add_argument("--title", default="", help="Human-readable screen title (default: PascalCase name)")
    ap.add_argument("--win-id", default="", help="Optional explicit hex base ID in 0x003E0100..0x003EFFF0")
    ap.add_argument("--no-register-catalog", action="store_true", help="Skip add_discovery.py window-id registration")
    ap.add_argument("--no-register-build", action="store_true", help="Skip updating apps_registry.json")
    ap.add_argument("--dry-run", action="store_true", help="Preview IDs and output without writing files")
    ap.add_argument("--force", action="store_true", help="Overwrite existing app directory if present")
    args = ap.parse_args()

    app_snake = validate_app_name(args.app_name)
    app_upper = app_snake.upper()
    app_struct = f"{to_pascal_case(app_snake)}State"
    app_title = (args.title.strip() or to_pascal_case(app_snake)).replace('"', "'")

    catalog = json.loads(CATALOG_PATH.read_text(encoding="utf-8"))
    registry = {"apps": []}
    if REGISTRY_PATH.is_file():
        registry = json.loads(REGISTRY_PATH.read_text(encoding="utf-8"))

    used = collect_used_ids(catalog, registry)
    base_id = pick_win_id_block(used, args.win_id or None)
    ctrl_id = base_id + 8
    win_hex = f"0x{base_id:08X}"
    ctrl_hex = f"0x{ctrl_id:08X}"
    win_name = f"WIN_{app_upper}_MAIN"
    ctrl_name = f"CTRL_{app_upper}_EDIT"

    digest = hashlib.sha256(app_snake.encode("utf-8")).digest()
    magic_val = int.from_bytes(digest[:4], "little") | 0x4D300000
    magic_hex = f"0x{magic_val:08X}"

    app_dir = SMS_ROOT / "apps" / app_snake
    hdr_path = app_dir / f"{app_snake}.h"
    src_path = app_dir / f"{app_snake}.c"
    if app_dir.exists() and not args.force and not args.dry_run:
        raise FileExistsError(f"App directory already exists: {app_dir} (pass --force to overwrite)")

    mapping = {
        "APP_SNAKE": app_snake,
        "APP_UPPER": app_upper,
        "APP_STRUCT": app_struct,
        "APP_TITLE": app_title,
        "WIN_MAIN_HEX": win_hex,
        "CTRL_EDIT_HEX": ctrl_hex,
        "STATE_MAGIC_HEX": magic_hex,
    }
    hdr_text = render_template(TEMPLATE_DIR / "app_template.h.in", mapping)
    src_text = render_template(TEMPLATE_DIR / "app_template.c.in", mapping)

    print(f"[APP] {app_snake} ({app_title!r})")
    print(f"  {win_name}  = {win_hex}")
    print(f"  {ctrl_name} = {ctrl_hex}")

    if not args.no_register_catalog:
        run_add_discovery(win_hex, win_name, args.dry_run)
        run_add_discovery(ctrl_hex, ctrl_name, args.dry_run)

    if args.dry_run:
        print(f"[DRY-RUN] Would write {hdr_path} ({len(hdr_text)} B) & {src_path} ({len(src_text)} B)")
        return 0

    app_dir.mkdir(parents=True, exist_ok=True)
    hdr_path.write_text(hdr_text, encoding="utf-8")
    src_path.write_text(src_text, encoding="utf-8")
    print(f"[WROTE] {hdr_path}")
    print(f"[WROTE] {src_path}")

    if not args.no_register_build:
        apps = [a for a in registry.get("apps", []) if a.get("name") != app_snake]
        apps.append(
            {
                "name": app_snake,
                "title": app_title,
                "win_id": win_hex,
                "ctrl_id": ctrl_hex,
                "win_name": win_name,
                "ctrl_name": ctrl_name,
                "header": f"apps/{app_snake}/{app_snake}.h",
                "source": f"apps/{app_snake}/{app_snake}.c",
                "include_dir": f"apps/{app_snake}",
                "entry_symbol": f"{app_snake}_open",
                "enabled": True,
            }
        )
        registry["apps"] = apps
        tmp = REGISTRY_PATH.with_suffix(".json.tmp")
        tmp.write_text(json.dumps(registry, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
        os.replace(tmp, REGISTRY_PATH)
        print(f"[SAVED] {REGISTRY_PATH}")

    print("\nProximos pasos:")
    print(f"  1. python build_v2000_sms_v2.py")
    print(f"  2. python sim_run.py --macro \"open_app:{app_snake};assert_win:{win_name};shot:01_{app_snake}\"")
    print(f"  3. python sim_gui.py --app {app_snake}")
    print(f"  4. python C:\\V2000\\.agents\\skills\\mocor-v2000\\scripts\\check_v2000.py")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
