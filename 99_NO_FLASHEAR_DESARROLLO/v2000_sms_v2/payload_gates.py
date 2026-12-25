"""Gates de seguridad del payload C para UMS9117 / MOCOR 20A (sin dependencias).

Se usan desde build_v2000_sms_v2.py y se pueden correr solos sobre cualquier ELF:
    python payload_gates.py out/sms_v2.elf out/obj/*.su [--objdump arm-none-eabi-objdump]
Acepta la salida de GNU objdump y de llvm-objdump.
"""
import os
import re
import sys
import subprocess
from pathlib import Path

MAX_FRAME_STACK = 512
MAX_CHAIN_STACK = int(os.environ.get("SMSV2_MAX_CHAIN_STACK", "1280"))

_UNALIGNED_RE = re.compile(
    r"\b(ldr|str|ldrh|strh|ldrsh|ldrd|strd)(?:\.w)?\s+[^\[]*\[([^,\]]+),\s*#(-?(?:0x[0-9a-f]+|\d+))\]")


def gate_unaligned(disasm: str) -> None:
    hits = []
    cur_fn = ""
    for ln in disasm.splitlines():
        if ln.endswith(">:"):
            cur_fn = ln.strip()
            continue
        m = _UNALIGNED_RE.search(ln)
        if not m:
            continue
        op, base, off_s = m.group(1), m.group(2).strip(), m.group(3)
        if base in ("pc",):
            continue
        need = 2 if op in ("ldrh", "strh", "ldrsh") else 4
        if int(off_s, 0) % need:
            hits.append(f"{cur_fn} | {ln.strip()}")
    if hits:
        raise RuntimeError("FATAL SCTLR.A=1: instrucciones con offset desalineado:\n  " + "\n  ".join(hits))
    print("  [GATE] 0 accesos LDR/STR con offset desalineado (SCTLR.A = 1 OK)")


def gate_stack_frames(su_files) -> dict:
    frames = {}
    worst = ("", 0)
    for su in su_files:
        if not Path(su).is_file():
            raise RuntimeError(f"Falta {su} (-fstack-usage)")
        for ln in Path(su).read_text(encoding="utf-8", errors="ignore").splitlines():
            parts = ln.split("\t")
            if len(parts) < 3:
                continue
            fn = parts[0].rsplit(":", 1)[-1]
            sz = int(parts[1])
            kind = parts[2].strip()
            if kind not in ("static",):
                raise RuntimeError(f"Pila dinamica prohibida (VLA/alloca): {ln}")
            if sz > MAX_FRAME_STACK:
                raise RuntimeError(f"Frame de pila > {MAX_FRAME_STACK} B: {ln}")
            frames[fn] = max(frames.get(fn, 0), sz)
            if sz > worst[1]:
                worst = (fn, sz)
    print(f"  [GATE] frames <= {MAX_FRAME_STACK} B (peor: {worst[0]} = {worst[1]} B)")
    return frames


def gate_call_chain(disasm: str, frames: dict) -> None:
    """Profundidad de pila acumulada de nuestro codigo (grafo de llamadas BL/BLX directos).
    No incluye la pila del despachador nativo de MMK ni las APIs Stock llamadas por puntero."""
    calls = {}
    tail_targets = {}
    cur = None
    fn_re = re.compile(r"^[0-9a-f]+ <([^>]+)>:")
    bl_re = re.compile(r"\bblx?(?:\.w)?\s+(?:0x)?[0-9a-f]+ <([^>+]+)>")
    b_re = re.compile(r"\bb(?:\.w)?\s+(?:0x)?[0-9a-f]+ <([^>+]+)>")
    for ln in disasm.splitlines():
        m = fn_re.match(ln)
        if m:
            cur = m.group(1)
            calls.setdefault(cur, set())
            tail_targets.setdefault(cur, set())
            continue
        if cur:
            b = bl_re.search(ln)
            if b and b.group(1) != cur:
                calls[cur].add(b.group(1))
            else:
                bt = b_re.search(ln)
                if bt and bt.group(1) != cur:
                    tail_targets[cur].add(bt.group(1))
    for fn, ts in tail_targets.items():
        for t in ts:
            if t in calls:
                calls[fn].add(t)

    memo = {}

    def depth(fn, stack=()):
        if fn in memo:
            return memo[fn]
        if fn in stack:
            return (0, [fn + " (recursion)"])
        best = (0, [])
        for c in calls.get(fn, ()):
            d = depth(c, stack + (fn,))
            if d[0] > best[0]:
                best = d
        res = (frames.get(fn.split(".")[0], frames.get(fn, 0)) + best[0], [fn] + best[1])
        memo[fn] = res
        return res

    extra_roots = {"v2000_hook_mainmenu_get_item", "pdp_aviso", "mic_isr", "sms_v2_pb_callback", "sms_v2_cold_boot_init"}
    roots = [f for f in calls if f.endswith("win_proc") or f.startswith("sms_v2_hook_") or f.startswith("v2000_hook_") or f.endswith("_menu_entry") or f.endswith("_entry") or f in extra_roots]
    worst = (0, [])
    for r in roots:
        d = depth(r)
        if d[0] > worst[0]:
            worst = d
    print(f"  [GATE] cadena de pila mas profunda = {worst[0]} B: {' -> '.join(worst[1])}")
    if worst[0] > MAX_CHAIN_STACK:
        raise RuntimeError(f"Cadena de pila {worst[0]} B > {MAX_CHAIN_STACK} B: {' -> '.join(worst[1])}")



def main(argv=None):
    import argparse
    ap = argparse.ArgumentParser()
    ap.add_argument("elf")
    ap.add_argument("su", nargs="+")
    ap.add_argument("--objdump", default="arm-none-eabi-objdump")
    a = ap.parse_args(argv)
    dis = subprocess.run([a.objdump, "-d", a.elf], capture_output=True, text=True, check=True).stdout
    gate_unaligned(dis)
    frames = gate_stack_frames(a.su)
    gate_call_chain(dis, frames)
    print("OK: todos los gates superados")


if __name__ == "__main__":
    try:
        main()
    except RuntimeError as e:
        print(str(e), file=sys.stderr)
        sys.exit(1)
