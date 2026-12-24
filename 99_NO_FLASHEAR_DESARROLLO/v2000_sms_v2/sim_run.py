#!/usr/bin/env python3
"""Headless MOCOR V2000 emulator runner, macro engine, PNG exporter & fault detector verifier."""

from __future__ import annotations

import argparse
import sys
from pathlib import Path

ROOT = Path(r"C:\V2000\99_NO_FLASHEAR_DESARROLLO\v2000_sms_v2")
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from emulator.mocor_emu import (
    MocorEmu,
    STUB_PAGE,
    WIN_COMPOSE,
    WIN_DIALOG,
    WIN_LIST,
    WIN_NAMES,
    WIN_OPT,
    WIN_SETTINGS,
    WIN_THREAD,
    load_registered_apps,
)
from emulator.symbols import (
    MocorFault,
    MocorForbiddenApiError,
    MocorHeapError,
    MocorInfiniteLoopError,
    MocorMemoryFault,
    MocorStackOverflowError,
    MocorStatusBarError,
)

load_registered_apps()
WIN_NAME_TO_ID = {v: k for k, v in WIN_NAMES.items()}
WIN_NAME_TO_ID.update(
    {
        "LIST": WIN_LIST,
        "OPTIONS": WIN_OPT,
        "OPT": WIN_OPT,
        "THREAD": WIN_THREAD,
        "COMPOSE": WIN_COMPOSE,
        "SETTINGS": WIN_SETTINGS,
        "DIALOG": WIN_DIALOG,
    }
)

SCENARIOS: dict[str, list[str]] = {
    "smoke": [
        "open_sms",
        "shot:01_list",
        "down",
        "enter",
        "shot:02_thread",
    ],
    "demo_app": [
        "open_app:demo_s30",
        "assert_win:WIN_DEMO_S30_MAIN",
        "shot:01_demo_main",
        "right",
        "right",
        "down",
        "enter",
        "shot:02_demo_progress_list",
        "down",
        "down",
        "type:Hola V2000!",
        "shot:03_demo_edit",
        "ok",
        "shot:04_demo_dialog",
        "cancel",
        "up",
        "cancel",
    ],
    "hebrew_cal": [
        "open_app:hebrew_cal",
        "assert_win:WIN_HEBREW_CAL_MAIN",
        "shot:01_hebcal_grid",
        "right",
        "right",
        "enter",
        "shot:02_hebcal_detail",
        "cancel",
        "ok",
        "down",
        "enter",
        "shot:03_hebcal_holidays",
        "cancel",
        "cancel",
    ],
    "zmanim": [
        "open_app:zmanim",
        "assert_win:WIN_ZMANIM_MAIN",
        "shot:01_zmanim_list",
        "down",
        "down",
        "enter",
        "shot:02_zmanim_opinions",
        "cancel",
        "ok",
        "down",
        "down",
        "down",
        "down",
        "enter",
        "shot:03_zmanim_settings",
        "cancel",
        "cancel",
    ],
    "list_thread_send_compose": [
        "open_sms",
        "assert_win:WIN_SMSV2_LIST",
        "down",
        "shot:01_list",
        "enter",
        "assert_win:WIN_SMSV2_THREAD",
        "shot:02_thread_init",
        "type:Voy saliendo ahora!",
        "shot:03_thread_typed",
        "enter",
        "assert_win:WIN_SMSV2_DIALOG",
        "shot:04_dialog_sim",
        "enter",
        "assert_sent:1",
        "send_cnf:0:1",
        "shot:05_send_cnf_dialog",
        "cancel",
        "assert_win:WIN_SMSV2_THREAD",
        "sms:+5491155551234|Trae pan porfa|0",
        "wait:500",
        "shot:06_incoming_refresh",
        "cancel",
        "assert_win:WIN_SMSV2_LIST",
        "open_compose",
        "assert_win:WIN_SMSV2_COMPOSE",
        "0",
        "long_0",
        "1",
        "1",
        "2",
        "2",
        "2",
        "2",
        "3",
        "3",
        "4",
        "4",
        "enter",
        "type:Hola desde sim_run!",
        "shot:07_compose",
        "long_cancel",
        "cancel",
        "assert_win:WIN_SMSV2_LIST",
        "open_settings",
        "assert_win:WIN_SMSV2_SETTINGS",
        "right",
        "shot:08_settings",
        "left",
        "cancel",
        "assert_win:WIN_SMSV2_LIST",
        "shot:09_back_list",
    ],
}


