"""Symbolic ELF + Stock ABI catalog resolution and fault formatting for MOCOR V2000."""

from __future__ import annotations

import bisect
import json
import struct
import subprocess
from pathlib import Path
from typing import Any

from capstone import CS_ARCH_ARM, CS_MODE_ARM, CS_MODE_THUMB, Cs
from unicorn.arm_const import (
    UC_ARM_REG_CPSR,
    UC_ARM_REG_LR,
    UC_ARM_REG_PC,
    UC_ARM_REG_R0,
    UC_ARM_REG_R1,
    UC_ARM_REG_R2,
    UC_ARM_REG_R3,
    UC_ARM_REG_R4,
    UC_ARM_REG_R5,
    UC_ARM_REG_R6,
    UC_ARM_REG_R7,
    UC_ARM_REG_R8,
    UC_ARM_REG_R9,
    UC_ARM_REG_R10,
    UC_ARM_REG_R11,
    UC_ARM_REG_R12,
    UC_ARM_REG_SP,
)

V2000_ROOT = Path(__file__).resolve().parents[3]
SMS_ROOT = V2000_ROOT / "99_NO_FLASHEAR_DESARROLLO" / "v2000_sms_v2"
CATALOG_PATH = V2000_ROOT / ".agents" / "skills" / "mocor-v2000" / "references" / "mocor_abi_catalog.json"
DEFAULT_ELF_PATH = SMS_ROOT / "out" / "sms_v2.elf"
NM_PATH = V2000_ROOT / "99_NO_FLASHEAR_DESARROLLO" / "tools" / "bin" / "arm-none-eabi-nm.exe"

PAYLOAD_BASE = 0x88D24000
USER_BASE = 0x88000000


class MocorFault(RuntimeError):
    """Base exception raised by MocorEmu when an ABI, memory, heap, or CPU fault occurs."""

    def __init__(
        self,
        fault_type: str,
        message: str,
        report: str = "",
        pc: int = 0,
        lr: int = 0,
        sp: int = 0,
    ) -> None:
        super().__init__(message)
        self.fault_type = fault_type
        self.report = report or f"[{fault_type}] {message}"
        self.pc = pc
        self.lr = lr
        self.sp = sp


class MocorMemoryFault(MocorFault):
    """Invalid, unmapped, or read-only memory access in Unicorn."""


class MocorStackOverflowError(MocorFault):
    """Stack pointer crossed stack guard boundary or overflowed."""


class MocorInfiniteLoopError(MocorFault):
    """Instruction budget or execution timeout exceeded."""


class MocorHeapError(MocorFault):
    """Heap redzone corruption, double-free, invalid free, or use-after-free."""


class MocorForbiddenApiError(MocorFault):
    """Call to a known crash-prone / forbidden Stock V05 address."""


class MocorAssertionError(MocorFault):
    """Stock SCI_Assert or ABI contract assertion triggered."""


class MocorStatusBarError(MocorFault):
    """Attempted LCD draw into protected native 18px StatusBar (y < 18)."""


def _parse_elf32_symbols_py(elf_path: Path) -> dict[str, int]:
    """Pure Python ELF32 .symtab/.strtab parser (fallback if nm.exe fails on Windows)."""
    data = elf_path.read_bytes()
    if len(data) < 52 or data[:4] != b"\x7fELF" or data[4] != 1:
        return {}
    e_shoff = struct.unpack_from("<I", data, 32)[0]
    e_shentsize, e_shnum = struct.unpack_from("<HH", data, 46)
    if e_shoff == 0 or e_shnum == 0:
        return {}

    shdrs = []
    for i in range(e_shnum):
        off = e_shoff + i * e_shentsize
        if off + 40 > len(data):
            break
        sh = struct.unpack_from("<10I", data, off)
        shdrs.append(sh)

    syms: dict[str, int] = {}
    for sh in shdrs:
        sh_type = sh[1]
        if sh_type != 2:  # SHT_SYMTAB
            continue
        sh_offset, sh_size, sh_link = sh[4], sh[5], sh[6]
        if sh_link >= len(shdrs):
            continue
        str_sh = shdrs[sh_link]
        str_off, str_size = str_sh[4], str_sh[5]
        strtab = data[str_off : str_off + str_size]
        cnt = sh_size // 16
        for idx in range(cnt):
            soff = sh_offset + idx * 16
            if soff + 16 > len(data):
                break
            st_name, st_value, _st_size, st_info, _st_other, st_shndx = struct.unpack_from("<IIIBBH", data, soff)
            if st_name == 0 or st_shndx == 0:
                continue
            st_type = st_info & 0xF
            if st_type not in (0, 1, 2):  # NOTYPE, OBJECT, FUNC
                continue
            end = strtab.find(b"\x00", st_name)
            name = strtab[st_name:end].decode("ascii", "replace") if end >= 0 else ""
            if not name or name.startswith("$"):
                continue
            syms[name] = st_value
    return syms


