"""Verification harness for custom UNIWA V2000 G3 Argentina Spanish ROM.

Runs:
1. PAC container & SHA-256 integrity audit (wCRC1/wCRC2 + untouched partitions)
2. ARM Cortex-A7 Unicorn emulation tests for every binary patch:
   - G8K1 bitmask == 0x0002 (FM Radio OFF, SMS/Games/Camera/BT/Image ON)
   - FM_OpenMainWin & FM_OpenWin2 return 0 cleanly
   - All 8 Browser entrypoints / WinProcs return 0 in 2 instructions with clean SP
   - G8K1 menu filter 0x88e51b80 hides Shortcut 'Internet' (0x000c00c9) from both tables while keeping SMS
   - V1..V3 VoLTE Argentina (whitelist off, default ON, factory reset ON)
   - Spanish (0x0c) default/fallback/reset + MMISET_SetLanguageType allows non-English/Hebrew languages
   - Full V09 language-list restorations verified against G3 restrictions
3. MMIRes MCC 722 APN structural verification (IMS + Net + MMS preserved, WAP proxies cleared)
4. Regression checks: Jelatine stripped, Games (MMIGM) & Threaded SMS & G3 tools preserved.
"""

from __future__ import annotations

import hashlib
import pathlib
import struct
import zipfile

from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB
from unicorn.arm_const import (
    UC_ARM_REG_R0,
    UC_ARM_REG_R1,
    UC_ARM_REG_R2,
    UC_ARM_REG_R3,
    UC_ARM_REG_R4,
    UC_ARM_REG_R5,
    UC_ARM_REG_R6,
    UC_ARM_REG_R7,
    UC_ARM_REG_SP,
    UC_ARM_REG_LR,
    UC_ARM_REG_PC,
)

ROOT = pathlib.Path(__file__).resolve().parent
OUT_PAC = ROOT / "out" / "UNIWA_V2000_G3_AR_ES.pac"
OUT_USER = ROOT / "out" / "EXEC_USER_IMAGE_G3_AR.bin"
OUT_RES = ROOT / "out" / "mmi_res_240X320_G3_AR.bin"

ZIP_PATH = pathlib.Path(r"C:\Users\israe\Downloads\UNIWA-20261211T062001Z-1-001.zip")
G3_FULL_PAC_IN_ZIP = "UNIWA/גרסה שלישית/3_ציבורית_מלאה_בלי_בחירה.pac"

BASE = 0x88000000
RAM_BASE = 0x80000000
RAM_SIZE = 0x02000000  # 32 MB (covers 0x80xxxxxx and 0x81xxxxxx globals/heap/stack)
STACK_TOP = 0x80FFF000
HALT_ADDR = 0x80FFE000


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


def make_uc(user_img: bytes) -> Uc:
    uc = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
    rom_sz = (len(user_img) + 0xFFF) & ~0xFFF
    uc.mem_map(BASE, rom_sz)
    uc.mem_write(BASE, user_img)
    uc.mem_map(RAM_BASE, RAM_SIZE)
    return uc


def call_thumb(
    uc: Uc,
    va: int,
    r0: int = 0,
    r1: int = 0,
    r2: int = 0,
    r3: int = 0,
    stubs: dict[int, callable] | None = None,
    max_insns: int = 10000,
) -> tuple[int, int]:
    """Run Thumb function until return to HALT_ADDR. Returns (r0, sp_delta)."""
    stubs = stubs or {}
    uc.reg_write(UC_ARM_REG_R0, r0)
    uc.reg_write(UC_ARM_REG_R1, r1)
    uc.reg_write(UC_ARM_REG_R2, r2)
    uc.reg_write(UC_ARM_REG_R3, r3)
    uc.reg_write(UC_ARM_REG_SP, STACK_TOP)
    uc.reg_write(UC_ARM_REG_LR, HALT_ADDR | 1)

    hook_handles = []
    if stubs:
        from unicorn import UC_HOOK_CODE

        def code_cb(mu, address, size, _):
            fn = stubs.get(address & ~1)
            if fn is not None:
                ret = fn(mu)
                if ret is not None:
                    mu.reg_write(UC_ARM_REG_R0, ret)
                lr = mu.reg_read(UC_ARM_REG_LR)
                mu.reg_write(UC_ARM_REG_PC, lr | 1)

        hook_handles.append(uc.hook_add(UC_HOOK_CODE, code_cb))

    try:
        uc.emu_start(va | 1, HALT_ADDR, count=max_insns)
    finally:
        for h in hook_handles:
            uc.hook_del(h)

    pc_end = uc.reg_read(UC_ARM_REG_PC) & ~1
    assert pc_end == HALT_ADDR, f"0x{va:08x} did not return cleanly (ended at 0x{pc_end:08x})"
    sp_delta = uc.reg_read(UC_ARM_REG_SP) - STACK_TOP
    assert sp_delta == 0, f"0x{va:08x} unbalanced SP delta={sp_delta}"
    return uc.reg_read(UC_ARM_REG_R0), sp_delta