def run_macro_steps(
    emu: MocorEmu,
    steps: list[str],
    out_dir: Path,
    capture_every_step: bool = False,
) -> list[Path]:
    out_dir.mkdir(parents=True, exist_ok=True)
    saved: list[Path] = []
    frame_idx = 0

    def save_shot(label: str) -> None:
        nonlocal frame_idx
        safe = "".join(ch if (ch.isalnum() or ch in ("_", "-")) else "_" for ch in label)
        p = out_dir / f"{frame_idx:03d}_{safe}.png"
        emu.canvas.save(p)
        saved.append(p)
        frame_idx += 1

    for raw_step in steps:
        cmd = raw_step.strip()
        if not cmd or cmd.startswith("#"):
            continue
        low = cmd.lower()
        if low == "open_sms":
            emu.open_sms_app()
        elif low == "open_compose":
            emu.open_compose_app()
        elif low == "open_settings":
            emu.open_settings_app()
        elif low.startswith("open_app:"):
            emu.open_app(cmd.split(":", 1)[1].strip())
        elif low == "alert_read":
            emu.trigger_alert_read()
        elif low == "close_win":
            if emu.focus_win in emu.open_wins:
                prev = emu.focus_win
                emu.close_win(prev)
                if emu.focus_win != prev and emu.focus_win in emu.open_wins:
                    emu.send_win_msg(emu.focus_win, 0xF024)
        elif low.startswith("type:"):
            ok = emu.type_text(cmd[5:])
            if not ok:
                raise RuntimeError(f"type: no active edit control in window 0x{emu.focus_win:08x}")
        elif low.startswith("wait:"):
            ms = int(cmd.split(":", 1)[1])
            emu.tick_timers(ms)
        elif low.startswith("sim:"):
            parts = cmd.split(":", 1)[1].split(",")
            emu.set_sim_state(bool(int(parts[0])), bool(int(parts[1])))
        elif low.startswith("sms:"):
            parts = cmd[4:].split("|")
            sender = parts[0]
            body = parts[1] if len(parts) > 1 else "SMS de prueba"
            sim = int(parts[2]) if len(parts) > 2 else 0
            emu.inject_incoming_sms(sender, body, sim=sim, storage=1)
        elif low.startswith("send_cnf:"):
            _, sim_s, ok_s = cmd.split(":")
            prev_seq = emu._created_win_seq
            emu.call_thumb(emu.syms["sms_v2_on_send_cnf"], int(sim_s), int(ok_s))
            if emu._created_win_seq != prev_seq and emu.focus_win in emu.open_wins:
                emu.send_win_msg(emu.focus_win, 0xF021)
        elif low.startswith("shot:"):
            save_shot(cmd.split(":", 1)[1])
            continue
        elif low.startswith("assert_win:"):
            want_raw = cmd.split(":", 1)[1].strip()
            want = int(want_raw, 16) if want_raw.startswith("0x") else WIN_NAME_TO_ID[want_raw.upper()]
            if emu.focus_win != want:
                raise AssertionError(
                    f"assert_win failed: expected {want_raw} (0x{want:08x}), got 0x{emu.focus_win:08x}"
                )
        elif low.startswith("assert_sent:"):
            min_sent = int(cmd.split(":", 1)[1])
            if len(emu.sent_sms) < min_sent:
                raise AssertionError(f"assert_sent failed: expected >= {min_sent}, got {len(emu.sent_sms)}")
        else:
            emu.press_key(low)

        if capture_every_step:
            save_shot(cmd.replace(":", "_"))

    return saved


def trigger_fault(kind: str) -> None:
    emu = MocorEmu()
    emu.boot_cold()
    if kind == "oob_winid":
        emu.check_win_id_native(0x00070F13)
    elif kind == "forbidden_api":
        emu.call_thumb(0x8835A992)
    elif kind == "statusbar_write":
        dev = emu.alloc(8)
        emu.w_u32(dev + 0, 0)
        emu.w_u32(dev + 4, 0)
        # Native GUI_FillRect(dev, {0,0,20,10}, 0xFFFF) -> calls LCD_MemSet16 at y=0..10
        emu.call_thumb(0x880B0310, dev, 0x00000000, (10 << 16) | 20, 0xFFFF)
    elif kind == "stack_overflow":
        emu.call_thumb(emu.syms["sms_v2_hook_font_conv"], 16, sp_override=emu.STACK_BASE + 0x20)
    elif kind == "infinite_loop":
        loop_va = STUB_PAGE + 0x400
        emu.uc.mem_write(loop_va, bytes.fromhex("fee7"))  # b .
        emu.call_thumb(loop_va, max_insns=500)
    elif kind == "uaf":
        p = emu.alloc(32)
        emu.free(p)
        probe_va = STUB_PAGE + 0x410
        emu.uc.mem_write(probe_va, bytes.fromhex("00687047"))  # ldr r0, [r0]; bx lr
        emu.call_thumb(probe_va, p)
    else:
        raise ValueError(f"Unknown fault kind: {kind}")