def load_elf_symbols(elf_path: Path | None = None) -> dict[str, int]:
    """Load ELF symbol map using arm-none-eabi-nm with pure-Python ELF32 fallback."""
    target = elf_path or DEFAULT_ELF_PATH
    if not target.is_file():
        return {}
    if NM_PATH.is_file():
        try:
            res = subprocess.run([str(NM_PATH), str(target)], capture_output=True, text=True, check=True)
            syms: dict[str, int] = {}
            for ln in res.stdout.splitlines():
                p = ln.split()
                if len(p) >= 3:
                    try:
                        syms[p[2]] = int(p[0], 16)
                    except ValueError:
                        pass
            if syms:
                return syms
        except (OSError, subprocess.SubprocessError):
            pass
    return _parse_elf32_symbols_py(target)


# Extra verified Stock internal helpers not listed as public SDK entrypoints
EXTRA_STOCK_SYMBOLS: dict[int, str] = {
    0x885FA99A: "MMI_RegWinIdNameArr",
    0x885FA9B6: "MMI_GetWinIdName",
    0x8809E404: "SCI_Assert",
    0x8809E434: "SCI_Trace",
    0x8809E484: "memcpy_veneer",
    0x8809DF54: "SCI_TraceErr",
    0x8809E3DC: "SCI_ALLOCA_EX",
    0x8809E49C: "SCI_MEMCLR_EX",
    0x8809DA8C: "LCD_MemSet16",
    0x8833E90E: "MMISET_GetCurrentLanguageType",
    0x883858D0: "IGUICTRL_GetCtrlHandle_body",
    0x880646FC: "IM_GetCtrlObj",
    0x880AA122: "EDIT_GetObjByHandle",
    0x880AA0EA: "EDIT_GetBaseType",
    0x8860AE0E: "GUICTRL_IsType",
    0x880C38E6: "Tm2Second_body",
    0x880C3976: "Second2Tm_body",
    0x880B0296: "GUI_FillRect_PixelLoop",
    0x880AD26E: "GUI_ClipLayerRect",
    0x880AD228: "UILAYER_GetLayerInfo",
    0x880AD196: "UILAYER_ResolveLayer",
    0x880AC66E: "GUI_IntersectRect",
    0x885E9224: "GUISTR_MeasureCore",
    0x885E91B0: "GUISTR_NormalizeState",
    0x885EB722: "GUISTR_HasRegion",
    0x88B2EE98: "MMISMS_BcdToAscii",
    0x88B4F4BE: "MMIAPICOM_BcdToStr",
}