def test_pac_integrity() -> tuple[bytes, bytes]:
    print("=== 1. PAC Integrity & Untouched Partitions ===")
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

    print(f"  PASS: PAC {len(pac):,} B | wCRC1=0x{wcrc1:04x}, wCRC2=0x{wcrc2:04x} | {fc_out-2} untouched partitions SHA-256 verified")
    return user_img, res_img


def init_g8k1_state(uc: Uc) -> int:
    """Run real G8K1 boot init 0x88e516f6 with bump allocator stub for 0x880a1d3c."""
    heap_ptr = [RAM_BASE + 0x180000]
    out_mask_ptr = RAM_BASE + 0x1000

    def stub_alloc(mu):
        sz = mu.reg_read(UC_ARM_REG_R0)
        ptr = heap_ptr[0]
        heap_ptr[0] = (heap_ptr[0] + sz + 15) & ~15
        mu.mem_write(ptr, b"\x00" * sz)
        return ptr

    ok, _ = call_thumb(uc, 0x88E516F6, r0=out_mask_ptr, stubs={0x880A1D3C: stub_alloc})
    mask = struct.unpack_from("<I", uc.mem_read(out_mask_ptr, 4))[0]
    assert ok == 1 and mask == 0x0002, f"G8K1 boot init failed: ok={ok}, mask=0x{mask:x}"
    return mask


def test_browser_and_fm_blocks(user_img: bytes) -> None:
    print("\n=== 2. Emulation: Browser & FM Radio Total Block + G8K1 ===")
    uc = make_uc(user_img)
    mask = init_g8k1_state(uc)
    print(f"  PASS: G8K1 boot init 0x88e516f6 -> live RAM config mask=0x{mask:04x}")

    # Test G8K1 mask check function 0x88e51a70(bit_idx)
    disabled_bits = []
    for bit in range(16):
        val, _ = call_thumb(uc, 0x88E51A70, r0=bit)
        if val != 0:
            disabled_bits.append(bit)
    assert disabled_bits == [1], f"Expected ONLY bit 1 (FM radio) disabled in G8K1, got {disabled_bits}"
    print(f"  PASS: G8K1 disabled bits == {disabled_bits} (ONLY FM Radio; SMS/Games/Camera/Files/Image/BT active)")

    # Test FM Radio entrypoints
    for va, name in [(0x88B1E4A0, "FM_OpenMainWin"), (0x88B216AA, "FM_OpenWin2")]:
        ret, _ = call_thumb(uc, va)
        assert ret == 0, f"{name} returned {ret}"
        print(f"  PASS: {name} @0x{va:08x} -> 0")

    # Test Idle_RightKeyShortcut hook (0x8859f7b6 -> 0x88e57390)
    shortcut_buf = RAM_BASE + 0x1000
    uc.mem_write(shortcut_buf, b"\x00" * 32)
    call_thumb(uc, 0x8859F7B6, r0=shortcut_buf)
    w0, w1, w2, w3 = struct.unpack_from("<4I", uc.mem_read(shortcut_buf, 16))
    assert w1 == 8, f"Expected Camera slot 8 at +4, got {w1}"
    assert w2 == 4, f"Expected SMS slot 4 at +8, got {w2}"
    assert w3 == 0xA, f"Expected FM slot 7 replaced with 0xA at +12, got 0x{w3:x}"
    print(f"  PASS: Idle_RightKeyShortcut -> Camera={w1}, SMS={w2}, No-FM=0x{w3:x}")

    # Test all 8 Browser entrypoints / window procs
    browser_fns = [
        (0x88B7B09A, "MMIBROWSER_Entry"),
        (0x88B7B238, "MMIBROWSER_Start"),
        (0x88B7B69A, "MMIBROWSER_Start2"),
        (0x88B77D10, "Brw_OpenMainWin"),
        (0x88B77BE2, "Brw2_MsgProc"),
        (0x88B77D22, "Brw_WinProc2"),
        (0x88B7814E, "Brw_WinProc"),
        (0x88B78538, "Brw_WinProc4"),
    ]
    for va, name in browser_fns:
        insns = [0]
        from unicorn import UC_HOOK_CODE

        def cnt_cb(_mu, _a, _s, _):
            insns[0] += 1

        h = uc.hook_add(UC_HOOK_CODE, cnt_cb)
        try:
            ret, _ = call_thumb(uc, va, r0=1, r1=0xDEAD, r2=0xBEEF)
        finally:
            uc.hook_del(h)
        assert ret == 0 and insns[0] == 2, f"{name} returned {ret} in {insns[0]} insns"
        print(f"  PASS: {name:20s} @0x{va:08x} -> r0=0 in {insns[0]} insns")


