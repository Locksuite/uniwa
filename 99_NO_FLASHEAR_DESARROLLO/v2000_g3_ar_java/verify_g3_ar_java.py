"""Hardened verification & Unicorn Cortex-A7 emulation suite for ROM #2:
UNIWA_V2000_G3_AR_ES_JAR_LOCK.pac (G3_AR + Java + Admin PIN + 1,500 ME SMS)

Tests:
1. PAC structural integrity, SPRD CRC16 (wCRC1/wCRC2), 25 untouched partitions SHA-256 identical
   to G3_full, ROM #1 untouched, boot.jar full ZIP CRC integrity (testzip() is None),
   FM Radio STILL blocked at BOTH 0x88B1E4A0 (G3 G8K1 hook) AND 0x88B216AA (RET0),
   Browser 8 entrypoints RET0, VoLTE/Spanish/Games/SMSX preserved, ONLY 0x88ECCB50 hooked in JVM2.
2. Hardened Admin PIN & Java Launch Gate:
   - Persistence via Kernel UserNV 0xC5C0 (ZERO writes to C:\!)
   - Deliberately POISONS r9 = 0xDEADBEEF during MMK window callbacks to prove v09_call2_with_sb
     restores JVM2's exact saved sb on async replay AND restores caller's r9 afterward!
   - Settings 'Control JAR' appends item, refreshes subtitle in-place on MSG_GET_FOCUS (is_replace=1),
     supports KEY_LEFT/KEY_RIGHT mode cycling, wrong PIN rejection, PIN change + reboot persistence,
     Mode 0/1/2 enforcement, anti-rename (size, crc32), ROM boot.jar bypass, revoke whitelist,
     and strict y >= 18 StatusBar guard on every LCD draw call.
3. Complete 1,500 ME SMS Storage Expansion Emulation (all 11 patched Stock sites):
   - GetMaxNvSms == 1500 (exact Kernel MN_NEW_SMS_IN_NV_MAX_NUM = 0x5DC)
   - Read/Write NV mapping: 0..199 -> 0xC380..0xC447, 200..1499 -> 0xD000..0xD513, sync polarity, OOB guard
   - Split DelAllNvSms(1500) erases ONLY SMS ranges, preserving G3 NV (0xC448..0xC5BC),
     JarLock NV (0xC5C0), and Contacts (0xCB50..0xCF48)!
   - NV[8] 1-bit packed lock flags (NV8_Get, NV8_Set, AND full patched V09 NV8_LockList 0x880ADA5C!)
   - NV[17] 4-bit nibble folders with legacy uint32[200] auto-migration + patched BootRead1 (0x885D05CE),
     BootRead2 (0x885D09C2), SetFolder (0x885EF254), and Inline RAM Write (0x880AE836)!
   - V09 OrderList pool allocator (0x880AC67A) cleanly allocates & chains 1,760 nodes (211,200 B)!
4. G8K1 Menus (Java 0x6d visible, Internet hidden), 32 V09 languages, Argentina MCC 722 APNs.
"""

from __future__ import annotations

import hashlib
import io
import pathlib
import struct
import subprocess
import zipfile
import zlib

from unicorn import (
    Uc,
    UC_ARCH_ARM,
    UC_MODE_ARM,
    UC_MODE_THUMB,
    UC_HOOK_CODE,
    UC_HOOK_MEM_READ,
    UC_HOOK_MEM_WRITE,
)
from unicorn.arm_const import (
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
    UC_ARM_REG_R11,
    UC_ARM_REG_SP,
    UC_ARM_REG_LR,
    UC_ARM_REG_PC,
)

ROOT = pathlib.Path(__file__).resolve().parent
OUT_PAC = ROOT / "out" / "UNIWA_V2000_G3_AR_ES_JAR_LOCK.pac"
OUT_USER = ROOT / "out" / "EXEC_USER_IMAGE_G3_AR_JAR_LOCK.bin"
OUT_RES = ROOT / "out" / "mmi_res_240X320_G3_AR_JAR_LOCK.bin"
ELF_PATH = ROOT / "out" / "jar_lock.elf"
ROM1_PAC = ROOT.parent / "v2000_g3_ar" / "out" / "UNIWA_V2000_G3_AR_ES.pac"

ZIP_PATH = pathlib.Path(r"C:\Users\israe\Downloads\UNIWA-20261211T062001Z-1-001.zip")
G3_FULL_PAC_IN_ZIP = "UNIWA/גרסה שלישית/3_ציבורית_מלאה_בלי_בחירה.pac"

BASE = 0x88000000
RAM_BASE = 0x80000000
RAM_SIZE = 0x02000000
STACK_TOP = 0x80FFF000
HALT_ADDR = 0x80FFE000
POISON_R9 = 0xDEADBEEF

# Verified MOCOR 20A Messages & Keycodes
MSG_OPEN_WINDOW    = 0xF021
MSG_CLOSE_WINDOW   = 0xF022
MSG_GET_FOCUS      = 0xF024
MSG_FULL_PAINT     = 0xF025
MSG_NOTIFY_OK      = 0xE001
MSG_NOTIFY_CANCEL  = 0xE002
MSG_NOTIFY_MIDSK   = 0xE004
MSG_KEYDOWN_UP     = 0xFA01
MSG_KEYDOWN_DOWN   = 0xFA02
MSG_KEYDOWN_LEFT   = 0xFA03
MSG_KEYDOWN_RIGHT  = 0xFA04
MSG_KEYDOWN_1      = 0xFA08
MSG_KEYDOWN_2      = 0xFA09
MSG_KEYDOWN_3      = 0xFA0A
MSG_KEYDOWN_4      = 0xFA0B
MSG_KEYDOWN_9      = 0xFA10
MSG_KEYDOWN_STAR   = 0xFA11
MSG_KEYDOWN_0      = 0xFA12
MSG_KEYDOWN_OK     = 0xFA16
MSG_KEYDOWN_CANCEL = 0xFA17
MSG_KEYDOWN_RED    = 0xFA18
MSG_KEYDOWN_WEB    = 0xFA1B

WIN_ID_SETTINGS_MAIN = 0x00180001
CTRL_ID_SETTINGS_LST = 0x0018002C
WIN_ID_JVM_MAIN      = 0x00300002
WIN_JARLOCK_SETTINGS = 0x003E0200
WIN_JARLOCK_PIN      = 0x003E0201

JARLOCK_RT_PTR_ADDR  = 0x817DADE0
JARLOCK_RT_CHK_ADDR  = 0x817DADE4
JARLOCK_NV_ID        = 0xC5C0

KEY_MSG_DIGIT = {
    "0": MSG_KEYDOWN_0,
    "1": MSG_KEYDOWN_1,
    "2": MSG_KEYDOWN_2,
    "3": MSG_KEYDOWN_3,
    "4": MSG_KEYDOWN_4,
    "9": MSG_KEYDOWN_9,
}


def make_crc16_table() -> list[int]:
    tab = []
    for i in range(256):
        c = i
        for _ in range(8):
            c = ((c >> 1) ^ 0xA001) if (c & 1) else (c >> 1)
        tab.append(c & 0xFFFF)
    return tab


CRC_TAB = make_crc16_table()


def fast_crc16(buf: bytes) -> int:
    crc = 0
    for b in buf:
        crc = ((crc >> 8) ^ CRC_TAB[(crc ^ b) & 0xFF]) & 0xFFFF
    return crc


def parse_pac(pac_bytes: bytes) -> tuple[int, list[tuple[str, int, bytes]]]:
    file_count, entries_off = struct.unpack_from("<II", pac_bytes, 52 + 1024)
    ent_sz = 2580
    entries = []
    for idx in range(file_count):
        e = pac_bytes[entries_off + idx * ent_sz : entries_off + (idx + 1) * ent_sz]
        sz = struct.unpack_from("<I", e, 1540)[0]
        off = struct.unpack_from("<I", e, 1552)[0]
        fname = e[516:1028].decode("utf-16-le", "ignore").split("\x00", 1)[0]
        payload = pac_bytes[off : off + sz] if (sz > 0 and off > 0) else b""
        entries.append((fname, sz, payload))
    return file_count, entries


def decode_branch32(blob: bytes, addr: int) -> tuple[str, int] | None:
    hw1, hw2 = struct.unpack_from("<HH", blob, addr - BASE)
    if (hw1 & 0xF800) != 0xF000:
        return None
    if (hw2 & 0xD000) == 0xD000:
        kind = "BL"
    elif (hw2 & 0xD000) == 0x9000:
        kind = "B.W"
    else:
        return None
    s = (hw1 >> 10) & 1
    imm10 = hw1 & 0x3FF
    j1 = (hw2 >> 13) & 1
    j2 = (hw2 >> 11) & 1
    imm11 = hw2 & 0x7FF
    i1 = (~(j1 ^ s)) & 1
    i2 = (~(j2 ^ s)) & 1
    imm = (s << 24) | (i1 << 23) | (i2 << 22) | (imm10 << 12) | (imm11 << 1)
    if s:
        imm -= (1 << 25)
    return kind, (addr + 4 + imm) & 0xFFFFFFFF


def decode_bl(blob: bytes, addr: int) -> int | None:
    res = decode_branch32(blob, addr)
    return res[1] if (res and res[0] == "BL") else None


def decode_bw(blob: bytes, addr: int) -> int | None:
    res = decode_branch32(blob, addr)
    return res[1] if (res and res[0] == "B.W") else None


def load_elf_syms() -> dict[str, int]:
    nm = ROOT.parent / "tools" / "bin" / "arm-none-eabi-nm.exe"
    out = subprocess.check_output([str(nm), "-n", str(ELF_PATH)], text=True)
    syms = {}
    for ln in out.splitlines():
        cols = ln.split()
        if len(cols) >= 3:
            syms[cols[2]] = int(cols[0], 16)
    return syms


def attach_sctlr_a_hook(uc: Uc) -> list[tuple[int, int, int, int]]:
    """Enforce UMS9117 hardware SCTLR.A = 1 strict alignment checking (set at Kernel 0x81AC68A0/0x81AC6910).
    ARMv7-A: 16-bit accesses require 2-byte alignment; 32-bit and LDRD/STRD require 4-byte alignment."""
    faults: list[tuple[int, int, int, int]] = []

    def mem_cb(mu, access, address, size, _val, _ud):
        req = 2 if size == 2 else (4 if size >= 4 else 1)
        if (address & (req - 1)) != 0:
            faults.append((mu.reg_read(UC_ARM_REG_PC), access, address, size))
            mu.emu_stop()

    uc.hook_add(UC_HOOK_MEM_READ | UC_HOOK_MEM_WRITE, mem_cb)
    uc._sctlr_a_faults = faults  # type: ignore[attr-defined]
    return faults


def make_uc(user_img: bytes) -> Uc:
    uc = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
    rom_sz = (len(user_img) + 0xFFF) & ~0xFFF
    uc.mem_map(BASE, rom_sz)
    uc.mem_write(BASE, user_img)
    uc.mem_map(RAM_BASE, RAM_SIZE)
    attach_sctlr_a_hook(uc)
    return uc