class SymbolTable:
    """Resolves Thumb/ARM32 addresses across sms_v2.elf and Stock V05 ABI catalog."""

    def __init__(self, elf_path: Path | None = None, catalog_path: Path | None = None) -> None:
        self.elf_path = elf_path or DEFAULT_ELF_PATH
        self.catalog_path = catalog_path or CATALOG_PATH
        self.elf_syms: dict[str, int] = load_elf_symbols(self.elf_path)

        self.verified_apis: dict[int, str] = {}
        self.forbidden_apis: dict[int, str] = {}
        self.hook_sites: set[int] = set()
        self.catalog: dict[str, Any] = {}

        if self.catalog_path.is_file():
            self.catalog = json.loads(self.catalog_path.read_text(encoding="utf-8"))
            for item in self.catalog.get("verified_apis", []):
                addr = int(item["addr"], 16) & ~1
                self.verified_apis[addr] = item["name"]
            for item in self.catalog.get("forbidden_apis", []):
                addr = int(item["addr"], 16) & ~1
                self.forbidden_apis[addr] = item["name"]
            for raw_addr in self.catalog.get("protected_patches", {}).get("hook_sites_user_image", []):
                self.hook_sites.add(int(raw_addr, 16) & ~1)

        # Build sorted address indices for nearest-symbol resolution
        self._elf_addrs: list[int] = []
        self._elf_names: list[str] = []
        elf_pairs: dict[int, str] = {}
        for name, val in self.elf_syms.items():
            even = val & ~1
            if even >= PAYLOAD_BASE:
                # Prefer non-$ and non-local names if multiple aliases share address
                prev = elf_pairs.get(even)
                if prev is None or (prev.startswith(".") and not name.startswith(".")):
                    elf_pairs[even] = name
        for addr in sorted(elf_pairs):
            self._elf_addrs.append(addr)
            self._elf_names.append(elf_pairs[addr])

        stock_pairs: dict[int, str] = dict(EXTRA_STOCK_SYMBOLS)
        stock_pairs.update(self.verified_apis)
        self._stock_addrs: list[int] = sorted(stock_pairs)
        self._stock_names: list[str] = [stock_pairs[a] for a in self._stock_addrs]

        self._cs_thumb = Cs(CS_ARCH_ARM, CS_MODE_THUMB)
        self._cs_arm = Cs(CS_ARCH_ARM, CS_MODE_ARM)

    def resolve(self, addr: int) -> str:
        """Return a human-readable symbolic label for any code address."""
        even = addr & ~1
        if even in self.forbidden_apis:
            return f"[FORBIDDEN] {self.forbidden_apis[even]} (0x{even:08x})"
        if even in self.verified_apis:
            return f"{self.verified_apis[even]} (0x{even:08x})"
        if even in EXTRA_STOCK_SYMBOLS:
            return f"{EXTRA_STOCK_SYMBOLS[even]} (0x{even:08x})"

        if even >= PAYLOAD_BASE and self._elf_addrs:
            idx = bisect.bisect_right(self._elf_addrs, even) - 1
            if idx >= 0:
                base = self._elf_addrs[idx]
                off = even - base
                if off < 0x2000:
                    return f"{self._elf_names[idx]}+0x{off:x} (0x{even:08x})"

        if USER_BASE <= even < PAYLOAD_BASE and self._stock_addrs:
            idx = bisect.bisect_right(self._stock_addrs, even) - 1
            if idx >= 0:
                base = self._stock_addrs[idx]
                off = even - base
                if off == 0:
                    return f"{self._stock_names[idx]} (0x{even:08x})"
                if off < 0x400:
                    return f"{self._stock_names[idx]}+0x{off:x} (0x{even:08x})"

        if even >= 0x88FF0000:
            return f"EMU_STUB_0x{even:08x}"
        if USER_BASE <= even < PAYLOAD_BASE:
            return f"STOCK_0x{even:08x}"
        return f"0x{addr:08x}"

    def disasm_around(self, img_bytes: bytes, user_base: int, pc: int, is_thumb: bool, span: int = 16) -> list[str]:
        """Disassemble a small window around pc using Capstone."""
        even_pc = pc & ~1
        if not (user_base <= even_pc < user_base + len(img_bytes)):
            return [f"  <pc 0x{even_pc:08x} outside EXEC_USER_IMAGE>"]

        step = 2 if is_thumb else 4
        start_va = max(user_base, (even_pc - span) & ~(step - 1))
        end_va = min(user_base + len(img_bytes), even_pc + span + 8)
        code = img_bytes[start_va - user_base : end_va - user_base]
        cs = self._cs_thumb if is_thumb else self._cs_arm
        lines: list[str] = []
        for ins in cs.disasm(code, start_va):
            mark = "=>" if ins.address == even_pc else "  "
            lines.append(f"  {mark} 0x{ins.address:08x}: {ins.mnemonic:<8s} {ins.op_str}")
        return lines or [f"  <unable to decode bytes at 0x{even_pc:08x}>"]