def verify_all_detectors() -> None:
    expected: dict[str, tuple[type[MocorFault], str]] = {
        "oob_winid": (MocorMemoryFault, "MMI_GetWinIdName"),
        "forbidden_api": (MocorForbiddenApiError, "FORBIDDEN_"),
        "statusbar_write": (MocorStatusBarError, "STATUSBAR_CORRUPTION"),
        "stack_overflow": (MocorStackOverflowError, "STACK_OVERFLOW"),
        "infinite_loop": (MocorInfiniteLoopError, "INFINITE_LOOP"),
        "uaf": (MocorHeapError, "USE_AFTER_FREE"),
    }
    for kind, (exc_cls, marker) in expected.items():
        caught = False
        try:
            trigger_fault(kind)
        except exc_cls as exc:
            assert marker in exc.report, f"Detector {kind} report missing marker {marker!r}:\n{exc.report}"
            assert "Symbolic Stack Trace:" in exc.report
            caught = True
            print(f"  [PASS] detector {kind:<16s} -> {type(exc).__name__} ({exc.fault_type})")
        assert caught, f"Detector {kind} did NOT raise {exc_cls.__name__}!"


def main() -> int:
    ap = argparse.ArgumentParser(description="Headless MOCOR V2000 runner with PNG export & symbolic fault trace.")
    ap.add_argument(
        "--scenario",
        choices=["list_thread_send_compose", "smoke", "demo_app", "all"],
        default="list_thread_send_compose",
    )
    ap.add_argument("--macro", type=str, default="", help="Comma/semicolon separated macro commands")
    ap.add_argument("--macro-file", type=Path, default=None, help="File with macro commands (one per line)")
    ap.add_argument("--out-dir", type=Path, default=ROOT / "out" / "sim_frames")
    ap.add_argument("--capture-every-step", action="store_true")
    ap.add_argument("--empty", action="store_true", help="Start without demo SMS/contacts")
    ap.add_argument("--auto-send-ok", action="store_true", help="Automatically confirm sent SMS into Box 2")
    ap.add_argument("--verify-detectors", action="store_true", help="Run all 6 fault detector self-tests")
    ap.add_argument(
        "--test-fault",
        choices=["oob_winid", "forbidden_api", "statusbar_write", "stack_overflow", "infinite_loop", "uaf"],
        default="",
        help="Intentionally trigger one fault and print full symbolic stack trace",
    )
    args = ap.parse_args()

    if args.test_fault:
        try:
            trigger_fault(args.test_fault)
            print(f"[FAIL] Fault {args.test_fault} was not caught!", file=sys.stderr)
            return 2
        except MocorFault as exc:
            print(exc.report, file=sys.stderr)
            return 1

    if args.verify_detectors:
        print("=== [DETECTORS] Verifying 6 semi-native fault detectors ===")
        verify_all_detectors()

    steps: list[str] = []
    if args.macro_file:
        steps.extend(args.macro_file.read_text(encoding="utf-8").splitlines())
    elif args.macro:
        raw = args.macro.replace(";", "\n").replace(",", "\n")
        steps.extend(raw.splitlines())
    elif args.scenario == "all":
        for name, sc in SCENARIOS.items():
            print(f"=== [SCENARIO] {name} ===")
            emu = MocorEmu(auto_deliver_sent=args.auto_send_ok)
            emu.boot_cold()
            if not args.empty:
                emu.seed_demo_data()
            try:
                frames = run_macro_steps(emu, sc, args.out_dir / name, args.capture_every_step)
                emu.check_heap_integrity()
            except MocorFault as exc:
                print(exc.report, file=sys.stderr)
                return 1
            print(
                f"  PASS: {name} | frames={len(frames)}, sent={len(emu.sent_sms)}, "
                f"flushes={emu.lcd_flush_count}, peak_stack={emu.peak_stack_bytes} B, max_alloc={emu.max_alloc} B"
            )
        return 0
    else:
        steps = SCENARIOS[args.scenario]

    print(f"=== [SCENARIO] {args.scenario if not (args.macro or args.macro_file) else 'custom_macro'} ===")
    emu = MocorEmu(auto_deliver_sent=args.auto_send_ok)
    emu.boot_cold()
    if not args.empty:
        emu.seed_demo_data()
    try:
        frames = run_macro_steps(emu, steps, args.out_dir, args.capture_every_step)
        emu.check_heap_integrity()
    except MocorFault as exc:
        print(exc.report, file=sys.stderr)
        return 1

    active_native = {k: v for k, v in emu.native_calls.items() if v > 0}
    print(
        f"SIM_RUN PASS: steps={len(steps)}, frames={len(frames)}, sent={len(emu.sent_sms)}, "
        f"flushes={emu.lcd_flush_count}, peak_stack={emu.peak_stack_bytes} B, max_alloc={emu.max_alloc} B, heap=OK"
    )
    print(f"Native Stock calls: {active_native}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