def call_thumb(
    uc: Uc,
    va: int,
    r0: int = 0,
    r1: int = 0,
    r2: int = 0,
    r3: int = 0,
    stubs: dict[int, callable] | None = None,
    max_insns: int = 100000,
) -> tuple[int, int]:
    stubs = stubs or {}
    faults = getattr(uc, "_sctlr_a_faults", None)
    if faults is not None:
        faults.clear()
    uc.reg_write(UC_ARM_REG_R0, r0)
    uc.reg_write(UC_ARM_REG_R1, r1)
    uc.reg_write(UC_ARM_REG_R2, r2)
    uc.reg_write(UC_ARM_REG_R3, r3)
    uc.reg_write(UC_ARM_REG_SP, STACK_TOP)
    uc.reg_write(UC_ARM_REG_LR, HALT_ADDR | 1)

    handles = []
    if stubs:
        def code_cb(mu, address, size, _):
            fn = stubs.get(address & ~1)
            if fn is not None:
                ret = fn(mu)
                if ret is not None:
                    mu.reg_write(UC_ARM_REG_R0, ret)
                lr = mu.reg_read(UC_ARM_REG_LR)
                mu.reg_write(UC_ARM_REG_PC, lr | 1)

        handles.append(uc.hook_add(UC_HOOK_CODE, code_cb))

    try:
        uc.emu_start(va | 1, HALT_ADDR, count=max_insns)
    finally:
        for h in handles:
            uc.hook_del(h)

    if faults:
        pc_f, acc_f, addr_f, sz_f = faults[0]
        raise AssertionError(
            f"HARDWARE ALIGNMENT FAULT (SCTLR.A=1) at PC=0x{pc_f:08x}: "
            f"access={acc_f} addr=0x{addr_f:08x} size={sz_f} (entry=0x{va:08x})"
        )
    pc_end = uc.reg_read(UC_ARM_REG_PC) & ~1
    assert pc_end == HALT_ADDR, f"0x{va:08x} did not return cleanly (ended at 0x{pc_end:08x})"
    sp_delta = uc.reg_read(UC_ARM_REG_SP) - STACK_TOP
    assert sp_delta == 0, f"0x{va:08x} unbalanced SP delta={sp_delta}"
    return uc.reg_read(UC_ARM_REG_R0), sp_delta


def test_1_pac_and_g3_ar_base(syms: dict[str, int]) -> tuple[bytes, bytes]:
    print("=== 1. PAC Integrity, boot.jar ZIP Check, FM/Browser OFF & Hook Audit ===")
    pac = OUT_PAC.read_bytes()
    user_img = OUT_USER.read_bytes()
    res_img = OUT_RES.read_bytes()

    total_sz = struct.unpack_from("<I", pac, 48)[0]
    assert total_sz == len(pac) == 52_577_042, f"Unexpected PAC size: {len(pac)}"
    wcrc1, wcrc2 = struct.unpack_from("<HH", pac, 0x848)
    assert wcrc1 == fast_crc16(pac[:2120]), "wCRC1 mismatch"
    assert wcrc2 == fast_crc16(pac[2124:]), "wCRC2 mismatch"

    with zipfile.ZipFile(ZIP_PATH) as zf:
        base_pac = zf.read(G3_FULL_PAC_IN_ZIP)

    fc_out, ent_out = parse_pac(pac)
    fc_base, ent_base = parse_pac(base_pac)
    assert fc_out == fc_base
    for (n1, s1, p1), (n2, s2, p2) in zip(ent_out, ent_base):
        assert n1 == n2
        if n1 == "EXEC_USER_IMAGE.bin":
            assert p1 == user_img and s1 == 16_773_120
        elif n1 == "mmi_res_240X320.bin":
            assert p1 == res_img and s1 == 15_491_312
        else:
            assert s1 == s2 and hashlib.sha256(p1).hexdigest() == hashlib.sha256(p2).hexdigest(), f"{n1} changed!"

    # Verify FULL boot.jar ZIP integrity (fixes BUG #1!)
    jar1_off = 0x88E68000 - BASE
    magic, cnt, jar1_tot = struct.unpack_from("<4sII", user_img, jar1_off)
    assert magic == b"JAR1" and cnt == 1 and jar1_tot == 0x3AE10
    ent_off, ent_sz = struct.unpack_from("<II", user_img, jar1_off + 0x20)
    assert ent_off == 0x50 and ent_sz == 0x3ADB9
    boot_jar = user_img[jar1_off + ent_off : jar1_off + ent_off + ent_sz]
    with zipfile.ZipFile(io.BytesIO(boot_jar), "r") as zf:
        assert zf.testzip() is None, "boot.jar ZIP CRC failed!"
        assert len(zf.namelist()) == 281, f"Unexpected boot.jar member count: {len(zf.namelist())}"
    assert not any(user_img[0x88EA2E10 - BASE : 0x88EA2F00 - BASE]), "Gap after JAR1 polluted!"

    # Verify G3_AR base + FM Radio STILL blocked at 0x88B1E4A0 AND 0x88B216AA (fixes BUG #3!)
    assert decode_bw(user_img, 0x88B1E4A0) == 0x88E510EC, "FM Radio 0x88B1E4A0 G3 G8K1 hook was broken!"
    uc = make_uc(user_img)
    heap_ptr = [RAM_BASE + 0x180000]
    out_mask_ptr = RAM_BASE + 0x1000

    def alloc_g8k1(mu):
        sz = mu.reg_read(UC_ARM_REG_R0)
        ptr = heap_ptr[0]
        heap_ptr[0] = (heap_ptr[0] + sz + 15) & ~15
        mu.mem_write(ptr, b"\x00" * sz)
        return ptr

    ok, _ = call_thumb(uc, 0x88E516F6, r0=out_mask_ptr, stubs={0x880A1D3C: alloc_g8k1})
    assert ok == 1 and struct.unpack_from("<I", uc.mem_read(out_mask_ptr, 4))[0] == 0x0002
    disabled = [b for b in range(16) if call_thumb(uc, 0x88E51A70, r0=b)[0] != 0]
    assert disabled == [1], f"G8K1 disabled={disabled}"

    # Emulate MMIAPIFM_OpenMainWin (0x88B1E4A0) -> G3 hook checks G8K1(bit 1) -> MUST return 0!
    fm_main_ret, _ = call_thumb(uc, 0x88B1E4A0, r0=0, r1=0)
    assert fm_main_ret == 0, f"FM Radio 0x88B1E4A0 was NOT blocked (returned {fm_main_ret})!"

    # Browser 8 entrypoints RET0 + FM_OpenWin2 RET0 + V1 VoLTE whitelist RET0
    for va, name in [
        (0x88B216AA, "FM_OpenWin2"),
        (0x88B7B09A, "MMIBROWSER_Entry"),
        (0x88B7B238, "MMIBROWSER_Start"),
        (0x88B7B69A, "MMIBROWSER_Start2"),
        (0x88B77D10, "Brw_OpenMainWin"),
        (0x88B77BE2, "Brw2_MsgProc"),
        (0x88B77D22, "Brw_WinProc2"),
        (0x88B7814E, "Brw_WinProc"),
        (0x88B78538, "Brw_WinProc4"),
        (0x88AE36D0, "V1_ImsWhiteList"),
    ]:
        r0, _ = call_thumb(uc, va, r0=1, r1=2, r2=3)
        assert r0 == 0, f"{name} @0x{va:08x} returned {r0}"

    # Verify ONLY 0x88ECCB50 is hooked in JVM2; OpenSlot (0x88ECC3D6/0x88ECCB66) & RunWpath (0x88ECBD80) UNHOOKED!
    assert decode_bl(user_img, 0x88ECCB50) == syms["jarlock_hook_jvm_launch_slot"]
    assert decode_bl(user_img, 0x88ECC3D6) == 0x88EC8C28, "OpenSlot timer must stay unhooked!"
    assert decode_bl(user_img, 0x88ECCB66) == 0x88EC8C28, "OpenSlot click must stay unhooked!"
    assert decode_bl(user_img, 0x88ECBD80) == 0x88ECBBB4, "RunWpath inside LaunchSlot must stay unhooked (no double prompt)!"
    # Verify 5th Java block (VTABLE @0x88FA4800..0x88FA4880) & exact 798-entry JREL end @0x88EE3CE0!
    assert decode_bl(user_img, 0x88ED61B6) == 0x88FA4800, "Jelatine resolve_methods -> 0x88FA4800 call broken!"
    assert user_img[0xFA4800:0xFA4804] == bytes.fromhex("70b50446"), "Missing VTABLE block at 0x88FA4800 (causes crash on any JAR launch)!"
    assert decode_bl(user_img, 0x88FA4806) == 0x88ED7A52, "VTABLE -> 0x88ED7A52 call broken!"
    jrel_magic, jrel_cnt = struct.unpack_from("<4sI", user_img, 0xEE3060)
    assert jrel_magic == b"JREL" and jrel_cnt == 798 and struct.unpack_from("<I", user_img, 0xEE3CDC)[0] == 0x5494

    # Verify bogus FM/FMM hooks were completely removed!
    for va in (0x88628056, 0x8862813E, 0x8862827A, 0x8862844A, 0x88B1D79C):
        assert decode_bl(user_img, va) == 0x88B1D590, f"Bogus FMM hook still present at 0x{va:08x}"
    for va in (0x88B1F142, 0x88B1F176):
        assert decode_bl(user_img, va) == 0x88B1E57A, f"Bogus FM/media hook still present at 0x{va:08x}"

    # Verify PDP firewall NOT applied (0x88B093FE untouched vs G3_full)
    g3_user = next(p for fn, _, p in ent_base if fn == "EXEC_USER_IMAGE.bin")
    assert user_img[0x88B093FE - BASE : 0x88B09402 - BASE] == g3_user[0x88B093FE - BASE : 0x88B09402 - BASE]

    # Verify SMS 1500 bootloop-critical hooks & 0 B stack leaf invariant
    assert user_img[0x880AC6B8 - BASE : 0x880AC6BC - BASE] == bytes.fromhex("4ff04431"), (
        "CRITICAL: MMISMS_CreateOrderList (0x880AC6B8) MUST allocate from Dynamic App Heap (0x44444444), NOT 918KB Static Byte Heap!"
    )
    assert decode_bw(user_img, 0x882DB654) == syms["sms1500_nv17_read"], "MMISMS_NV17_Read hook missing!"
    assert decode_bl(user_img, 0x880BF0EA) == syms["sms1500_nv17_get_folder"], "5th NV17 DeleteFolder hook missing!"
    su_sms = (ROOT / "out" / "sms_1500.su").read_text(encoding="utf-8")
    get_folder_su = [ln for ln in su_sms.splitlines() if "sms1500_nv17_get_folder" in ln]
    assert len(get_folder_su) == 1 and int(get_folder_su[0].split("\t")[1]) <= 16, (
        f"sms1500_nv17_get_folder must be a tiny/0-byte leaf for deep BootRead stacks: {get_folder_su}"
    )

    # Verify Shortcut 'Internet' hidden, Tools menu 0x6d ('Java'), MIME strings, mmi_res 'Java'
    assert struct.unpack_from("<I", user_img, 0x88E51CFC - BASE)[0] == 0x88FB4800
    assert struct.unpack_from("<I", user_img, 0x881404AC - BASE)[0] == 9
    assert struct.unpack_from("<I", user_img, 0x88D87D30 - BASE)[0] == 0x6D
    assert decode_bl(user_img, 0x88D4920E) == 0x88EC4A08
    assert user_img[0x88695520 - BASE : 0x88695523 - BASE] == b"jad"
    assert user_img[0x88695530 - BASE : 0x88695533 - BASE] == b"jar"
    assert user_img[0x88D4074C - BASE : 0x88D4074F - BASE] == b"jad"
    assert user_img[0x88D40750 - BASE : 0x88D40753 - BASE] == b"jar"
    assert b"jelatine/midp/Launcher" in user_img
    assert user_img.find(b"MMIGM") != -1 and user_img.find(b"2048") != -1 and user_img.find(b"smsx") != -1
    assert res_img[0x1B5EEC : 0x1B5EF1] == b"Java\x00" and res_img[0x21453C : 0x214541] == b"Java\x00"
    assert ROM1_PAC.exists()

    print(
        f"  PASS: PAC {len(pac):,} B (CRC1=0x{wcrc1:04x}, CRC2=0x{wcrc2:04x}), boot.jar 281-file ZIP valid,\n"
        "        FM Radio 100% OFF (0x88B1E4A0 & 0x88B216AA), Browser OFF, ONLY 0x88ECCB50 hooked in JVM2!"
    )
    return user_img, res_img