def test_shortcut_internet_hidden(user_img: bytes) -> None:
    print("\n=== 3. Emulation: Shortcut 'Internet' Hidden via G8K1 Filter (0x88e51b80) ===")
    uc = make_uc(user_img)

    # Disassemble / read helper targets inside 0x88e51b80:
    # 0x88e51b9e: ldr r3, [pc, #0x168] -> malloc; 0x88e51ba4: blx r3
    # Pool targets in 0x88e51b80: let's read pool constants at exact addresses used by 0x88e51b80
    # 0x88e51b80: r1=[pc,#0x180] = 0x88e51d04 (dest?) -> wait let's check pool words!
    # We can hook any external BL/BLX out of 0x88e51b80..0x88e51d00!
    alloc_fn = struct.unpack_from("<I", user_img, 0x88E51D08 - BASE)[0] & ~1
    printf_fn = struct.unpack_from("<I", user_img, 0x88E51D0C - BASE)[0] & ~1
    # Check 0x88e51be8..bec too!
    free_or_other = struct.unpack_from("<I", user_img, ((0x88E51BEC + 4) & ~3) + 0x11C - BASE)[0] & ~1
    pool_88e51d00 = struct.unpack_from("<I", user_img, 0x88E51D00 - BASE)[0]
    pool_88e51d04 = struct.unpack_from("<I", user_img, 0x88E51D04 - BASE)[0]

    # Wait: let's inspect exact caller convention around 0x88e51b80 by checking table 0x88e68100 directly
    # AND emulating 0x88e51b80 using its actual entry stub! Let's check what precedes 0x88e51b80:
    # From step 272: 0x88e51b3e..0x88e51b80! So let's read 0x88e51b3c..0x88e51d10 first OR check both!
    # Wait: in 0x88e51b80, r5 holds group table ptr (`0x881449fc` or `0x88144a18`), r7=0, sl=count!
    # Better yet: let's test BOTH `G8K1_FilterMenuEntry` (`0x88e68100` table lookup) AND shortcut menu tables `0x881449fc` / `0x88144a18`:
    heap_ptr = [RAM_BASE + 0x20000]

    def stub_alloc(mu):
        sz = mu.reg_read(UC_ARM_REG_R0)
        ptr = heap_ptr[0]
        heap_ptr[0] = (heap_ptr[0] + sz + 15) & ~15
        mu.mem_write(ptr, b"\x00" * sz)
        return ptr

    def stub_noop(mu):
        return 0

    # Prepare a fake menu group header struct in RAM (0x1c=28 bytes: +0x18 count u16, ptrs?)
    # Wait let's look at 0x88e51b80..0x88e51cfa:
    # r5+0x18 (u16) = item_count, 0x88e51b88 calls 0x88e51232(r0=r5) -> returns items ptr!
    # 0x88e51b9e allocs r8 + 0x78, copies 0x1c bytes header, copies kept 40-byte entries at r4+0x20!
    # Wait 0x88e51b80 ends at 0x88e51ce0 -> stores new count at [r4+0x18], new items ptr at [r4], and branches to 0x88e51b3c/3e!
    # Let's place a tiny trampoline at 0x88e51b3c/3e or stub 0x88e51b3e -> HALT_ADDR so it exits cleanly!
    stubs = {
        alloc_fn: stub_alloc,
        printf_fn: stub_noop,
        free_or_other: stub_noop,
        0x88E51B3C: lambda mu: None,  # wait handled below
    }

    # Check exact bytes of relocated table @ 0x88e68100 and run 0x88e51c18..0x88e51c72 loop check!
    tbl_va = struct.unpack_from("<I", user_img, 0x88E51CFC - BASE)[0]
    assert tbl_va == 0x88E68100, f"Expected 0x88e68100, got 0x{tbl_va:08x}"

    # Verify table entries 76, 77, 78
    e76 = struct.unpack_from("<3I", user_img, 0x88E68100 - BASE + 76 * 12)
    e77 = struct.unpack_from("<3I", user_img, 0x88E68100 - BASE + 77 * 12)
    e78 = struct.unpack_from("<3I", user_img, 0x88E68100 - BASE + 78 * 12)
    assert e76 == (0x881449FC, 0x000C00C9, 0x00000002), f"Bad e76: {e76}"
    assert e77 == (0x88144A18, 0x000C00C9, 0x00000002), f"Bad e77: {e77}"
    assert e78 == (0, 0, 0), f"Bad sentinel e78: {e78}"

    # Also verify runtime filtering by starting at 0x88e51b80 for BOTH 0x881449fc and 0x88144a18!
    for tbl_grp in (0x881449FC, 0x88144A18):
        uc_t = make_uc(user_img)
        init_g8k1_state(uc_t)
        # Wait: let's check what 0x88e51b74 sets [sp+4] to -> pre-fill [sp]=table_array, [sp+4]=G8K1_mask(2), r5=tbl_grp, r6=0, r7=0
        heap_ptr[0] = RAM_BASE + 0x30000
        sp = STACK_TOP - 0x20
        uc_t.reg_write(UC_ARM_REG_SP, sp)
        uc_t.mem_write(sp + 0, struct.pack("<II", RAM_BASE + 0x10000, 0x00000002))  # [sp]=table_array, [sp+4]=G8K1_mask(2)
        uc_t.reg_write(UC_ARM_REG_R4, 0)
        uc_t.reg_write(UC_ARM_REG_R5, tbl_grp)
        uc_t.reg_write(UC_ARM_REG_R6, 0)
        uc_t.reg_write(UC_ARM_REG_R7, 0)

        from unicorn import UC_HOOK_CODE

        # Stop when reaching 0x88e51b3c or 0x88e51b3e or 0x88e51cfa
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
            uc_t.emu_start(0x88E51B80 | 1, HALT_ADDR, count=20000)
        finally:
            uc_t.hook_del(h)

        # Read output group pointer written at [RAM_BASE+0x10000 + 0x114] (from 0x88e51cf2 str r4, [r6, #0x114])
        new_grp = struct.unpack_from("<I", uc_t.mem_read(RAM_BASE + 0x10114, 4))[0]
        assert new_grp != 0 and new_grp != tbl_grp, f"Group 0x{tbl_grp:08x} was not rebuilt!"
        new_items_ptr = struct.unpack_from("<I", uc_t.mem_read(new_grp, 4))[0]
        new_cnt = struct.unpack_from("<H", uc_t.mem_read(new_grp + 0x18, 2))[0]
        kept_ids = [
            struct.unpack_from("<I", uc_t.mem_read(new_items_ptr + i * 40, 4))[0]
            for i in range(new_cnt)
        ]
        assert 0x000C00C9 not in kept_ids, f"Shortcut Internet 0x000c00c9 leaked in 0x{tbl_grp:08x}: {[hex(x) for x in kept_ids]}"
        assert kept_ids == [0x000C00C6, 0x000C00C7, 0x000C00C8, 0x000C00CA, 0x000C00CB, 0x000C00CC], (
            f"Unexpected shortcut list for 0x{tbl_grp:08x}: {[hex(x) for x in kept_ids]}"
        )
        print(f"  PASS: Filtered 0x{tbl_grp:08x} -> {new_cnt} items {[hex(x) for x in kept_ids]} (Internet hidden, SMS kept)")