def format_fault_report(
    emu: Any,
    fault_type: str,
    detail: str,
    pc: int | None = None,
    extra_lines: list[str] | None = None,
) -> str:
    """Build a detailed symbolic crash / ABI violation report from live Unicorn state."""
    uc = emu.uc
    syms: SymbolTable = emu.symbols
    cur_pc = (uc.reg_read(UC_ARM_REG_PC) if pc is None else pc) & 0xFFFFFFFF
    lr = uc.reg_read(UC_ARM_REG_LR) & 0xFFFFFFFF
    sp = uc.reg_read(UC_ARM_REG_SP) & 0xFFFFFFFF
    cpsr = uc.reg_read(UC_ARM_REG_CPSR) & 0xFFFFFFFF
    is_thumb = bool(cpsr & 0x20)

    regs = [
        ("R0", uc.reg_read(UC_ARM_REG_R0)),
        ("R1", uc.reg_read(UC_ARM_REG_R1)),
        ("R2", uc.reg_read(UC_ARM_REG_R2)),
        ("R3", uc.reg_read(UC_ARM_REG_R3)),
        ("R4", uc.reg_read(UC_ARM_REG_R4)),
        ("R5", uc.reg_read(UC_ARM_REG_R5)),
        ("R6", uc.reg_read(UC_ARM_REG_R6)),
        ("R7", uc.reg_read(UC_ARM_REG_R7)),
        ("R8", uc.reg_read(UC_ARM_REG_R8)),
        ("R9", uc.reg_read(UC_ARM_REG_R9)),
        ("R10", uc.reg_read(UC_ARM_REG_R10)),
        ("R11", uc.reg_read(UC_ARM_REG_R11)),
        ("R12", uc.reg_read(UC_ARM_REG_R12)),
        ("SP", sp),
        ("LR", lr),
        ("PC", cur_pc),
    ]

    stack_top = getattr(emu, "STACK_TOP", 0x82FE0000)
    stack_base = getattr(emu, "STACK_BASE", 0x82FD8000)
    cur_depth = max(0, stack_top - sp) if stack_base - 0x4000 <= sp <= stack_top else -1
    peak_depth = getattr(emu, "peak_stack_bytes", 0)

    out: list[str] = [
        f"================ MOCOR EMU FAULT: {fault_type} ================",
        f"Detail : {detail}",
        f"PC     : 0x{cur_pc:08x} -> {syms.resolve(cur_pc)} ({'Thumb' if is_thumb else 'ARM'})",
        f"LR     : 0x{lr:08x} -> {syms.resolve(lr)}",
        f"SP     : 0x{sp:08x} (depth={cur_depth} B, peak={peak_depth} B) | CPSR=0x{cpsr:08x}",
        "Registers:",
    ]
    for i in range(0, len(regs), 4):
        chunk = "  " + "  ".join(f"{k:<3s}=0x{v:08x}" for k, v in regs[i : i + 4])
        out.append(chunk)

    # Symbolic stack trace: PC -> LR -> stack scan for return addresses in 0x88000000..0x88FFFFFF
    out.append("Symbolic Stack Trace:")
    out.append(f"  #00 PC  0x{cur_pc:08x}  {syms.resolve(cur_pc)}")
    seen_frames = {cur_pc & ~1}
    frame_idx = 1
    if 0x88000000 <= lr < 0x89000000 and (lr & ~1) not in seen_frames:
        seen_frames.add(lr & ~1)
        probe = (lr - 4) if lr < 0x88FF0000 else lr
        out.append(f"  #{frame_idx:02d} LR  0x{lr:08x}  {syms.resolve(probe)}")
        frame_idx += 1

    if stack_base <= sp < stack_top:
        scan_end = min(stack_top, sp + 2048)
        for addr in range(sp & ~3, scan_end, 4):
            if frame_idx >= 24:
                break
            try:
                val = struct.unpack("<I", uc.mem_read(addr, 4))[0]
            except Exception:
                break
            if 0x88000000 <= val < 0x88F00000 and ((val & 1) or (val & 3) == 0):
                even = val & ~1
                if even in seen_frames:
                    continue
                # Filter unlikely data words by checking if resolved to payload or known stock symbol
                sym = syms.resolve(max(USER_BASE, val - 4))
                if not sym.startswith("STOCK_") or (val & 1):
                    seen_frames.add(even)
                    out.append(f"  #{frame_idx:02d} SP+0x{addr - sp:03x} 0x{val:08x}  {sym}")
                    frame_idx += 1

    recent_pcs = list(getattr(emu, "recent_pcs", []))
    if recent_pcs:
        out.append("Recent Execution Trail (oldest -> newest):")
        for rpc in recent_pcs[-10:]:
            out.append(f"  - 0x{rpc:08x}  {syms.resolve(rpc)}")

    img_bytes = getattr(emu, "img_bytes", b"")
    if img_bytes:
        out.append("Disassembly around PC:")
        out.extend(syms.disasm_around(img_bytes, USER_BASE, cur_pc, is_thumb, span=14))

    wins = getattr(emu, "win_stack", [])
    focus = getattr(emu, "focus_win", 0)
    live_allocs = getattr(emu, "live_allocs", {})
    max_alloc = getattr(emu, "max_alloc", 0)
    out.append(
        f"UI/RTOS State: focus_win=0x{focus:08x}, win_stack={[hex(w) for w in wins]}, "
        f"live_allocs={len(live_allocs)}, max_alloc={max_alloc} B"
    )
    if extra_lines:
        out.extend(extra_lines)
    out.append("=" * 64)
    return "\n".join(out)