class MockMocorEnv:
    """Hardened MOCOR 20A SFS / UserNV / MMINV / MMK / GUILIST / LCD harness."""

    def __init__(self, user_img: bytes, syms: dict[str, int]):
        self.user_img = user_img
        self.syms = syms
        self.uc = make_uc(user_img)
        self.heap_ptr = RAM_BASE + 0x180000
        self.hostile_unaligned_first_alloc = True
        self.files: dict[str, bytes] = {}
        self.open_handles: dict[int, dict] = {}
        self.next_fd = 0x101
        self.user_nv: dict[int, bytes] = {}
        self.mminv: dict[int, bytes] = {}
        self.nv_write_log: list[tuple[int, int, int]] = []  # (nv_id, len, sync)
        self.fb_addr = RAM_BASE + 0x600000
        self.draw_events: list[tuple[str, int, int, str]] = []
        self.calls: list[str] = []
        self.windows: dict[int, int] = {}
        self.pending_msgs: list[tuple[int, int, int, int]] = []
        self.settings_items: list[tuple[str, str]] = [(f"Item{i}", "") for i in range(10)]
        self.settings_cur_idx = 0
        self.expected_jvm_sb = 0
        self.jvm_slot_paths: dict[int, str] = {0: "boot.jar", 1: "E:\\opera.jar", 2: "E:\\opera_renombrado.jar", 3: "E:\\evil.jar"}

        self.stubs: dict[int, callable] = {
            0x880A1D3C: self._sci_alloc,
            0x880A1D4C: self._sci_free,
            0x880A1ABC: self._efs_nv_read,
            0x880A1AC4: self._efs_nv_write,
            0x883566B8: self._efs_nv_del_range,
            0x88B50D98: self._mminv_read,
            0x88B50E7C: self._mminv_write,
            0x882DB63C: self._nv17_write,
            0x885D4402: self._sfs_create,
            0x885D4E1C: self._sfs_close,
            0x885D4E4E: self._sfs_read,
            0x885D4EA6: self._sfs_write_forbidden,
            0x885D5006: self._sfs_get_size,
            0x88364010: self._mmk_create_win,
            0x8836674E: self._mmk_close_win,
            0x88364C9A: self._mmk_is_open_win,
            0x8835F904: self._guilist_get_cur,
            0x8835FA34: self._guilist_get_total,
            0x88FD4AC0: self._settings_append_utf16,
            0x88EF66C8: self._lcd_init,
            0x88EF6734: self._fill_rect,
            0x88EF6ACC: self._draw_text,
            0x88EF6C04: self._invalidate_below_sb,
            0x88EF6580: self._orig_settings_main,
            0x88EC5498: self._orig_jvm_get_wpath,
            0x88ECBC28: self._orig_jvm_launch_slot,
        }

    def _read_wstr(self, addr: int, max_chars: int = 160) -> str:
        if addr == 0:
            return ""
        raw = bytes(self.uc.mem_read(addr, max_chars * 2))
        return raw.decode("utf-16-le", "ignore").split("\x00", 1)[0]

    def _write_wstr(self, addr: int, text: str) -> None:
        self.uc.mem_write(addr, (text + "\x00").encode("utf-16-le"))

    def _sci_alloc(self, mu):
        sz = mu.reg_read(UC_ARM_REG_R0)
        ptr = self.heap_ptr
        if self.hostile_unaligned_first_alloc:
            # Deliberately return odd (+1) pointer to prove jarlock_get_rt() 4-byte-aligns (raw + 3) & ~3!
            self.hostile_unaligned_first_alloc = False
            ptr |= 1
            self.heap_ptr = (ptr + sz + 15) & ~15
        else:
            self.heap_ptr = (self.heap_ptr + sz + 15) & ~15
        mu.mem_write(ptr, b"\x00" * sz)
        return ptr

    def _sci_free(self, mu):
        return 0

    def _efs_nv_read(self, mu):
        nv_id = mu.reg_read(UC_ARM_REG_R0) & 0xFFFF
        ln = mu.reg_read(UC_ARM_REG_R1) & 0xFFFF
        dst = mu.reg_read(UC_ARM_REG_R2)
        assert 0xC350 <= nv_id <= 0xFFFF, f"Out-of-range UserNV read: 0x{nv_id:04x}"
        data = self.user_nv.get(nv_id)
        if data is None or len(data) != ln:
            return 1  # NVERR_NOT_EXIST
        mu.mem_write(dst, data)
        return 0

    def _efs_nv_write(self, mu):
        nv_id = mu.reg_read(UC_ARM_REG_R0) & 0xFFFF
        ln = mu.reg_read(UC_ARM_REG_R1) & 0xFFFF
        src = mu.reg_read(UC_ARM_REG_R2)
        sync = mu.reg_read(UC_ARM_REG_R3)
        assert 0xC350 <= nv_id <= 0xFFFF, f"Out-of-range UserNV write: 0x{nv_id:04x}"
        self.user_nv[nv_id] = bytes(mu.mem_read(src, ln))
        self.nv_write_log.append((nv_id, ln, sync))
        return 0

    def _efs_nv_del_range(self, mu):
        s_id = mu.reg_read(UC_ARM_REG_R0) & 0xFFFF
        e_id = mu.reg_read(UC_ARM_REG_R1) & 0xFFFF
        assert 0xC350 <= s_id <= e_id <= 0xFFFF, f"Invalid DelRange: 0x{s_id:04x}..0x{e_id:04x}"
        for k in list(self.user_nv.keys()):
            if s_id <= k <= e_id:
                del self.user_nv[k]
        self.calls.append(f"NV_DEL_RANGE:0x{s_id:04x}..0x{e_id:04x}")
        return 0

    def _mminv_read(self, mu):
        item_id = mu.reg_read(UC_ARM_REG_R0)
        dst = mu.reg_read(UC_ARM_REG_R1)
        data = self.mminv.get(item_id)
        if data is None:
            return 1
        mu.mem_write(dst, data)
        return 0

    def _mminv_write(self, mu):
        item_id = mu.reg_read(UC_ARM_REG_R0)
        src = mu.reg_read(UC_ARM_REG_R1)
        sz = 200 if item_id == 0x00070008 else 800
        self.mminv[item_id] = bytes(mu.mem_read(src, sz))
        return 0

    def _nv17_write(self, mu):
        src = mu.reg_read(UC_ARM_REG_R0)
        self.mminv[0x00070011] = bytes(mu.mem_read(src, 800))
        self.calls.append("NV17_WRITE")
        return 0

    def _sfs_create(self, mu):
        path = self._read_wstr(mu.reg_read(UC_ARM_REG_R0))
        mode = mu.reg_read(UC_ARM_REG_R1)
        assert not path.upper().startswith("C:\\"), f"FORBIDDEN C:\\ SFS access: {path}"
        assert mode == 0x31, f"Unexpected SFS write mode 0x{mode:x} for {path}"
        if path not in self.files:
            return 0
        fd = self.next_fd
        self.next_fd += 1
        self.open_handles[fd] = {"path": path, "pos": 0, "buf": bytearray(self.files[path])}
        return fd

    def _sfs_close(self, mu):
        self.open_handles.pop(mu.reg_read(UC_ARM_REG_R0), None)
        return 0

    def _sfs_get_size(self, mu):
        st = self.open_handles.get(mu.reg_read(UC_ARM_REG_R0))
        if not st:
            return 1
        mu.mem_write(mu.reg_read(UC_ARM_REG_R1), struct.pack("<I", len(st["buf"])))
        return 0

    def _sfs_read(self, mu):
        st = self.open_handles.get(mu.reg_read(UC_ARM_REG_R0))
        if not st:
            return 1
        dst = mu.reg_read(UC_ARM_REG_R1)
        to_read = mu.reg_read(UC_ARM_REG_R2)
        out_rd = mu.reg_read(UC_ARM_REG_R3)
        chunk = bytes(st["buf"][st["pos"] : st["pos"] + to_read])
        st["pos"] += len(chunk)
        mu.mem_write(dst, chunk)
        if out_rd:
            mu.mem_write(out_rd, struct.pack("<I", len(chunk)))
        return 0

    def _sfs_write_forbidden(self, mu):
        raise AssertionError("FORBIDDEN: jar_lock must persist via UserNV 0xC5C0, never SFS_WriteFile!")

    def _mmk_create_win(self, mu):
        tab_ptr = mu.reg_read(UC_ARM_REG_R0)
        win_proc = win_id = None
        for i in range(0, 12, 2):
            tag, val = struct.unpack_from("<II", mu.mem_read(tab_ptr + i * 4, 8))
            if tag == 0xF001:
                win_proc = val
            elif tag == 0xF002:
                win_id = val
            elif tag == 0xF030:
                break
        assert win_proc and win_id
        self.windows[win_id] = win_proc
        self.calls.append(f"CREATE_WIN:0x{win_id:08x}")
        self.pending_msgs.append((win_proc, win_id, MSG_OPEN_WINDOW, 0))
        return win_id

    def _mmk_close_win(self, mu):
        win_id = mu.reg_read(UC_ARM_REG_R0)
        proc = self.windows.pop(win_id, None)
        self.calls.append(f"CLOSE_WIN:0x{win_id:08x}")
        if proc:
            self.pending_msgs.append((proc, win_id, MSG_CLOSE_WINDOW, 0))
        return 1

    def _mmk_is_open_win(self, mu):
        return 1 if mu.reg_read(UC_ARM_REG_R0) in self.windows else 0

    def _guilist_get_cur(self, mu):
        return self.settings_cur_idx

    def _guilist_get_total(self, mu):
        return len(self.settings_items)

    def _settings_append_utf16(self, mu):
        idx = mu.reg_read(UC_ARM_REG_R1)
        is_replace = mu.reg_read(UC_ARM_REG_R2)
        lbl = self._read_wstr(mu.reg_read(UC_ARM_REG_R3))
        sub_ptr = struct.unpack_from("<I", mu.mem_read(mu.reg_read(UC_ARM_REG_SP), 4))[0]
        sub = self._read_wstr(sub_ptr)
        if is_replace:
            assert idx < len(self.settings_items), f"Replace OOB idx={idx}"
            self.settings_items[idx] = (lbl, sub)
            self.calls.append(f"SETTINGS_REPLACE[{idx}]:{lbl}={sub}")
        else:
            self.settings_items.append((lbl, sub))
            self.calls.append(f"SETTINGS_APPEND:{lbl}={sub}")
        return 1

    def _lcd_init(self, mu):
        mu.mem_write(mu.reg_read(UC_ARM_REG_R0), struct.pack("<IIIIII", 240, 240, 320, 0, self.fb_addr, 0))
        return 1

    def _fill_rect(self, mu):
        x = struct.unpack("<i", struct.pack("<I", mu.reg_read(UC_ARM_REG_R1)))[0]
        y = struct.unpack("<i", struct.pack("<I", mu.reg_read(UC_ARM_REG_R2)))[0]
        h = struct.unpack_from("<i", mu.mem_read(mu.reg_read(UC_ARM_REG_SP), 4))[0]
        assert y >= 18, f"STATUSBAR VIOLATION in fill_rect: y={y} < 18!"
        self.draw_events.append(("fill", x, y, f"h={h}"))
        return 0

    def _draw_text(self, mu):
        wstr_ptr = mu.reg_read(UC_ARM_REG_R1)
        wlen = mu.reg_read(UC_ARM_REG_R2)
        y = struct.unpack_from("<i", mu.mem_read(mu.reg_read(UC_ARM_REG_SP), 4))[0]
        assert y >= 18, f"STATUSBAR VIOLATION in draw_text: y={y} < 18!"
        txt = self._read_wstr(wstr_ptr, max_chars=max(1, min(wlen + 1, 64)))
        self.draw_events.append(("text", 0, y, txt))
        return 0

    def _invalidate_below_sb(self, mu):
        self.draw_events.append(("inv", 0, 18, ""))
        return 0

    def _orig_settings_main(self, mu):
        self.calls.append(f"ORIG_SETTINGS:0x{mu.reg_read(UC_ARM_REG_R1):04x}")
        return 1

    def _orig_jvm_get_wpath(self, mu):
        assert mu.reg_read(UC_ARM_REG_R9) == self.expected_jvm_sb, "r9 clobbered before JVM_GetAppWPath!"
        slot = mu.reg_read(UC_ARM_REG_R0)
        self._write_wstr(mu.reg_read(UC_ARM_REG_R1), self.jvm_slot_paths.get(slot, ""))
        return 0

    def _orig_jvm_launch_slot(self, mu):
        slot = mu.reg_read(UC_ARM_REG_R0)
        param = mu.reg_read(UC_ARM_REG_R1)
        got_r9 = mu.reg_read(UC_ARM_REG_R9)
        assert got_r9 == self.expected_jvm_sb, (
            f"FATAL r9 (sb) CORRUPTION on JVM_LaunchSlot replay! got=0x{got_r9:08x}, expected=0x{self.expected_jvm_sb:08x}"
        )
        self.calls.append(f"ORIG_JVM_LAUNCH_SLOT:{slot}:{param}")
        return 0

    def invoke(self, va: int, r0: int = 0, r1: int = 0, r2: int = 0, r3: int = 0, r9: int = POISON_R9) -> int:
        self.uc.reg_write(UC_ARM_REG_R9, r9)
        ret, _ = call_thumb(self.uc, va, r0=r0, r1=r1, r2=r2, r3=r3, stubs=self.stubs, max_insns=2_000_000)
        got_r9_after = self.uc.reg_read(UC_ARM_REG_R9)
        assert got_r9_after == r9, f"Caller r9 clobbered! before=0x{r9:08x} after=0x{got_r9_after:08x}"
        # Dispatch queued MMK window messages with POISON_R9 (exactly like real MOCOR MMK loop!)
        while self.pending_msgs:
            proc_va, wid, mid, prm = self.pending_msgs.pop(0)
            self.uc.reg_write(UC_ARM_REG_R9, POISON_R9)
            call_thumb(self.uc, proc_va, r0=wid, r1=mid, r2=prm, stubs=self.stubs, max_insns=2_000_000)
            assert self.uc.reg_read(UC_ARM_REG_R9) == POISON_R9, "MMK callback clobbered caller r9!"
        return ret

    def send_win(self, win_id: int, msg_id: int, param: int = 0) -> int:
        return self.invoke(self.windows[win_id], r0=win_id, r1=msg_id, r2=param, r9=POISON_R9)

    def type_pin(self, pin: str) -> None:
        assert WIN_JARLOCK_PIN in self.windows, "PIN window is not open!"
        for ch in pin:
            self.send_win(WIN_JARLOCK_PIN, KEY_MSG_DIGIT[ch])
        self.send_win(WIN_JARLOCK_PIN, MSG_KEYDOWN_OK)