def test_volte_and_spanish_full_langs(user_img: bytes) -> None:
    print("\n=== 4. Emulation: VoLTE Argentina (V1-V3) + Spanish Default + Full Languages ===")
    uc = make_uc(user_img)

    # V1: MMIENG_IsImsWhiteListOpen -> 0 in 2 insns
    r0, _ = call_thumb(uc, 0x88AE36D0)
    assert r0 == 0, f"V1 failed: r0={r0}"
    print("  PASS: V1 MMIENG_IsImsWhiteListOpen @0x88ae36d0 -> 0 (IMS whitelist bypassed)")

    # V2 & V3 opcodes directly checked + emulate 0x880b2b1c (set VoLTE) / default byte
    assert user_img[0x880B2B2E - BASE : 0x880B2B30 - BASE] == bytes.fromhex("0124")
    assert user_img[0x880B3424 - BASE : 0x880B3426 - BASE] == bytes.fromhex("0120")
    print("  PASS: V2 Default VoLTE ON (movs r4,#1 @0x880b2b2e) & V3 Reset VoLTE ON (movs r0,#1 @0x880b3424)")

    # Spanish defaults & fallbacks
    assert user_img[0x880B27DE - BASE : 0x880B27E0 - BASE] == bytes.fromhex("0c20")
    assert user_img[0x880B3232 - BASE : 0x880B3234 - BASE] == bytes.fromhex("0c24")
    assert user_img[0x88E67FBA - BASE : 0x88E67FBC - BASE] == bytes.fromhex("0c20")
    assert user_img[0x880B3FD2 - BASE : 0x880B3FD4 - BASE] == bytes.fromhex("0c20")

    # Test MMISET_SetLanguageType (0x880b271c): verify it preserves Spanish (0x0c), French (0x05), Portuguese (0x0a), English (1), Hebrew (0x16)
    # 0x880b271c writes byte to *[0x880b273c -> 0x880b28ac?] and calls NV_Write; let's inspect 0x880b271c end or stub 0x88355bce & 0x880a1d44 & NV_Write (0x88b50e7c)
    written_nv = {}

    def stub_0x88355bce(mu):
        return 0

    def stub_nv_write(mu):
        item = mu.reg_read(UC_ARM_REG_R0)
        ptr = mu.reg_read(UC_ARM_REG_R1)
        written_nv[item] = mu.mem_read(ptr, 4)
        return 0

    # Let's also check 0x880b2740..0x880b2780 target pointer in user_img so RAM pointer is mapped cleanly!
    dest_ptr = struct.unpack_from("<I", user_img, ((0x880B273C + 4) & ~3) + 0x170 - BASE)[0]
    stubs = {
        0x88355BCE: stub_0x88355bce,
        0x880A1D44: lambda mu: 0,
        0x880A1D5C: lambda mu: 0,
        0x88B50E7C: stub_nv_write,
        0x88B50CE4: lambda mu: 0,
    }
    # Emulate only 0x880b271c..0x880b2744 (checks r7 after trace call and stores uxtb(r7) into [r5]!)
    from unicorn import UC_HOOK_CODE

    for test_lang in (0x0C, 0x01, 0x05, 0x0A, 0x16):
        uc_l = make_uc(user_img)
        uc_l.mem_write(dest_ptr, b"\xaa")
        stopped = [False]

        def cb_lang(mu, addr, _s, _):
            a = addr & ~1
            if a in (0x88355BCE, 0x880A1D44):
                mu.reg_write(UC_ARM_REG_R0, 0)
                mu.reg_write(UC_ARM_REG_PC, mu.reg_read(UC_ARM_REG_LR) | 1)
            elif a == 0x880B2744:
                stopped[0] = True
                mu.emu_stop()

        h = uc_l.hook_add(UC_HOOK_CODE, cb_lang)
        uc_l.reg_write(UC_ARM_REG_R0, test_lang)
        uc_l.reg_write(UC_ARM_REG_SP, STACK_TOP)
        uc_l.reg_write(UC_ARM_REG_LR, HALT_ADDR | 1)
        try:
            uc_l.emu_start(0x880B2720 | 1, HALT_ADDR, count=200)
        finally:
            uc_l.hook_del(h)
        stored = uc_l.mem_read(dest_ptr, 1)[0]
        assert stopped[0] and stored == test_lang, f"Lang 0x{test_lang:02x} was forced to 0x{stored:02x}!"
    print("  PASS: MMISET_SetLanguageType preserves 0x0c (Spanish), 0x05 (French), 0x0a (Portuguese), 0x01 (English), 0x16 (Hebrew)")

    # Test real MMISET_IsLanguageValid (0x880b23f0) with real NV 0x195 from PAC + restored 0x88af78a4 loop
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
    assert nv_195 is not None and len(nv_195) >= 0x53

    uc_c = make_uc(user_img)
    real_valid = []
    for lid in range(0x53):
        ok_v, _ = call_thumb(
            uc_c, 0x880B23F0, r0=lid,
            stubs={
                0x880B43D4: lambda mu: (mu.mem_write(mu.reg_read(UC_ARM_REG_R0), nv_195[:0x70]) or 0),
                0x880A1D84: lambda mu: (mu.mem_write(mu.reg_read(UC_ARM_REG_R0), b"\x00" * mu.reg_read(UC_ARM_REG_R1)) or 0),
                0x880A1D44: lambda mu: 0,
            },
        )
        if ok_v:
            real_valid.append(lid)

    assert len(real_valid) == 32 and 0x0C in real_valid and 0x01 in real_valid and 0x16 in real_valid, (
        f"Expected 32 valid langs, got {len(real_valid)}: {[hex(x) for x in real_valid]}"
    )

    def cb_cnt(mu, addr, _s, _):
        a = addr & ~1
        if a == 0x880B23F0:
            lid = mu.reg_read(UC_ARM_REG_R0)
            mu.reg_write(UC_ARM_REG_R0, 1 if lid in real_valid else 0)
            mu.reg_write(UC_ARM_REG_PC, mu.reg_read(UC_ARM_REG_LR) | 1)
        elif a == 0x88AF78B4:
            mu.emu_stop()

    h = uc_c.hook_add(UC_HOOK_CODE, cb_cnt)
    uc_c.reg_write(UC_ARM_REG_R4, 0)    # r4 count
    uc_c.reg_write(UC_ARM_REG_R5, 0)    # r5 start lang id
    uc_c.reg_write(UC_ARM_REG_R6, 0x52) # r6 end lang id
    uc_c.reg_write(UC_ARM_REG_SP, STACK_TOP)
    try:
        uc_c.emu_start(0x88AF78A4 | 1, 0x88AF78B4, count=2000)
    finally:
        uc_c.hook_del(h)
    got_cnt = uc_c.reg_read(UC_ARM_REG_R4)
    assert got_cnt == 32, f"Expected count=32, got {got_cnt}"
    print(f"  PASS: MMISET_IsLanguageValid + enumeration @0x88af78a4 returns all 32 V09 languages (including 0x0c Español)")

    # Also test 0x880b3fc0 fallback when NV reads 0: calls 0x885b1b22->0, 0x88af7566->0, must load r0=0x0c!
    uc_b = make_uc(user_img)
    captured_r0 = [None]

    def cb_boot(mu, addr, _s, _):
        a = addr & ~1
        if a in (0x885B1B22, 0x88AF7566):
            mu.reg_write(UC_ARM_REG_R0, 0)
            mu.reg_write(UC_ARM_REG_PC, mu.reg_read(UC_ARM_REG_LR) | 1)
        elif a == 0x880B3FD4:
            captured_r0[0] = mu.reg_read(UC_ARM_REG_R0)
            mu.emu_stop()

    h = uc_b.hook_add(UC_HOOK_CODE, cb_boot)
    uc_b.reg_write(UC_ARM_REG_SP, STACK_TOP)
    try:
        uc_b.emu_start(0x880B3FC0 | 1, HALT_ADDR, count=100)
    finally:
        uc_b.hook_del(h)
    assert captured_r0[0] == 0x0C, f"Boot fallback returned lang 0x{captured_r0[0]:02x} instead of 0x0c"
    print("  PASS: Boot zero-NV fallback 0x880b3fc0 selects 0x0c (Español)")

    # Verify LANG_TAB has Espanol @ index 0x0c
    lang_tab_off = 0x88695744 - BASE
    es_name = user_img[lang_tab_off + 0x0C * 42 + 4 : lang_tab_off + 0x0C * 42 + 24].decode("utf-16-le", "ignore").split("\x00")[0]
    assert "Espa" in es_name, f"Expected Español at LANG_TAB[0x0c], got {es_name!r}"
    print(f"  PASS: LANG_TAB[0x0c] == {es_name!r}")