def test_2_hardened_java_pin_and_r9(user_img: bytes, syms: dict[str, int]) -> None:
    print("\n=== 2. Hardened Emulation: UserNV 0xC5C0, Poisoned r9 Replay, Anti-Rename, All 3 Modes ===")
    env = MockMocorEnv(user_img, syms)
    opera_bytes = b"PK\x03\x04OPERA_MINI_FAKE_JAR_PAYLOAD_v4.5_CONTENT" * 64  # > 2048 B -> multi-chunk CRC-32!
    evil_bytes = b"PK\x03\x04MODIFIED_BYPASS_OPERA_JAR_DIFFERENT_CRC!" * 64
    env.files["E:\\opera.jar"] = opera_bytes
    env.files["E:\\opera_renombrado.jar"] = opera_bytes
    env.files["E:\\evil.jar"] = evil_bytes
    assert len(opera_bytes) == len(evil_bytes) and zlib.crc32(opera_bytes) != zlib.crc32(evil_bytes)

    # Setup authentic JVM2 RWPI sb structure in RAM (Applications window 0x00300002 open!)
    env.windows[WIN_ID_JVM_MAIN] = 0x88EC49A5
    real_sb = RAM_BASE + 0x20000
    mod = RAM_BASE + 0x21000
    tbl = RAM_BASE + 0x22000
    env.expected_jvm_sb = real_sb
    env.uc.mem_write(real_sb + 0x1D8, struct.pack("<I", mod))
    env.uc.mem_write(mod + 0x7F0, struct.pack("<I", tbl))
    env.uc.mem_write(tbl + 0 * 0xE8 + 0x1E, b"\x02")  # slot 0 = ROM boot.jar
    env.uc.mem_write(tbl + 1 * 0xE8 + 0x1E, b"\x00")  # slot 1 = E:\opera.jar
    env.uc.mem_write(tbl + 2 * 0xE8 + 0x1E, b"\x00")  # slot 2 = E:\opera_renombrado.jar
    env.uc.mem_write(tbl + 3 * 0xE8 + 0x1E, b"\x00")  # slot 3 = E:\evil.jar

    settings_proc = struct.unpack_from("<I", user_img, 0x88814B18 - BASE)[0] & ~1
    launch_va = decode_bl(user_img, 0x88ECCB50)
    assert settings_proc == syms["jarlock_hook_settings_win"]
    assert launch_va == syms["jarlock_hook_jvm_launch_slot"]

    # Canary guard over live 7x0x26C G3/V09 BSS array at 0x81912714..0x81913808 (old colliding slot was 0x81912880!)
    canary_bss = b"\x5A" * 0x10F4
    env.uc.mem_write(0x81912714, canary_bss)

    # 2a. Open Settings -> appends 'Control JAR' = 'Solo nuevos'
    env.invoke(settings_proc, WIN_ID_SETTINGS_MAIN, MSG_OPEN_WINDOW, 0)
    assert bytes(env.uc.mem_read(0x81912714, len(canary_bss))) == canary_bss, "Live BSS 0x81912714..0x81913808 corrupted!"
    rt_ptr, rt_chk = struct.unpack_from("<II", env.uc.mem_read(JARLOCK_RT_PTR_ADDR, 8))
    assert (rt_ptr & 3) == 0 and 0x80000000 <= rt_ptr < 0x88000000 and rt_chk == (rt_ptr ^ 0xA55A1234), (
        f"Invalid/unaligned rt pointer in 0x{JARLOCK_RT_PTR_ADDR:08x}: ptr=0x{rt_ptr:08x} chk=0x{rt_chk:08x}"
    )
    assert ("Control JAR", "Solo nuevos") in env.settings_items
    env.settings_cur_idx = [lbl for lbl, _ in env.settings_items].index("Control JAR")

    # Click 'Control JAR' -> PIN required, wrong PIN rejected, 1234 opens WIN_JARLOCK_SETTINGS
    env.invoke(settings_proc, WIN_ID_SETTINGS_MAIN, MSG_KEYDOWN_OK, 0)
    assert WIN_JARLOCK_PIN in env.windows and WIN_JARLOCK_SETTINGS not in env.windows
    env.draw_events.clear()
    env.type_pin("9999")
    assert WIN_JARLOCK_PIN in env.windows and any("Clave incorrecta" in t[3] for t in env.draw_events if t[0] == "text")
    env.type_pin("1234")
    assert WIN_JARLOCK_PIN not in env.windows and WIN_JARLOCK_SETTINGS in env.windows
    env.send_win(WIN_JARLOCK_SETTINGS, MSG_KEYDOWN_CANCEL)

    # 2b. ROM boot.jar (slot 0) ALWAYS bypasses PIN
    env.calls.clear()
    env.invoke(launch_va, r0=0, r1=1, r9=real_sb)
    assert env.calls == ["ORIG_JVM_LAUNCH_SLOT:0:1"] and WIN_JARLOCK_PIN not in env.windows

    # 2c. Mode 0 (Solo nuevos): launch E:\opera.jar -> blocks & opens PIN;
    #     PIN callback runs with POISON_R9 = 0xDEADBEEF -> MUST restore real_sb on replay!!
    env.calls.clear()
    env.invoke(launch_va, r0=1, r1=1, r9=real_sb)
    assert env.calls == [f"CREATE_WIN:0x{WIN_JARLOCK_PIN:08x}"]
    env.type_pin("1234")  # runs under POISON_R9 = 0xDEADBEEF!
    assert "ORIG_JVM_LAUNCH_SLOT:1:1" in env.calls, "Replay did not execute!"
    assert JARLOCK_NV_ID in env.user_nv, "Config not persisted to UserNV 0xC5C0!"
    assert WIN_JARLOCK_PIN not in env.windows

    # 2d. Renamed identical file (slot 2) passes silently in Mode 0; modified content (slot 3) BLOCKED!
    env.calls.clear()
    env.invoke(launch_va, r0=2, r1=1, r9=real_sb)
    assert env.calls == ["ORIG_JVM_LAUNCH_SLOT:2:1"] and WIN_JARLOCK_PIN not in env.windows

    env.calls.clear()
    env.invoke(launch_va, r0=3, r1=1, r9=real_sb)
    assert not any(c.startswith("ORIG_JVM_LAUNCH_SLOT") for c in env.calls) and WIN_JARLOCK_PIN in env.windows
    env.send_win(WIN_JARLOCK_PIN, MSG_KEYDOWN_RED)
    assert WIN_JARLOCK_PIN not in env.windows

    # 2e. Open Settings -> switch Mode 0 -> Mode 1 via KEY_RIGHT -> verify MSG_GET_FOCUS refreshes subtitle!
    env.invoke(settings_proc, WIN_ID_SETTINGS_MAIN, MSG_KEYDOWN_OK, 0)
    env.type_pin("1234")
    env.send_win(WIN_JARLOCK_SETTINGS, MSG_KEYDOWN_RIGHT)  # Mode 0 -> Mode 1 ('Siempre pedir')
    env.send_win(WIN_JARLOCK_SETTINGS, MSG_KEYDOWN_CANCEL)
    env.calls.clear()
    env.invoke(settings_proc, WIN_ID_SETTINGS_MAIN, MSG_GET_FOCUS, 0)
    assert env.settings_items[env.settings_cur_idx] == ("Control JAR", "Siempre pedir"), (
        f"Subtitle did not refresh on MSG_GET_FOCUS: {env.settings_items[env.settings_cur_idx]}"
    )

    # 2f. Mode 1 ('Siempre pedir'): whitelisted E:\opera.jar prompts PIN ONCE (zero double prompt!)
    env.calls.clear()
    env.invoke(launch_va, r0=1, r1=2, r9=real_sb)
    assert WIN_JARLOCK_PIN in env.windows and not any(c.startswith("ORIG_") for c in env.calls)
    env.type_pin("1234")  # POISON_R9 -> restores real_sb -> calls ORIG_JVM_LAUNCH_SLOT:1:2 ONCE!
    assert env.calls.count("ORIG_JVM_LAUNCH_SLOT:1:2") == 1 and WIN_JARLOCK_PIN not in env.windows

    # 2g. Switch to Mode 2 ('Bloqueado') + change Admin PIN 1234 -> 4321 -> verify visual feedback!
    env.invoke(settings_proc, WIN_ID_SETTINGS_MAIN, MSG_KEYDOWN_OK, 0)
    env.type_pin("1234")
    env.send_win(WIN_JARLOCK_SETTINGS, MSG_KEYDOWN_OK)    # Mode 1 -> Mode 2
    env.send_win(WIN_JARLOCK_SETTINGS, MSG_KEYDOWN_DOWN)  # Sel 0 -> 1 ('Cambiar clave')
    env.send_win(WIN_JARLOCK_SETTINGS, MSG_KEYDOWN_OK)
    env.type_pin("4321")
    env.type_pin("4321")
    env.draw_events.clear()
    env.send_win(WIN_JARLOCK_SETTINGS, MSG_GET_FOCUS)
    assert any("Clave actualizada" in t[3] for t in env.draw_events if t[0] == "text")
    env.send_win(WIN_JARLOCK_SETTINGS, MSG_KEYDOWN_CANCEL)

    # 2h. Cold reboot (fresh Unicorn preserving ONLY UserNV 0xC5C0 + SD files)
    saved_nv = dict(env.user_nv)
    saved_files = dict(env.files)
    env2 = MockMocorEnv(user_img, syms)
    env2.windows[WIN_ID_JVM_MAIN] = 0x88EC49A5
    env2.user_nv = saved_nv
    env2.files = saved_files
    env2.expected_jvm_sb = real_sb
    env2.uc.mem_write(real_sb + 0x1D8, struct.pack("<I", mod))
    env2.uc.mem_write(mod + 0x7F0, struct.pack("<I", tbl))
    env2.uc.mem_write(tbl + 0 * 0xE8 + 0x1E, b"\x02")
    env2.uc.mem_write(tbl + 1 * 0xE8 + 0x1E, b"\x00")

    # Mode 2 loaded from UserNV 0xC5C0 blocks user JAR, still allows ROM boot.jar!
    env2.calls.clear()
    env2.invoke(launch_va, r0=0, r1=1, r9=real_sb)
    assert env2.calls == ["ORIG_JVM_LAUNCH_SLOT:0:1"]
    env2.calls.clear()
    env2.draw_events.clear()
    env2.invoke(launch_va, r0=1, r1=1, r9=real_sb)
    assert not any(c.startswith("ORIG_") for c in env2.calls)
    assert any("JAR bloqueado" in t[3] for t in env2.draw_events if t[0] == "text")
    env2.send_win(WIN_JARLOCK_PIN, MSG_KEYDOWN_OK)

    # Old PIN 1234 rejected after reboot; new PIN 4321 unlocks Settings; revoke clears whitelist!
    env2.invoke(settings_proc, WIN_ID_SETTINGS_MAIN, MSG_OPEN_WINDOW, 0)
    assert ("Control JAR", "Bloqueado") in env2.settings_items
    env2.settings_cur_idx = [lbl for lbl, _ in env2.settings_items].index("Control JAR")
    env2.invoke(settings_proc, WIN_ID_SETTINGS_MAIN, MSG_KEYDOWN_OK, 0)
    env2.type_pin("1234")
    assert WIN_JARLOCK_PIN in env2.windows and WIN_JARLOCK_SETTINGS not in env2.windows
    env2.type_pin("4321")
    assert WIN_JARLOCK_SETTINGS in env2.windows
    env2.send_win(WIN_JARLOCK_SETTINGS, MSG_KEYDOWN_RIGHT)  # Mode 2 -> Mode 0
    env2.send_win(WIN_JARLOCK_SETTINGS, MSG_KEYDOWN_DOWN)   # 0 -> 1
    env2.send_win(WIN_JARLOCK_SETTINGS, MSG_KEYDOWN_DOWN)   # 1 -> 2 (Revocar)
    env2.draw_events.clear()
    env2.send_win(WIN_JARLOCK_SETTINGS, MSG_KEYDOWN_OK)
    assert any("Autorizaciones revocadas" in t[3] for t in env2.draw_events if t[0] == "text")
    env2.send_win(WIN_JARLOCK_SETTINGS, MSG_KEYDOWN_CANCEL)

    # After revoke, E:\opera.jar requires PIN again in Mode 0
    env2.calls.clear()
    env2.invoke(launch_va, r0=1, r1=1, r9=real_sb)
    assert WIN_JARLOCK_PIN in env2.windows and not any(c.startswith("ORIG_") for c in env2.calls)
    # Defensive check: if Applications window (0x00300002) closed underneath PIN modal, MUST NOT replay into freed sb!
    env2.windows.pop(WIN_ID_JVM_MAIN, None)
    env2.type_pin("4321")
    assert not any(c.startswith("ORIG_JVM_LAUNCH_SLOT") for c in env2.calls), "Replayed into closed JVM window!"

    # 2i. REAL ALT JVM2 JREL relocator (0x88EC344C) + REAL GetAppWPath (0x88EC5498) + REAL VTABLE (0x88FA4800 -> 0x88ED7A52)!
    uc_j = make_uc(user_img)
    uc_j.reg_write(UC_ARM_REG_R0, RAM_BASE + 0x900000)
    uc_j.reg_write(UC_ARM_REG_SP, STACK_TOP)
    uc_j.reg_write(UC_ARM_REG_LR, HALT_ADDR | 1)
    uc_j.emu_start(0x88EC344C | 1, HALT_ADDR, count=500000)
    j_sb = uc_j.reg_read(UC_ARM_REG_R0)
    assert j_sb == RAM_BASE + 0x900010, f"Unexpected JREL sb: 0x{j_sb:08x}"
    j_mod = struct.unpack_from("<I", uc_j.mem_read(j_sb + 0x1D8, 4))[0]
    j_tbl = RAM_BASE + 0x940000
    uc_j.mem_write(j_mod + 0x7F0, struct.pack("<I", j_tbl))
    uc_j.mem_write(j_tbl + 0x1C, struct.pack("<HBB", 0xFFFF, 0, 0))
    uc_j.mem_write(j_tbl + 0x2A, "app.jar\x00".encode("utf-16-le"))
    uc_j.mem_write(j_tbl + 0xE8 + 0x1C, struct.pack("<HBB", 0, 1, 1))
    uc_j.mem_write(j_tbl + 0xE8 + 0x2A, "opera.jar\x00".encode("utf-16-le"))
    uc_j.mem_write(j_tbl + 0xE800 + 0x1C, "sub\x00".encode("utf-16-le"))
    for sl, exp_p in [(0, "D:\\jvm\\app.jar"), (1, "E:\\jvm\\sub\\opera.jar")]:
        ob = RAM_BASE + 0x980000
        uc_j.mem_write(ob, b"\x00" * 320)
        uc_j.reg_write(UC_ARM_REG_R9, j_sb)
        call_thumb(uc_j, 0x88EC5498, r0=sl, r1=ob)
        got_p = bytes(uc_j.mem_read(ob, 128)).decode("utf-16-le", "ignore").split("\x00", 1)[0]
        assert got_p == exp_p, f"REAL JVM_GetAppWPath(slot={sl})={got_p!r} != {exp_p!r}"

    # Execute REAL 0x88FA4800 (Jelatine package-override helper) calling REAL 0x88ED7A52!
    uc_j.mem_write(RAM_BASE + 0x990000, b"run\x00")
    uc_j.mem_write(RAM_BASE + 0x990010, b"()V\x00")
    uc_j.mem_write(RAM_BASE + 0x990020, b"pkg/Sub\x00")
    uc_j.mem_write(RAM_BASE + 0x990030, b"pkg/Base\x00")
    uc_j.mem_write(RAM_BASE + 0x990040, b"other/Base\x00")
    uc_j.mem_write(RAM_BASE + 0x990100, struct.pack("<IIIHH", RAM_BASE + 0x990000, RAM_BASE + 0x990010, 1, 0, 0))
    uc_j.mem_write(RAM_BASE + 0x990120, struct.pack("<IIIHH", RAM_BASE + 0x990000, RAM_BASE + 0x990010, 7, 0, 0))
    for base_ptr, exp_r in [(RAM_BASE + 0x990030, 1), (RAM_BASE + 0x990040, 0)]:
        uc_j.mem_write(RAM_BASE + 0x990200, struct.pack("<IIII", base_ptr, 0, 0, 7))
        uc_j.mem_write(RAM_BASE + 0x990300, struct.pack("<III", RAM_BASE + 0x990020, 0, RAM_BASE + 0x990200))
        uc_j.reg_write(UC_ARM_REG_R11, RAM_BASE + 0x990300)
        got_r, sp_d = call_thumb(uc_j, 0x88FA4800, r0=RAM_BASE + 0x990100, r1=RAM_BASE + 0x990120)
        assert got_r == exp_r and sp_d == 0, f"REAL 0x88FA4800 returned {got_r}, expected {exp_r}"

    # Exhaustive reachability closure: ZERO external branches from all 5 Java blocks may point to missing/zero ALT code!
    alt_blob = pathlib.Path(
        r"C:\V2000\99_NO_FLASHEAR_DESARROLLO\herramientas_analisis\comparativa_roms_2026\extracted\blobs\52cbd7af9e5c__EXEC_USER_IMAGE.bin"
    ).read_bytes()
    j_ranges = [(0x88E2CD00, 0x88E2CD70), (0x88E50800, 0x88E50844), (0x88E68000, 0x88EA2E10),
                (0x88EC0000, 0x88EE3CE0), (0x88FA4800, 0x88FA4880)]
    for rs, re_ in [(0x88E2CD00, 0x88E2CD70), (0x88E50800, 0x88E50838), (0x88EC0000, 0x88EDDBB0), (0x88FA4800, 0x88FA4872)]:
        for off in range(rs - BASE, re_ - BASE - 4, 2):
            hw1, hw2 = struct.unpack_from("<HH", alt_blob, off)
            if (hw1 & 0xF800) == 0xF000 and (hw2 & 0xD000) in (0xD000, 0x9000, 0xC000):
                sbit = (hw1 >> 10) & 1
                i1 = (~(((hw2 >> 13) & 1) ^ sbit)) & 1
                i2 = (~(((hw2 >> 11) & 1) ^ sbit)) & 1
                imm11 = (hw2 & 0x7FF) & (~1 if (hw2 & 0x1000) == 0 else 0xFFFF)
                rel = (sbit << 24) | (i1 << 23) | (i2 << 22) | ((hw1 & 0x3FF) << 12) | (imm11 << 1)
                if sbit:
                    rel -= (1 << 25)
                pc = (BASE + off + 4) & (~3 if (hw2 & 0x1000) == 0 else 0xFFFFFFFF)
                tgt = (pc + rel) & 0xFFFFFFFF
                if BASE <= tgt < BASE + len(alt_blob) - 8 and not any(a <= tgt < b for a, b in j_ranges):
                    o = tgt - BASE
                    if any(alt_blob[o : o + 8]):
                        assert user_img[o : o + 8] == alt_blob[o : o + 8], (
                            f"MISSING ALT CODE! Java 0x{BASE+off:08x} -> 0x{tgt:08x}: alt={alt_blob[o:o+8].hex()} out={user_img[o:o+8].hex()}"
                        )

    assert bytes(env.uc.mem_read(0x81912714, len(canary_bss))) == canary_bss, "Live BSS 0x81912714..0x81913808 corrupted!"

    # 2j. Execute REAL G3 v09_settings_append_utf16 (0x88FD4AC1) & REAL G3 v09_fill_rect (0x88EF6735)
    #     directly from jarlock_hook_settings_win / jarlock_pin_win_proc under strict SCTLR.A = 1!
    env_real = MockMocorEnv(user_img, syms)
    env_real.stubs.pop(0x88FD4AC0)  # Execute REAL G3 v09_settings_append_utf16 machine code!
    env_real.stubs.pop(0x88EF6734)  # Execute REAL G3 v09_fill_rect machine code!
    real_guilist_calls: list[tuple[str, int, str, str]] = []

    def _capture_guilist(kind: str):
        def _fn(mu):
            ctrl_id = mu.reg_read(UC_ARM_REG_R0)
            item_t = mu.reg_read(UC_ARM_REG_R1)
            data_ptr = struct.unpack_from("<I", mu.mem_read(item_t + 8, 4))[0]
            lbl_ptr = struct.unpack_from("<I", mu.mem_read(data_ptr, 4))[0]
            sub_ptr = struct.unpack_from("<I", mu.mem_read(data_ptr + 0x20, 4))[0]
            real_guilist_calls.append((kind, ctrl_id, env_real._read_wstr(lbl_ptr), env_real._read_wstr(sub_ptr)))
            return 1
        return _fn

    env_real.stubs[0x885F1248] = _capture_guilist("APPEND")
    env_real.stubs[0x885F129C] = _capture_guilist("REPLACE")
    env_real.invoke(settings_proc, WIN_ID_SETTINGS_MAIN, MSG_OPEN_WINDOW, 0)
    assert real_guilist_calls == [("APPEND", CTRL_ID_SETTINGS_LST, "Control JAR", "Solo nuevos")], (
        f"REAL v09_settings_append_utf16 mismatch: {real_guilist_calls}"
    )
    env_real.settings_items.append(("Control JAR", "Solo nuevos"))
    env_real.settings_cur_idx = len(env_real.settings_items) - 1
    env_real.invoke(settings_proc, WIN_ID_SETTINGS_MAIN, MSG_KEYDOWN_OK, 0)
    assert WIN_JARLOCK_PIN in env_real.windows, "PIN window failed to open with REAL v09_fill_rect under SCTLR.A=1!"
    # Verify StatusBar pixels y=0..17 in real framebuffer were NEVER touched (all zero!)
    sb_pixels = bytes(env_real.uc.mem_read(env_real.fb_addr, 240 * 18 * 2))
    assert not any(sb_pixels), "REAL v09_fill_rect overwrote native StatusBar y=0..17!"
    body_pixels = bytes(env_real.uc.mem_read(env_real.fb_addr + 240 * 18 * 2, 240 * 40 * 2))
    assert any(body_pixels), "REAL v09_fill_rect did not draw PIN chrome pixels!"

    assert all(y >= 18 for _, _, y, _ in env.draw_events + env2.draw_events)
    print(
        "  PASS: SCTLR.A=1 strict alignment (0 faults!), 0x817DADE0..4 BSS (0x81912714 canary intact),\n"
        "        UserNV 0xC5C0 persistence (0 C:\\ writes), POISON_R9 async replay, REAL v09_settings_append_utf16 + v09_fill_rect,\n"
        "        REAL JVM2 JREL + GetAppWPath + VTABLE 0x88FA4800 (0 missing ALT branches across all 5 blocks), y >= 18 OK!"
    )


def test_3_sms_1500_expansion(user_img: bytes, syms: dict[str, int]) -> None:
    print("\n=== 3. Emulation: 1,500 ME SMS Storage Expansion (All 11 Patched Sites + OrderList Pool) ===")
    env = MockMocorEnv(user_img, syms)

    # Seed protected neighbor UserNV items that MUST NEVER be corrupted or erased!
    protected_nv = {
        0xC448: b"G3_ZMANIM_CFG_KEEP_INTACT_012345",
        0xC453: b"G3_BLACKLIST_PIN_KEEP_INTACT_678",
        0xC4B2: b"G3_SETTINGS_328B" * 20 + b"ABCDEFGH",
        0xC5BC: b"G3_LAST_ITEM_OK!",
        0xC5C0: b"JARLOCK_ADMIN_PIN_PROTECTED_276B" + b"\x5A" * 244,
        0xCB50: b"STOCK_CONTACT_0_KEEP_ME_SAFE_000",
        0xCF48: b"STOCK_CONTACT_LAST_KEEP_ME_SAFE!",
    }
    env.user_nv.update(protected_nv)

    # 3a. GetMaxNvSms (patched Stock entry 0x882DB572) -> MUST return 1500 (0x5DC)
    max_ptr = RAM_BASE + 0x1000
    env.uc.mem_write(max_ptr, b"\x00\x00")
    ok = env.invoke(0x882DB572, r0=max_ptr)
    max_val = struct.unpack_from("<H", env.uc.mem_read(max_ptr, 2))[0]
    assert ok == 1 and max_val == 1500, f"GetMaxNvSms returned ok={ok}, max={max_val}"

    # 3b. WriteNvSms (0x882DB550) & ReadNvSms (0x882DB516) across boundary rec_ids!
    wbuf = RAM_BASE + 0x2000
    rbuf = RAM_BASE + 0x2200
    test_cases = [
        (0,    0xC380, 0, 1),  # is_async=0 -> sync=1
        (1,    0xC381, 1, 0),  # is_async=1 -> sync=0
        (199,  0xC447, 0, 1),
        (200,  0xD000, 1, 0),
        (201,  0xD001, 0, 1),
        (750,  0xD226, 1, 0),
        (1499, 0xD513, 0, 1),
    ]
    for rec_id, exp_nvid, is_async, exp_sync in test_cases:
        payload = bytes([(rec_id + i) & 0xFF for i in range(232)])
        env.uc.mem_write(wbuf, payload)
        env.nv_write_log.clear()
        w_ok = env.invoke(0x882DB550, r0=is_async, r1=rec_id, r2=wbuf)
        assert w_ok == 1, f"WriteNvSms failed for rec_id={rec_id}"
        assert env.nv_write_log == [(exp_nvid, 232, exp_sync)], (
            f"Unexpected NV write for rec_id={rec_id}: {env.nv_write_log}"
        )
        env.uc.mem_write(rbuf, b"\xAA" * 232)
        r_ok = env.invoke(0x882DB516, r0=rec_id, r1=rbuf)
        assert r_ok == 1 and bytes(env.uc.mem_read(rbuf, 232)) == payload, f"ReadNvSms mismatch for rec_id={rec_id}"

    # OOB rec_id 1500 must cleanly return 0 without writing anything
    env.nv_write_log.clear()
    assert env.invoke(0x882DB550, r0=0, r1=1500, r2=wbuf) == 0 and env.nv_write_log == []
    assert env.invoke(0x882DB516, r0=1500, r1=rbuf) == 0

    # 3c. DelAllNvSms(1500) at 0x882DB588 MUST erase 0xC380..0xC447 + 0xD000..0xD513 and NEVER touch protected_nv!
    env.calls.clear()
    d_ok = env.invoke(0x882DB588, r0=1500)
    assert d_ok == 1
    assert env.calls == ["NV_DEL_RANGE:0xc380..0xc447", "NV_DEL_RANGE:0xd000..0xd513"], f"Bad erase ranges: {env.calls}"
    for _, exp_nvid, _, _ in test_cases:
        assert exp_nvid not in env.user_nv, f"SMS NV 0x{exp_nvid:04x} was not erased!"
    for k, v in protected_nv.items():
        assert env.user_nv.get(k) == v, f"PROTECTED NV 0x{k:04x} CORRUPTED BY DelAllNvSms!!"

    # 3d. NV[8] packed 1-bit lock flags: NV8_Set (0x882DB5EE) & NV8_Get (0x882DB5C4)
    lock_ids = [0, 1, 7, 8, 199, 200, 777, 1499]
    for rid in lock_ids:
        assert env.invoke(0x882DB5C4, r0=rid) == 0
        env.invoke(0x882DB5EE, r0=rid, r1=1)
        assert env.invoke(0x882DB5C4, r0=rid) == 1
    # Verify adjacent bits were NOT corrupted
    for adj in [2, 6, 9, 198, 201, 776, 778, 1498]:
        assert env.invoke(0x882DB5C4, r0=adj) == 0, f"NV8 cross-talk at adj={adj}!"
    env.invoke(0x882DB5EE, r0=1499, r1=0)
    assert env.invoke(0x882DB5C4, r0=1499) == 0 and env.invoke(0x882DB5C4, r0=199) == 1
    assert env.invoke(0x882DB5C4, r0=1500) == 0  # OOB safe

    # 3e. Emulate REAL patched V09 NV8_LockList (0x880ADA5C) with linked list including rec_id=1499!
    # Node layout: [node+0x08]=rec_id, [node+0x0C]=flags (bit 15=selected 0x8000, bits 0..1=storage 1=ME, bits 9..11=type 0=SMS),
    # [node+0x60]=next_outer, [node+0x70]=next_concat!
    env.mminv[0x00070008] = b"\x00" * 200
    n0 = RAM_BASE + 0x30000
    n1 = RAM_BASE + 0x30100
    n2 = RAM_BASE + 0x30200
    for addr, rid, next_concat in [(n0, 0, n1), (n1, 199, n2), (n2, 1499, 0)]:
        env.uc.mem_write(addr, b"\x00" * 0x80)
        env.uc.mem_write(addr + 0x08, struct.pack("<I", rid))
        env.uc.mem_write(addr + 0x0C, struct.pack("<I", 0x00008001))  # selected | storage=ME | type=0
        env.uc.mem_write(addr + 0x70, struct.pack("<I", next_concat))
    # Stub SCI_MEMSET_ZERO (0x880A1D84) used by V09 NV8_LockList prologue
    env.stubs[0x880A1D84] = lambda mu: (mu.mem_write(mu.reg_read(UC_ARM_REG_R0), b"\x00" * mu.reg_read(UC_ARM_REG_R1)) or 0)
    res_ll = env.invoke(0x880ADA5C, r0=n0, r1=1)
    assert res_ll == 1, f"NV8_LockList returned {res_ll}"
    for rid in (0, 199, 1499):
        assert env.invoke(0x882DB5C4, r0=rid) == 1, f"NV8_LockList failed to set bit for rec_id={rid}!"
    assert env.invoke(0x882DB5C4, r0=200) == 0

    # 3f. NV[17] boot migration in MMISMS_NV17_Read (0x882DB654) + ALL 5 patched access sites!
    nv17_ram = 0x81ACD98C
    legacy = bytearray(800)
    struct.pack_into("<I", legacy, 0 * 4, 1)    # rec 0 -> folder 1
    struct.pack_into("<I", legacy, 5 * 4, 3)    # rec 5 -> folder 3
    struct.pack_into("<I", legacy, 199 * 4, 2)  # rec 199 -> folder 2
    env.mminv[0x00070011] = bytes(legacy)
    env.uc.mem_write(nv17_ram, bytes(legacy))
    env.calls.clear()

    def run_boot_read(start_va: int, stop_va: int, rec_reg: int, rec_id: int) -> int:
        env.uc.reg_write(rec_reg, rec_id)
        env.uc.reg_write(UC_ARM_REG_SP, STACK_TOP - 0x200)
        env.uc.mem_write((STACK_TOP - 0x200) + 0x14C, struct.pack("<I", 0))
        def cb(mu, addr, _sz, _):
            a = addr & ~1
            if a == stop_va:
                mu.emu_stop()
            elif a in env.stubs:
                ret = env.stubs[a](mu)
                if ret is not None:
                    mu.reg_write(UC_ARM_REG_R0, ret)
                mu.reg_write(UC_ARM_REG_PC, mu.reg_read(UC_ARM_REG_LR) | 1)
        h = env.uc.hook_add(UC_HOOK_CODE, cb)
        try:
            env.uc.emu_start(start_va | 1, HALT_ADDR, count=50000)
        finally:
            env.uc.hook_del(h)
        if start_va == 0x885D05CE:
            word = env.uc.reg_read(UC_ARM_REG_R0)
        else:
            word = struct.unpack_from("<I", env.uc.mem_read((STACK_TOP - 0x200) + 0x14C, 4))[0]
        return (word >> 18) & 7

    def run_delete_folder_check(rec_id: int) -> int:
        # 5th NV17 site: 0x880BF0E8..0x880BF0F4 (r5=rec_id, r4/r6/r7/r8 callee-saved, result -> r0)
        env.uc.reg_write(UC_ARM_REG_R4, 0x11111111)
        env.uc.reg_write(UC_ARM_REG_R5, rec_id)
        env.uc.reg_write(UC_ARM_REG_R6, 0x22222222)
        env.uc.reg_write(UC_ARM_REG_R7, 0x81ACBD44)
        env.uc.reg_write(UC_ARM_REG_R8, 0x33333333)
        env.uc.reg_write(UC_ARM_REG_SP, STACK_TOP - 0x200)
        def cb(mu, addr, _sz, _):
            if (addr & ~1) == 0x880BF0F4:
                mu.emu_stop()
        h = env.uc.hook_add(UC_HOOK_CODE, cb)
        try:
            env.uc.emu_start(0x880BF0E8 | 1, HALT_ADDR, count=50000)
        finally:
            env.uc.hook_del(h)
        assert env.uc.reg_read(UC_ARM_REG_R4) == 0x11111111
        assert env.uc.reg_read(UC_ARM_REG_R5) == rec_id
        assert env.uc.reg_read(UC_ARM_REG_R6) == 0x22222222
        assert env.uc.reg_read(UC_ARM_REG_R7) == 0x81ACBD44
        assert env.uc.reg_read(UC_ARM_REG_R8) == 0x33333333
        return env.uc.reg_read(UC_ARM_REG_R0)

    # Pre-migration fallback: BootRead1 reads legacy uint32 cleanly with ZERO NV17_WRITE on deep stack!
    assert run_boot_read(0x885D05CE, 0x885D04A0, UC_ARM_REG_R7, 0) == 1
    assert run_boot_read(0x885D05CE, 0x885D04A0, UC_ARM_REG_R7, 5) == 3
    assert run_boot_read(0x885D05CE, 0x885D04A0, UC_ARM_REG_R7, 199) == 2
    assert "NV17_WRITE" not in env.calls, "BootRead1 must NEVER call NV17_WRITE inside deep stack!"

    # Boot migration via MMISMS_NV17_Read (0x882DB654) -> migrates ONCE cleanly + stamps '15NV'
    env.uc.mem_write(nv17_ram, b"\x00" * 800)
    env.invoke(0x882DB654, r0=nv17_ram)
    assert env.calls == ["NV17_WRITE"], f"Expected 1 NV17_WRITE on migration, got {env.calls}"
    assert struct.unpack_from("<I", env.uc.mem_read(nv17_ram + 796, 4))[0] == 0x564E3531
    # Subsequent boot MMISMS_NV17_Read MUST be idempotent (0 NV17_WRITE)!
    env.calls.clear()
    env.invoke(0x882DB654, r0=nv17_ram)
    assert env.calls == [], f"Idempotent 2nd MMISMS_NV17_Read should not write NV, got {env.calls}"
    # Blank NV17 on fresh boot initializes zeroed nibble table + '15NV'
    saved_nv17 = env.mminv.pop(0x00070011)
    tmp_buf = RAM_BASE + 0x32000
    env.uc.mem_write(tmp_buf, b"\xFF" * 800)
    env.invoke(0x882DB654, r0=tmp_buf)
    assert env.calls == ["NV17_WRITE"]
    assert bytes(env.uc.mem_read(tmp_buf, 796)) == b"\x00" * 796
    assert struct.unpack_from("<I", env.uc.mem_read(tmp_buf + 796, 4))[0] == 0x564E3531
    env.mminv[0x00070011] = saved_nv17
    env.uc.mem_write(nv17_ram, saved_nv17)

    # Set folders via patched 0x885EF254 (MMISMS_SetNvFolderType) for rec 200 & 1499
    env.calls.clear()
    env.invoke(0x885EF254, r0=200, r1=5)
    env.invoke(0x885EF254, r0=1499, r1=6)
    assert env.calls.count("NV17_WRITE") == 2

    # Run REAL patched Inline NV17 RAM Write (0x880AE836 .. 0x880AE84C) for rec_id = 777, folder = 4!
    node_f = RAM_BASE + 0x31000
    env.uc.mem_write(node_f + 0x08, struct.pack("<I", 777))
    env.uc.mem_write(node_f + 0x0C, struct.pack("<I", 4 << 18))
    env.uc.reg_write(UC_ARM_REG_R4, node_f)
    env.uc.reg_write(UC_ARM_REG_SP, STACK_TOP - 0x100)
    def cb_inline(mu, addr, _sz, _):
        if (addr & ~1) == 0x880AE84C:
            mu.emu_stop()
    h = env.uc.hook_add(UC_HOOK_CODE, cb_inline)
    try:
        env.uc.emu_start(0x880AE836 | 1, HALT_ADDR, count=50000)
    finally:
        env.uc.hook_del(h)

    # Verify ALL 8 cases via BootRead1 (0x885D05CE), BootRead2 (0x885D09C2), AND DeleteFolder (0x880BF0E8)!
    env.calls.clear()
    for rid, exp_f in [(0, 1), (5, 3), (199, 2), (200, 5), (777, 4), (1499, 6), (1, 0), (1498, 0)]:
        assert run_boot_read(0x885D05CE, 0x885D04A0, UC_ARM_REG_R7, rid) == exp_f, f"BootRead1 mismatch rec={rid}"
        assert run_boot_read(0x885D09C2, 0x885D09D8, UC_ARM_REG_R6, rid) == exp_f, f"BootRead2 mismatch rec={rid}"
        assert run_delete_folder_check(rid) == exp_f, f"DeleteFolder (0x880BF0E8) mismatch rec={rid}"
    assert env.calls == [], f"Read paths must NEVER write NV: {env.calls}"

    # 3g. Emulate REAL V09 OrderList pool allocator (0x880AC67A) for 1,760 nodes (1500 ME + 200 SIM + 60)!
    # MUST allocate from Dynamic App Heap (0x44444444), NEVER 918KB Static Byte Heap (0x22222222)!
    alloc_calls = []
    def stub_alloc_base(mu):
        sz = mu.reg_read(UC_ARM_REG_R0)
        pool_id = mu.reg_read(UC_ARM_REG_R1)
        alloc_calls.append((sz, pool_id))
        ptr = env.heap_ptr
        env.heap_ptr = (env.heap_ptr + sz + 15) & ~15
        mu.mem_write(ptr, b"\x00" * sz)
        return ptr
    env.stubs[0x880A1CA4] = stub_alloc_base
    env.uc.mem_write(0x81ACBD28, b"\x00" * 16)
    ok_pool = env.invoke(0x880AC67A, r0=1760)
    assert ok_pool == 1 and alloc_calls == [(1760 * 120, 0x44444444)], (
        f"OrderList alloc failed or wrong heap pool! ok={ok_pool}, calls={[(s, hex(p)) for s, p in alloc_calls]}"
    )

    # 3h. REAL KERNEL + PATCHED USERIMG END-TO-END BOOT EMULATION (MNSMS Init + SCI_ALLOC_BASE)!
    with zipfile.ZipFile(ZIP_PATH) as zf:
        base_pac = zf.read(G3_FULL_PAC_IN_ZIP)
    _, base_entries = parse_pac(base_pac)
    k_img = next(p for fn, _, p in base_entries if fn == "EXEC_KERNEL_IMAGE.bin")
    BASE_K = 0x80A05E00

    mu = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    mu.mem_map(0x80A00000, 0x00D00000)  # Real Kernel ROM
    mu.mem_write(BASE_K, k_img)
    mu.mem_map(0x81700000, 0x00500000)  # Kernel + User RW RAM (0x81700000..0x81C00000)
    mu.mem_map(BASE, 0x01000000)        # Real Patched UserImg ROM
    mu.mem_write(BASE, user_img)
    mu.mem_map(0x82000000, 0x00100000)  # Emulated Stack + Dynamic App Heap arena
    stop_k = 0x82000000

    # Decompress real Kernel .data (0x81700000..0x8175B7B8) via Kernel's pre-MMU scatter decompressor
    mu.reg_write(UC_ARM_REG_SP, 0x82018000)
    mu.reg_write(UC_ARM_REG_R0, 0x815DAB7C)
    mu.reg_write(UC_ARM_REG_R1, 0x81700000)
    mu.reg_write(UC_ARM_REG_R2, 0x0005B7B8)
    mu.reg_write(UC_ARM_REG_LR, stop_k | 1)
    mu.emu_start(0x814A1425, stop_k, count=5_000_000)
    static_heap_sz = struct.unpack_from("<I", mu.mem_read(0x8170003C + 8, 4))[0]
    assert static_heap_sz == 940_032, f"Expected 918KB Static Byte Heap, got {static_heap_sz}"
    # Now enable strict SCTLR.A = 1 alignment trapping (matching Kernel MMU_Init at 0x81AC68A0/0x81AC6910!)
    k_align_faults = attach_sctlr_a_hook(mu)

    # 3h-1: Run REAL Kernel MNSMS boot init (K:0x80DF5C78) calling REAL patched SMS1500 callbacks!
    mu.mem_write(0x8170F090 + 0x08, struct.pack("<III", 0x882DB517, 0x882DB551, 0x882DB573))
    mu.mem_write(0x819699D8 + 8, b"\x01")
    mu.mem_write(0x81705FF4, struct.pack("<III", 1, 0, 0x82001000))
    k_reads: list[tuple[int, int]] = []
    tx_allocs: list[tuple[int, int]] = []
    dyn_arena = [0x82040000]
    assert_hit = []

    def k_hook(uc_k, addr, _sz, _):
        a = addr & ~1
        if a == 0x810E52B2:  # Kernel SCI_ASSERT -> MUST NEVER FIRE!
            assert_hit.append(uc_k.reg_read(UC_ARM_REG_LR))
            uc_k.emu_stop()
        elif a == 0x810E0A7E:  # SCI_InThreadContext -> 1
            uc_k.reg_write(UC_ARM_REG_R0, 1)
            uc_k.reg_write(UC_ARM_REG_PC, uc_k.reg_read(UC_ARM_REG_LR))
        elif a in (0x810E20B2, 0x810E217A, 0x80A41108):  # Mutex / OS lock -> 0
            uc_k.reg_write(UC_ARM_REG_R0, 0)
            uc_k.reg_write(UC_ARM_REG_PC, uc_k.reg_read(UC_ARM_REG_LR))
        elif a == 0x810E2B68:  # SCI_TraceLow -> skip
            uc_k.reg_write(UC_ARM_REG_PC, uc_k.reg_read(UC_ARM_REG_LR))
        elif a == 0x80A4084E:  # Low-level UserNV read(nv_id, len, buf)
            nv_id = uc_k.reg_read(UC_ARM_REG_R0) & 0xFFFF
            ln = uc_k.reg_read(UC_ARM_REG_R1) & 0xFFFF
            dst = uc_k.reg_read(UC_ARM_REG_R2)
            k_reads.append((nv_id, ln))
            if nv_id in (0xC380, 0xC381, 0xD000):
                rec = bytearray(ln)
                rec[4] = 1
                uc_k.mem_write(dst, bytes(rec))
                uc_k.reg_write(UC_ARM_REG_R0, 0)
            else:
                uc_k.reg_write(UC_ARM_REG_R0, 2)
            uc_k.reg_write(UC_ARM_REG_PC, uc_k.reg_read(UC_ARM_REG_LR))
        elif a == 0x80A08794:  # Real Kernel tx_byte_allocate(pool, &ptr, size, wait_opt)
            pool_ptr = uc_k.reg_read(UC_ARM_REG_R0)
            out_ptr_addr = uc_k.reg_read(UC_ARM_REG_R1)
            req_sz = uc_k.reg_read(UC_ARM_REG_R2)
            tx_allocs.append((pool_ptr, req_sz))
            assert pool_ptr == 0x8175D308, (
                f"BOOTLOOP REGRESSION! tx_byte_allocate hit pool 0x{pool_ptr:08x} instead of Dynamic App Heap 0x8175D308!"
            )
            p = dyn_arena[0]
            dyn_arena[0] = (p + req_sz + 15) & ~15
            uc_k.mem_write(out_ptr_addr, struct.pack("<I", p))
            uc_k.reg_write(UC_ARM_REG_R0, 0)  # TX_SUCCESS
            uc_k.reg_write(UC_ARM_REG_PC, uc_k.reg_read(UC_ARM_REG_LR))

    hk = mu.hook_add(UC_HOOK_CODE, k_hook)
    try:
        mu.reg_write(UC_ARM_REG_SP, 0x82018000)
        mu.reg_write(UC_ARM_REG_LR, stop_k | 1)
        mu.emu_start(0x80DF5C79, stop_k, count=5_000_000)
        assert not assert_hit, f"Kernel SCI_ASSERT hit during MNSMS boot init! LR={[hex(x) for x in assert_hit]}"
        assert (mu.reg_read(UC_ARM_REG_PC) & ~1) == stop_k
        max_stored = struct.unpack_from("<H", mu.mem_read(0x81967C88 + 0x5DC, 2))[0]
        free_cnt = struct.unpack_from("<I", mu.mem_read(0x819699D8 + 4, 4))[0]
        assert max_stored == 1500 and free_cnt == 1497 and len(k_reads) == 1500
        assert k_reads[0] == (0xC380, 232) and k_reads[199] == (0xC447, 232)
        assert k_reads[200] == (0xD000, 232) and k_reads[1499] == (0xD513, 232)

        # 3h-2: Run REAL patched MMISMS_CreateOrderList(1760) -> REAL ARM veneer 0x880A1CA4 -> REAL Kernel SCI_ALLOC_BASE!
        # Initialize Kernel alloc-tracking circular doubly-linked list head at 0x817D81C8 (normally set by SCI_InitHeap)
        mu.mem_write(0x817D81C8, struct.pack("<II", 0x817D81C8, 0x817D81C8))
        mu.mem_write(0x81ACBD28, b"\x00" * 16)
        mu.reg_write(UC_ARM_REG_R0, 1760)
        mu.reg_write(UC_ARM_REG_SP, 0x82018000)
        mu.reg_write(UC_ARM_REG_LR, stop_k | 1)
        mu.emu_start(0x880AC67B, stop_k, count=5_000_000)
        assert not assert_hit, f"Kernel SCI_ASSERT hit during MMISMS_CreateOrderList! LR={[hex(x) for x in assert_hit]}"
        assert (mu.reg_read(UC_ARM_REG_PC) & ~1) == stop_k and mu.reg_read(UC_ARM_REG_R0) == 1
        assert tx_allocs == [(0x8175D308, 1760 * 120 + 6 + 32)], f"Unexpected tx_byte_allocate calls: {tx_allocs}"
        # Verify OrderList pool header populated and all 1,760 nodes cleanly linked in RAM!
        pool_cnt, pool_base, pool_head = struct.unpack_from("<III", mu.mem_read(0x81ACBD28, 12))
        assert pool_cnt == 1760 and pool_base == pool_head and pool_base >= 0x82040000
        # Walk all 1,760 chained 120-byte nodes to confirm zero corruption and NULL terminator on node 1759
        cur = pool_head
        for idx in range(1759):
            nxt = struct.unpack_from("<I", mu.mem_read(cur, 4))[0]
            assert nxt == cur + 120, f"OrderList chain broken at node {idx}: 0x{nxt:08x} != 0x{cur+120:08x}"
            cur = nxt
        assert struct.unpack_from("<I", mu.mem_read(cur, 4))[0] == 0, "OrderList tail not NULL-terminated!"
        assert not k_align_faults, f"Kernel/SMS1500 alignment faults: {k_align_faults[:5]}"

        # 3h-3: Also run REAL jarlock_hook_settings_win(MSG_OPEN_WINDOW) -> REAL Kernel SCI_ALLOC_APP + EFS_NvitemRead!
        #       Proves jarlock_get_rt() runs cleanly on REAL Kernel heap + UserNV + 0x817DADE0 under SCTLR.A=1!
        mu.mem_write(JARLOCK_RT_PTR_ADDR, b"\x00" * 8)
        mu.reg_write(UC_ARM_REG_R0, WIN_ID_SETTINGS_MAIN)
        mu.reg_write(UC_ARM_REG_R1, MSG_CLOSE_WINDOW)  # calls jarlock_get_rt() then tail-calls orig_Settings_MainWinProc
        mu.reg_write(UC_ARM_REG_R2, 0)
        mu.reg_write(UC_ARM_REG_SP, 0x82018000)
        mu.reg_write(UC_ARM_REG_LR, stop_k | 1)
        # Stop right at orig_Settings_MainWinProc (0x88EF6580)
        mu.emu_start(syms["jarlock_hook_settings_win"] | 1, 0x88EF6580, count=200_000)
        assert not assert_hit, f"Kernel SCI_ASSERT hit during jarlock_get_rt! LR={[hex(x) for x in assert_hit]}"
        assert not k_align_faults, f"Alignment fault during REAL Kernel jarlock_get_rt: {k_align_faults[:5]}"
        assert (mu.reg_read(UC_ARM_REG_PC) & ~1) == 0x88EF6580
        k_rt_ptr, k_rt_chk = struct.unpack_from("<II", mu.mem_read(JARLOCK_RT_PTR_ADDR, 8))
        assert (k_rt_ptr & 3) == 0 and k_rt_ptr >= 0x82040000 and k_rt_chk == (k_rt_ptr ^ 0xA55A1234)
    finally:
        mu.hook_del(hk)

    print(
        "  PASS: GetMaxNvSms==1500, UserNV split 0xC380..0xC447 & 0xD000..0xD513, DelAll preserves G3/JarLock/PB,\n"
        "        NV8 (incl. NV8_LockList) & NV17 (boot migration in 0x882DB654 + ALL 5 sites, 0 B leaf stack),\n"
        "        REAL KERNEL MNSMS Boot Init (1,500 reads) + REAL Kernel SCI_ALLOC_BASE -> Dynamic App Heap (0x8175D308) ALL PASSED!"
    )