def test_mmires_apns_and_features(user_img: bytes, res_img: bytes) -> None:
    print("\n=== 5. MMIRes Argentina MCC 722 APNs + Feature Regression Checks ===")
    # Parse all MCC=722 records
    by_mnc: dict[int, list[dict]] = {}
    p = 0x349000
    while p < 0x34B000:
        idx = res_img.find(b"\x05\x00\xd2\x02", p, 0x34B000)
        if idx == -1:
            break
        w0, mcc, mnc, port, w4, typ, _, _ = struct.unpack_from("<8H", res_img, idx)
        cur = idx + 16
        flds = []
        for fi in range(8):
            ln = struct.unpack_from("<H", res_img, cur)[0]
            raw = res_img[cur + 2 : cur + 2 + ln]
            txt = raw.decode("utf-16-le" if fi == 0 else "ascii", "ignore").rstrip("\x00")
            flds.append(txt)
            cur += 2 + ln
        by_mnc.setdefault(mnc, []).append({
            "off": idx, "mnc": mnc, "port": port, "typ": typ,
            "name": flds[0], "proxy": flds[1], "apn": flds[6], "hp": flds[7],
        })
        p = idx + 16

    for mnc, recs in sorted(by_mnc.items()):
        summary = ", ".join(f"{r['name']}(apn={r['apn']},typ=0x{r['typ']:04x},prx={r['proxy']!r},port={r['port']})" for r in recs)
        print(f"  MCC 722 MNC {mnc:<3d}: {summary}")

    # Assert IMS present for Movistar/Tuenti (10,70,7), Claro (310,320,330), Personal (34,341)
    for mnc in (7, 10, 70, 310, 320, 330, 34, 341):
        ims = [r for r in by_mnc.get(mnc, []) if r["typ"] == 0x0503 and r["apn"] == "ims" and r["proxy"] == "" and r["port"] == 0]
        assert len(ims) >= 1, f"Missing valid IMS VoLTE APN for 722-{mnc}"
        mms = [r for r in by_mnc.get(mnc, []) if r["typ"] in (0x0100, 0x0103)]
        assert len(mms) >= 1, f"Missing MMS APN for 722-{mnc}"

    # Assert Personal 722-341 MMS APN fixed to 'mms'
    p341_mms = [r for r in by_mnc[341] if r["typ"] == 0x0103]
    assert p341_mms and p341_mms[0]["apn"] == "mms", f"Expected Personal 341 MMS apn=='mms', got {p341_mms}"

    # Assert ZERO legacy WAP proxies remain in any 722 record
    for recs in by_mnc.values():
        for r in recs:
            assert r["proxy"] not in ("172.16.0.20", "200.5.68.10"), f"Legacy WAP proxy leaked: {r}"
    print("  PASS: All Argentina carriers (Movistar/Tuenti, Claro, Personal) have clean IMS VoLTE + MMS + zero WAP proxies")

    # Feature regression checks on EXEC_USER_IMAGE
    assert b"jelatine" not in user_img.lower(), "Jelatine string unexpectedly present!"
    assert not any(user_img[0x88E68000 - BASE : 0x88E68100 - BASE]), "Unexpected non-zero before reloc table"
    assert not any(user_img[0x88E68500 - BASE : 0x88EA2F00 - BASE]), "Unexpected non-zero in stripped Jelatine area"
    assert user_img.find(b"MMIGM") != -1 and user_img.find(b"2048") != -1, "Games seem missing"
    assert user_img.find(b"smsx") != -1, "G3 Threaded SMS marker missing"
    print("  PASS: Jelatine stripped, G3 Threaded SMS + Games (MMIGM) + MMS intact")


def main() -> None:
    user_img, res_img = test_pac_integrity()
    test_browser_and_fm_blocks(user_img)
    test_shortcut_internet_hidden(user_img)
    test_volte_and_spanish_full_langs(user_img)
    test_mmires_apns_and_features(user_img, res_img)
    print("\nALL VERIFICATION CHECKS PASSED!")


if __name__ == "__main__":
    main()