def test_4_menus_langs_and_apns(user_img: bytes, res_img: bytes) -> None:
    print("\n=== 4. Emulation: G8K1 Menus (Java 0x6d KEPT, Internet HIDDEN) + 32 Languages + MCC 722 APNs ===")
    alloc_fn = struct.unpack_from("<I", user_img, 0x88E51D08 - BASE)[0] & ~1
    printf_fn = struct.unpack_from("<I", user_img, 0x88E51D0C - BASE)[0] & ~1
    free_or_other = struct.unpack_from("<I", user_img, ((0x88E51BEC + 4) & ~3) + 0x11C - BASE)[0] & ~1

    def run_g8k1_filter(tbl_grp: int, slot_offset: int, expect_rebuilt: bool = True) -> list[int]:
        uc_t = make_uc(user_img)
        heap_ptr = [RAM_BASE + 0x30000]

        def stub_alloc(mu):
            sz = mu.reg_read(UC_ARM_REG_R0)
            ptr = heap_ptr[0]
            heap_ptr[0] = (heap_ptr[0] + sz + 15) & ~15
            mu.mem_write(ptr, b"\x00" * sz)
            return ptr

        out_mask_ptr = RAM_BASE + 0x1000
        ok, _ = call_thumb(uc_t, 0x88E516F6, r0=out_mask_ptr, stubs={0x880A1D3C: stub_alloc})
        assert ok == 1
        sp = STACK_TOP - 0x20
        uc_t.reg_write(UC_ARM_REG_SP, sp)
        uc_t.mem_write(sp + 0, struct.pack("<II", RAM_BASE + 0x10000, 0x00000002))
        uc_t.reg_write(UC_ARM_REG_R4, 0)
        uc_t.reg_write(UC_ARM_REG_R5, tbl_grp)
        uc_t.reg_write(UC_ARM_REG_R6, slot_offset)
        uc_t.reg_write(UC_ARM_REG_R7, 0)

        def cb(mu, addr, _sz, _):
            a = addr & ~1
            if a in (alloc_fn, printf_fn, free_or_other):
                if a == alloc_fn:
                    mu.reg_write(UC_ARM_REG_R0, stub_alloc(mu))
                mu.reg_write(UC_ARM_REG_PC, mu.reg_read(UC_ARM_REG_LR) | 1)
            elif a in (0x88E51B3C, 0x88E51B3E, 0x88E51CFA):
                mu.emu_stop()

        h = uc_t.hook_add(UC_HOOK_CODE, cb)
        try:
            uc_t.emu_start(0x88E51B80 | 1, HALT_ADDR, count=30000)
        finally:
            uc_t.hook_del(h)

        if expect_rebuilt:
            new_grp = struct.unpack_from("<I", uc_t.mem_read(RAM_BASE + 0x10114 + slot_offset * 8, 4))[0]
            assert new_grp != 0 and new_grp != tbl_grp
        else:
            new_grp = uc_t.reg_read(UC_ARM_REG_R4)
            assert new_grp == tbl_grp
        new_items_ptr = struct.unpack_from("<I", uc_t.mem_read(new_grp, 4))[0]
        new_cnt = struct.unpack_from("<H", uc_t.mem_read(new_grp + 0x18, 2))[0]
        return [struct.unpack_from("<I", uc_t.mem_read(new_items_ptr + i * 40, 4))[0] for i in range(new_cnt)]

    for grp in (0x881449FC, 0x88144A18):
        ids = run_g8k1_filter(grp, 0, expect_rebuilt=True)
        assert 0x000C00C9 not in ids
        assert ids == [0x000C00C6, 0x000C00C7, 0x000C00C8, 0x000C00CA, 0x000C00CB, 0x000C00CC]

    tools_ids = run_g8k1_filter(0x88140494, 0, expect_rebuilt=False)
    assert len(tools_ids) == 9 and tools_ids[8] == 0x6D

    # Languages + APNs
    with zipfile.ZipFile(ZIP_PATH) as zf:
        base_pac = zf.read(G3_FULL_PAC_IN_ZIP)
    _, base_entries = parse_pac(base_pac)
    nv_bin = next(p for fn, _s, p in base_entries if "nvitem" in fn.lower())
    nv_195 = None
    npos = 4
    while npos + 4 <= len(nv_bin):
        nid, nlen = struct.unpack_from("<HH", nv_bin, npos)
        if nid == 0xFFFF or nlen == 0:
            break
        if nid == 0x0195:
            nv_195 = nv_bin[npos + 4 : npos + 4 + nlen]
            break
        npos += 4 + ((nlen + 3) & ~3)
    assert nv_195 is not None

    uc_c = make_uc(user_img)
    real_valid = [
        lid for lid in range(0x53)
        if call_thumb(
            uc_c, 0x880B23F0, r0=lid,
            stubs={
                0x880B43D4: lambda mu: (mu.mem_write(mu.reg_read(UC_ARM_REG_R0), nv_195[:0x70]) or 0),
                0x880A1D84: lambda mu: (mu.mem_write(mu.reg_read(UC_ARM_REG_R0), b"\x00" * mu.reg_read(UC_ARM_REG_R1)) or 0),
                0x880A1D44: lambda mu: 0,
            },
        )[0] != 0
    ]
    assert len(real_valid) == 32 and 0x0C in real_valid

    by_mnc: dict[int, list[dict]] = {}
    p = 0x349000
    while p < 0x34B000:
        idx = res_img.find(b"\x05\x00\xd2\x02", p, 0x34B000)
        if idx == -1:
            break
        _, _, mnc, port, _, typ, _, _ = struct.unpack_from("<8H", res_img, idx)
        cur = idx + 16
        flds = []
        for fi in range(8):
            ln = struct.unpack_from("<H", res_img, cur)[0]
            txt = res_img[cur + 2 : cur + 2 + ln].decode("utf-16-le" if fi == 0 else "ascii", "ignore").rstrip("\x00")
            flds.append(txt)
            cur += 2 + ln
        by_mnc.setdefault(mnc, []).append({"mnc": mnc, "port": port, "typ": typ, "name": flds[0], "proxy": flds[1], "apn": flds[6]})
        p = idx + 16

    for mnc in (7, 10, 70, 310, 320, 330, 34, 341):
        ims = [r for r in by_mnc.get(mnc, []) if r["typ"] == 0x0503 and r["apn"] == "ims" and r["proxy"] == "" and r["port"] == 0]
        mms = [r for r in by_mnc.get(mnc, []) if r["typ"] in (0x0100, 0x0103)]
        assert len(ims) >= 1 and len(mms) >= 1
    for recs in by_mnc.values():
        for r in recs:
            assert r["proxy"] not in ("172.16.0.20", "200.5.68.10")
    assert [r for r in by_mnc[341] if r["typ"] == 0x0103][0]["apn"] == "mms"
    print(f"  PASS: Tools 0x6d visible, Internet hidden, 32 V09 languages (0x0c default), MCC 722 IMS/MMS/Net APNs OK!")


def main() -> None:
    syms = load_elf_syms()
    user_img, res_img = test_1_pac_and_g3_ar_base(syms)
    test_2_hardened_java_pin_and_r9(user_img, syms)
    test_3_sms_1500_expansion(user_img, syms)
    test_4_menus_langs_and_apns(user_img, res_img)
    print("\nALL HARDENED ROM #2 (JAVA + ADMIN PIN + 1500 SMS) VERIFICATION & EMULATION TESTS PASSED!")


if __name__ == "__main__":
    main()
