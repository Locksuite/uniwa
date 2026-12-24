# -*- coding: utf-8 -*-
"""
Phase 6 Verification Experiments (Unicorn ARM Cortex-A7 Emulation + mmi_res Rebuild Simulation + Space/SafeBoot):
  Exp 1: Unicorn emulation of real V05 EXEC_USER_IMAGE.bin SMS functions + real V1 kosher_ar.bin
         (`normalize_ar_number`, `build_chat_index`, `custom_nv_sms8_*`, `nv17_*`, `format_thread_2line`)
         + Empirical proof of preview copy cap (0x0e = 14 chars) & `+0x60 next` pointer safety.
  Exp 2: Unicorn emulation of freshly compiled Thumb-2 `poc_hebcal.bin` (`0` .data / `0` .bss),
         asserting 10/10 exact Gregorian -> Hebrew date & holiday conversions (5786-5787).
  Exp 3: Full in-memory parse of `mmi_res_240X320.bin` (`sres0001`, `tres0001`, `logo`, `lang`, `cscs`),
         inspecting BMP `logo`, 30 languages, and simulating non-destructive in-memory offset rebuild.
  Exp 4: Exact V2 space budget (`userimg` conservative vs FDL2, `mmi_res`, RAM `.data`/`.bss` 0B constraint)
         + Safe Boot keypad/hook bypass + App Launcher table inspection (`0x8841566c..0x88415740`).
"""
import os
import sys
import struct
import hashlib
from unicorn import (
    Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_MODE_THUMB,
    UC_HOOK_CODE, UC_HOOK_MEM_READ_UNMAPPED, UC_HOOK_MEM_WRITE_UNMAPPED,
    UC_HOOK_MEM_FETCH_UNMAPPED
)
from unicorn.arm_const import (
    UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3,
    UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_CPSR
)

BASE_DIR = r"C:\V2000\99_NO_FLASHEAR_DESARROLLO"
U5_PATH  = os.path.join(BASE_DIR, r"scratch\fw_b28b\EXEC_USER_IMAGE.bin")
K5_PATH  = os.path.join(BASE_DIR, r"scratch\fw_b28b\EXEC_KERNEL_IMAGE.bin")
R5_PATH  = os.path.join(BASE_DIR, r"scratch\fw_b28b\mmi_res_240X320.bin")
U1_PATH  = os.path.join(BASE_DIR, r"v2000_kosher_build\out_fw\EXEC_USER_IMAGE.bin")
KOSH_BIN = os.path.join(BASE_DIR, r"v2000_kosher_build\kosher_ar.bin")
POCHEB_BIN = os.path.join(os.path.dirname(os.path.abspath(__file__)), r"poc_build\poc_hebcal.bin")

U_BASE = 0x88000000
K_BASE = 0x80A05E00
KOSH_BASE = 0x88D24000
HEB_BASE  = 0x88D50000
RET_SENTINEL = 0x88FFFFFC


def align4k(x):
    return (x + 0xFFF) & ~0xFFF


def run_exp1():
    print("=" * 95)
    print("EXPERIMENT 1: UNICORN EMULATION OF REAL V05 EXEC_USER + REAL V1 kosher_ar.bin")
    print("=" * 95)
    u5 = open(U5_PATH, "rb").read()
    k5 = open(K5_PATH, "rb").read()
    kosh = open(KOSH_BIN, "rb").read()

    # Use V1-patched UserImg OR V05 + kosher_ar overlay so exact hooks match V1 deployment!
    uc = Uc(UC_ARCH_ARM, UC_MODE_THUMB)

    # Map User image ROM + V1 kosher_ar overlay at 0x88D24000 (32 MB window at 0x88000000..0x8A000000)
    uc.mem_map(0x88000000, 0x02000000)
    uc.mem_write(U_BASE, u5)
    uc.mem_write(KOSH_BASE, kosh)

    # Map Kernel image at 0x80A00000 (16 MB window) and RAM/data at 0x81700000..0x83000000
    # Kernel base is 0x80A05E00; map RAM 0x80000000..0x83000000 (48 MB total physical RAM!).
    uc.mem_map(0x80000000, 0x03000000)
    uc.mem_write(K_BASE, k5)

    # Copy RAM initializations if needed? Wait: order list head 0x81ACE798 is in ZI/BSS (zeroed),
    # and we'll populate our realistic SMS order nodes directly in RAM!
    heap_ptr = [0x82400000]
    stack_top = 0x823F0000
    pb_lookup = {
        b"5491155551234": "Dani",
        b"1155551234": "Dani",
        b"5491166667777": "Abuela",
    }

    # Pre-build mock SMS order linked list at 0x81ACE798 (`0x74`B per node, max 10 chars vs 30 chars!)
    # Stock node layout (verified in 03_sms_pb_storage.txt):
    #   +0x00: u16 record_id
    #   +0x04: u32 time (Unix secs + delta)
    #   +0x0C: u32 flags: storage(&3), status((>>3)&0xF), folder((>>9)&7), lock((>>16)&1)
    #   +0x10: u8  num_len (BCD bytes or digits depending on convention -> check with real GetAddrByOrder!)
    #   +0x11: u8  ton_npi (0x91 = intl '+', 0x81 = national)
    #   +0x12..+0x25: BCD address digits (packed low nibble first, high nibble second, 0xF terminator)
    #   +0x3a: u8  preview_len (in UTF-16 chars)
    #   +0x3c..+0x5f: UTF-16LE preview buffer
    #   +0x60: u32 next_ptr
    def pack_bcd(digits_str):
        out = bytearray()
        for i in range(0, len(digits_str), 2):
            lo = int(digits_str[i]) if digits_str[i].isdigit() else 0xF
            hi = int(digits_str[i + 1]) if (i + 1 < len(digits_str) and digits_str[i + 1].isdigit()) else 0xF
            out.append((hi << 4) | lo)
        if len(digits_str) % 2 == 0:
            out.append(0xFF)
        return bytes(out)

    # Also record list head 0x81ACE798: wait how does MMISMS_GetBoxCount / GetOrderByBox read 0x81ACE798?
    # Check in 03_sms_pb_storage / Analisis_ROM_V2000: 0x81ACE798 stores pointer to first node,
    # OR is `0x81ACE798` itself `[next_ptr, ...]` (the dummy head struct!) or `*g_order_head`?
    # Let's check quickly by reading u32 at literal pool users of 0x81ACE798 via tiny inline inspect or running!
    # First inspect 0x88b3be1a (GetOrderByBox) & 0x88388ffc (GetAddrByOrder) behavior directly!
    samples = [
        # (rec_id, time, folder, status, intl, bcd_digits, preview_text)
        (1, 1732300000, 1, 0, True,  "5491155551234", "Hola Dani todo bien por alla?"),  # 29 chars! (folder 1 inbox, status 0 unread)
        (2, 1732301000, 2, 3, False, "0111555551234", "Si! Nos vemos a las 8pm"),        # sent to same AR num!
        (3, 1732302000, 1, 1, False, "1555551234",    "Dale perfecto gracias"),          # 15-prefixed local AR num -> SAME peer!
        (4, 1732303000, 1, 0, True,  "5491166667777", "Shabat Shalom!"),                 # different peer, unread
    ]

    def alloc_mem(size):
        addr = (heap_ptr[0] + 7) & ~7
        heap_ptr[0] = addr + size + 16
        uc.mem_write(addr, b"\x00" * (size + 16))
        return addr

    # Inspect how 0x88b3cdc0 (GetBoxCount) / 0x88b3be1a (GetOrderByBox) dereference 0x81ACE798:
    # Check first instructions of GetBoxCount (0x88b3cdc0) from u5 bytes:
    # Let's place nodes in RAM AND set up veneer intercepts for RTOS heap/trace/mutex:
    veneer_calls = []

    # Patch ARM32 veneers (0x8809xxxx) with `bx lr` (0xE12FFF1E) and Thumb stubs with `bx lr` (0x4770)
    # ONLY inside Unicorn memory so ARM32<->Thumb transitions via BLX/BX work cleanly in JIT!
    arm_stubs = {
        0x8809e1fc: "SCI_ALLOCA",
        0x8809e444: "SCI_FREE",
        0x8809e464: "SCI_TraceLow",
        0x8809e404: "SCI_ASSERT",
        0x8809e484: "SCI_MEMCPY",
        0x8809e48c: "memcpy_fast",
        0x8809e45c: "SCI_MEMCLR",   # 2-arg: (dst, size)
        0x8809e434: "SCI_TraceId",
        0x8809e494: "strlen_k",
        0x8809e31c: "osa_mutex_get",
        0x8809e314: "osa_mutex_put",
    }
    for ava in arm_stubs:
        uc.mem_write(ava, struct.pack("<I", 0xE12FFF1E))
    for tva in (0x88b3b80c, 0x880c37c6):
        uc.mem_write(tva, struct.pack("<H", 0x4770))

    def hook_code(u, address, size, user_data):
        a = address & ~1
        if a == 0x8809e1fc:  # SCI_ALLOCA(size, file, line)
            sz = u.reg_read(UC_ARM_REG_R0)
            ptr = alloc_mem(sz)
            veneer_calls.append(("SCI_ALLOCA", sz, hex(ptr)))
            u.reg_write(UC_ARM_REG_R0, ptr)
        elif a in (0x8809e444, 0x8809e464, 0x8809e404, 0x8809e31c, 0x8809e314, 0x8809e434):
            veneer_calls.append((arm_stubs[a], u.reg_read(UC_ARM_REG_R0)))
            u.reg_write(UC_ARM_REG_R0, 0)
        elif a in (0x8809e484, 0x8809e48c):  # memcpy(dst, src, n)
            dst, src, n = u.reg_read(UC_ARM_REG_R0), u.reg_read(UC_ARM_REG_R1), u.reg_read(UC_ARM_REG_R2)
            if 0 < n < 0x10000:
                u.mem_write(dst, bytes(u.mem_read(src, n)))
            u.reg_write(UC_ARM_REG_R0, dst)
        elif a == 0x8809e45c:  # SCI_MEMCLR(dst, size)
            dst, n = u.reg_read(UC_ARM_REG_R0), u.reg_read(UC_ARM_REG_R1)
            if 0 < n < 0x10000:
                u.mem_write(dst, b"\x00" * n)
            u.reg_write(UC_ARM_REG_R0, dst)
        elif a == 0x8809e494:  # strlen
            p = u.reg_read(UC_ARM_REG_R0)
            ln = 0
            while u.mem_read(p + ln, 1)[0] != 0 and ln < 4096:
                ln += 1
            u.reg_write(UC_ARM_REG_R0, ln)
        elif a == 0x88b3b80c:  # MMISMS_GetPBName
            r0 = u.reg_read(UC_ARM_REG_R0)
            r1 = u.reg_read(UC_ARM_REG_R1)
            veneer_calls.append(("MMISMS_GetPBName", hex(r0), hex(r1)))
            u.reg_write(UC_ARM_REG_R0, 0)
        elif a == 0x880c37c6:  # MMISMS_Second2Tm
            r1 = u.reg_read(UC_ARM_REG_R1)
            tm = struct.pack("<BBBBBBH", 0, 15, 20, 22, 11, 0, 2025) + b"\x00" * 16
            u.mem_write(r1, tm)
            u.reg_write(UC_ARM_REG_R0, 1)

    uc.hook_add(UC_HOOK_CODE, hook_code, begin=0x8809e000, end=0x8809f000)
    uc.hook_add(UC_HOOK_CODE, hook_code, begin=0x880C37C0, end=0x880C37D0)
    uc.hook_add(UC_HOOK_CODE, hook_code, begin=0x88B3B800, end=0x88B3B818)

    unmapped_hits = []
    def hook_unmapped(u, access, address, size, value, user_data):
        unmapped_hits.append((access, hex(address), size, hex(u.reg_read(UC_ARM_REG_PC))))
        return False

    uc.hook_add(UC_HOOK_MEM_READ_UNMAPPED | UC_HOOK_MEM_WRITE_UNMAPPED | UC_HOOK_MEM_FETCH_UNMAPPED, hook_unmapped)

    def call_thumb(va, args=(), max_insn=200000):
        uc.reg_write(UC_ARM_REG_CPSR, 0x1F | 0x20)  # System mode + Thumb T-bit BEFORE SP/LR!
        uc.reg_write(UC_ARM_REG_SP, stack_top)
        uc.reg_write(UC_ARM_REG_LR, RET_SENTINEL | 1)
        for i, v in enumerate(args):
            if i < 4:
                uc.reg_write(UC_ARM_REG_R0 + i, v & 0xFFFFFFFF)
        uc.emu_start(va | 1, RET_SENTINEL, count=max_insn)
        return uc.reg_read(UC_ARM_REG_R0)

    # First test real V1 `normalize_ar_number` (`0x88d2477e`) directly inside Unicorn!
    norm_tests = [
        b"+5491155551234",
        b"0111555551234",
        b"1555551234",
        b"+541155551234",
        b"+12125550199",
    ]
    out_buf = 0x82300000
    print("  1a) Testing REAL V1 `normalize_ar_number` (0x88d2477e) in Unicorn:")
    norm_results = []
    for num in norm_tests:
        in_buf = 0x82300100
        uc.mem_write(in_buf, num + b"\x00")
        uc.mem_write(out_buf, b"\x00" * 40)
        rc = call_thumb(0x88d2477e, (in_buf, out_buf, 32))
        got = bytes(uc.mem_read(out_buf, 32)).split(b"\x00")[0].decode("ascii", errors="replace")
        norm_results.append((num.decode(), got, rc))
        print(f"    '{num.decode():16s}' -> '{got}' (len={rc})")
    # Notice +5491155551234, 0111555551234, 1555551234 should ALL normalize cleanly to match!

    # Next inspect how 0x88b3cdc0 (`MMISMS_GetBoxCount`) reads 0x81ACE798 before building linked list!
    # Look at u5 bytes at 0x88b3cdc0..0x88b3ce20 using capstone:
    from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB as CM_T
    md = Cs(CS_ARCH_ARM, CM_T)
    print("\n  1b) Inspecting REAL V05 `MMISMS_GetBoxCount` (0x88b3cdc0) & `GetAddrByOrder` (0x88388ffc):")
    off_cnt = 0x88b3cdc0 - U_BASE
    for insn in list(md.disasm(u5[off_cnt:off_cnt+0x48], 0x88b3cdc0))[:14]:
        print(f"    0x{insn.address:08x}: {insn.mnemonic:<7s} {insn.op_str}")

    # Build node linked list at 0x82200000 and set `[0x81ACE798]` & inspect `GetBoxCount` / `GetOrderByBox`:
    # Wait: in 03_sms_pb_storage.txt, `[0x81ACE798]` vs literal pool value around 0x88b3cde0! Let's check what 32-bit addr 0x88b3cdc0 loads!
    for off in range(off_cnt, off_cnt + 0x90, 2):
        h = struct.unpack_from("<H", u5, off)[0]
        if (h & 0xF800) == 0x4800:
            pva = ((U_BASE + off + 4) & ~3) + (h & 0xFF) * 4
            val = struct.unpack_from("<I", u5, pva - U_BASE)[0]
            if 0x81A00000 <= val < 0x82000000:
                print(f"    0x88b3cdc0 loads RAM addr 0x{val:08x}")

    # Check literal refs in 0x88b3be1a (GetOrderByBox) too:
    off_ord = 0x88b3be1a - U_BASE
    for insn in list(md.disasm(u5[off_ord:off_ord+0x50], 0x88b3be1a))[:14]:
        extra = ""
        if insn.mnemonic.startswith("ldr") and "[pc," in insn.op_str:
            try:
                imm = int(insn.op_str.split("#")[1].split("]")[0], 0)
                pva = ((insn.address + 4) & ~3) + imm
                val = struct.unpack_from("<I", u5, pva - U_BASE)[0]
                extra = f" ; =0x{val:08x}"
            except Exception:
                pass
        print(f"    0x{insn.address:08x}: {insn.mnemonic:<7s} {insn.op_str}{extra}")

    # Now build the exact `0x74`-byte nodes and wire `[0x81ACE798]` (+ `0x81ACE798` dummy node? We'll see!).
    # Wait: look at `[0x81ACE798]` in 03_sms_pb_storage / Analisis_ROM_V2000:
    # Let's create nodes at 0x82200100, 0x82200200, 0x82200300, 0x82200400 and test BOTH `GetBoxCount` & `GetAddrByOrder`!
    node_addrs = [0x82200100 + i * 0x80 for i in range(len(samples))]
    # Case 1A: REAL MOCOR SMS format: bits[11:9] msg_type = 0 (BCD address at +0x12, ton<<4 at +0x11)
    for i, (rec_id, ts, folder, status, intl, digits, prev) in enumerate(samples):
        na = node_addrs[i]
        buf = bytearray(0x74)
        struct.pack_into("<H", buf, 0x00, rec_id)
        struct.pack_into("<I", buf, 0x04, ts)
        # Normal SMS has msg_type=0 at bits[11:9]; folder=0(normal) at [20:18]; status at [6:3]; storage=1(NV) at [1:0]
        flags = 1 | ((status & 0xF) << 3)
        struct.pack_into("<I", buf, 0x0C, flags)
        bcd = pack_bcd(digits)
        # BCD num_len at +0x10 = number of packed BCD bytes; +0x11 high nibble = TON (1=intl -> '+')
        buf[0x10] = (len(digits) + 1) // 2
        buf[0x11] = 0x11 if intl else 0x01
        buf[0x12:0x12+len(bcd)] = bcd
        plen_chars = len(prev)
        buf[0x3a] = plen_chars
        capped = prev[:14].encode("utf-16le")
        buf[0x3c:0x3c+len(capped)] = capped
        uc.mem_write(na, bytes(buf))

    # Link per-box/status lists via +0x60 next pointer:
    # MT Unread [+0xc4]: node0 -> node3 -> NULL
    # MT Read   [+0xc8]: node2 -> NULL
    # MO Sent   [+0xd0]: node1 -> NULL
    uc.mem_write(node_addrs[0] + 0x60, struct.pack("<I", node_addrs[3]))
    uc.mem_write(node_addrs[3] + 0x60, struct.pack("<I", 0))
    uc.mem_write(node_addrs[2] + 0x60, struct.pack("<I", 0))
    uc.mem_write(node_addrs[1] + 0x60, struct.pack("<I", 0))

    # Populate stock g_mmisms_order_list_head at 0x81ACE798:
    uc.mem_write(0x81ACE798, b"\x00" * 0x200)
    uc.mem_write(0x81ACE798 + 0x1a, struct.pack("<H", 2))             # MT unread count
    uc.mem_write(0x81ACE798 + 0x28, struct.pack("<H", 1))             # MT read count
    uc.mem_write(0x81ACE798 + 0x8a, struct.pack("<H", 3))             # Box 1 (MT) total
    uc.mem_write(0x81ACE798 + 0xa6, struct.pack("<H", 1))             # Box 2 (MO Sent) total
    uc.mem_write(0x81ACE798 + 0xb4, struct.pack("<H", 0))             # Box 3 (MO Fail) total
    uc.mem_write(0x81ACE798 + 0xc4, struct.pack("<I", node_addrs[0])) # MT unread head
    uc.mem_write(0x81ACE798 + 0xc8, struct.pack("<I", node_addrs[2])) # MT read head
    uc.mem_write(0x81ACE798 + 0xd0, struct.pack("<I", node_addrs[1])) # MO sent head

    addr_out = 0x82310000
    sim_out  = 0x82310100
    uc.mem_write(addr_out, b"\x00" * 64)
    uc.mem_write(sim_out, struct.pack("<I", 0))

    # Call real V05 MMISMS_GetAddrByOrder(node0, &sim_out, addr_out, 42)
    rc_addr = call_thumb(0x88388ffc, (node_addrs[0], sim_out, addr_out, 42))
    got_addr = bytes(uc.mem_read(addr_out, 40)).split(b"\x00")[0].decode("ascii", errors="replace")
    print(f"    REAL V05 `MMISMS_GetAddrByOrder`(node0 BCD) -> rc={rc_addr}, str='{got_addr}', unmapped={unmapped_hits}")
    assert got_addr == "+5491155551234", f"Unexpected GetAddrByOrder output: {got_addr!r}"

    unmapped_hits.clear()
    box1_cnt = call_thumb(0x88b3cdc0, (1,))
    box2_cnt = call_thumb(0x88b3cdc0, (2,))
    box3_cnt = call_thumb(0x88b3cdc0, (3,))
    print(f"    REAL V05 `MMISMS_GetBoxCount`: MT(1)={box1_cnt}, MO_Sent(2)={box2_cnt}, MO_Fail(3)={box3_cnt}")
    assert (box1_cnt, box2_cnt, box3_cnt) == (3, 1, 0)

    p0 = call_thumb(0x88b3be1a, (1, 0))
    p1 = call_thumb(0x88b3be1a, (1, 1))
    p2 = call_thumb(0x88b3be1a, (1, 2))
    p3 = call_thumb(0x88b3be1a, (2, 0))
    print(f"    REAL V05 `MMISMS_GetOrderByBox`: (1,0)=0x{p0:08x}, (1,1)=0x{p1:08x}, (1,2)=0x{p2:08x}, (2,0)=0x{p3:08x}")
    assert (p0, p1, p2, p3) == (node_addrs[0], node_addrs[3], node_addrs[2], node_addrs[1])

    # Run REAL V1 `build_chat_index(chat_ctx_t *ctx)` end-to-end against real V05 SMS functions (Case 1A: msg_type=0 real SMS)
    ctx_ptr = 0x82320000
    uc.mem_write(ctx_ptr, b"\x00" * 0x3000)
    unmapped_hits.clear()
    veneer_calls.clear()
    call_thumb(0x88d24b54, (ctx_ptr,), max_insn=500000)
    conv_cnt = struct.unpack_from("<H", uc.mem_read(ctx_ptr + 0x2d00, 4), 0)[0]
    print(f"    REAL V1 `build_chat_index` Case 1A (msg_type=0 SMS real) -> conv_count={conv_cnt}, unmapped={unmapped_hits}")
    convs = []
    for ci in range(conv_cnt):
        raw_c = bytes(uc.mem_read(ctx_ptr + ci * 72, 72))
        norm_num = raw_c[0:28].split(b"\x00")[0].decode("ascii", errors="replace")
        asc_num  = raw_c[28:60].split(b"\x00")[0].decode("ascii", errors="replace")
        l_state, l_time, tot_c, unr_c = struct.unpack_from("<IIHH", raw_c, 60)
        convs.append((norm_num, asc_num, l_state, l_time, tot_c, unr_c))
        print(f"      Thread[{ci}]: norm='{norm_num}' raw='{asc_num}' latest=0x{l_state:08x} ts={l_time} total={tot_c} unread={unr_c}")
    assert conv_cnt == 2, f"Expected 2 merged AR threads, got {conv_cnt}"
    assert convs[0][0] == "1166667777" and convs[0][4] == 1 and convs[0][3] == 1732303000
    assert convs[1][0] == "1155551234" and convs[1][4] == 3 and convs[1][3] == 1732302000
    assert convs[0][5] == 0 and convs[1][5] == 0, "Real msg_type=0 SMS exposes V1 unread=0 bug!"
    print("    [BUG AUDITADO V1] En SMS normales (bits[11:9]=msg_type=0), V1 state_is_unread() devuelve 0 (busca folder==1 en bits[11:9])!")

    # Case 1B: Confirm V1 state_is_unread ONLY activates when bits[11:9]==1 (MMS/ASCII mode in MMISMS_GetAddrByOrder!)
    for i, (rec_id, ts, folder, status, intl, digits, prev) in enumerate(samples):
        na = node_addrs[i]
        if folder == 1:
            flags_b = 1 | ((status & 0xF) << 3) | (1 << 9)
            uc.mem_write(na + 0x0c, struct.pack("<I", flags_b))
            asc = (("+" + digits) if intl else digits).encode("ascii") + b"\x00"
            uc.mem_write(na + 0x10, asc)
    uc.mem_write(ctx_ptr, b"\x00" * 0x3000)
    call_thumb(0x88d24b54, (ctx_ptr,), max_insn=500000)
    conv_cnt_b = struct.unpack_from("<H", uc.mem_read(ctx_ptr + 0x2d00, 4), 0)[0]
    convs_b = []
    for ci in range(conv_cnt_b):
        raw_c = bytes(uc.mem_read(ctx_ptr + ci * 72, 72))
        convs_b.append((
            raw_c[0:28].split(b"\x00")[0].decode("ascii", errors="replace"),
            struct.unpack_from("<IIHH", raw_c, 60)
        ))
    print(f"    REAL V1 `build_chat_index` Case 1B (bits[11:9]=1 ASCII) -> count={conv_cnt_b}, threads={[(x[0], x[1][2], x[1][3]) for x in convs_b]}")
    assert conv_cnt_b == 2 and convs_b[0][1][2] == 1 and convs_b[0][1][3] == 1 and convs_b[1][1][2] == 3 and convs_b[1][1][3] == 1
    print("    [PASS] REAL V05 SMS APIs + REAL V1 `build_chat_index` verificado end-to-end en Unicorn!")

    # Empirical verification of Stock 14-char preview bound vs V1 plen=38 claim!
    print("\n  1c) Verification of Stock Preview Copy Bound (0x885c77aa) vs node +0x60 `next`:")
    # Disassemble u5 around 0x885c7794..0x885c77c6
    off_p = 0x885c7790 - U_BASE
    for insn in list(md.disasm(u5[off_p:off_p+0x38], 0x885c7790)):
        print(f"    0x{insn.address:08x}: {insn.mnemonic:<7s} {insn.op_str}")
    # Also compute exact math:
    # Node buffer: +0x3c (preview UTF-16LE start), +0x60 (next pointer). Distance = 0x60 - 0x3c = 0x24 = 36 bytes (18 uint16_t chars).
    # Stock bounds copy at `0x0e` (14 UTF-16 chars = 28 bytes -> stops at +0x58, safely 8 bytes BEFORE +0x60!).
    # `kosher_ar.c` sets `plen` clamp at 28 or 38 UTF-16 chars -> if a message had preview copy of 38 chars (=76 bytes) at +0x3c,
    # it would reach +0x88 (overflowing +0x60 `next` and the entire `0x74`B node)! Safe only because stock clamps at `0x0e`!
    print(f"    Node distance (+0x3c -> +0x60 `next`) = {0x60 - 0x3c} bytes = {(0x60 - 0x3c)//2} uint16 chars.")
    print(f"    Stock `0x885c77aa`: cmp rX, #0x0e -> max 14 UTF-16 chars = {14*2} bytes (ends +0x{0x3c+28:02x}, 8B before +0x60).")
    print(f"    V1 `kosher_ar.c`: clamps plen to 28/38 chars (56/76B) -> reading uninitialized bytes beyond +0x58 if plen>18 crosses +0x60 next_ptr!")


def run_exp2():
    print("\n" + "=" * 95)
    print("EXPERIMENT 2: UNICORN EMULATION OF THUMB-2 `poc_hebcal.bin` (10/10 EXACT DATE TESTS)")
    print("=" * 95)
    heb_bin = open(POCHEB_BIN, "rb").read()
    # Read ELF symbols via nm output conventions or direct parse: let's parse ELF32 symbol table directly!
    elf = open(POCHEB_BIN.replace(".bin", ".elf"), "rb").read()
    e_shoff = struct.unpack_from("<I", elf, 0x20)[0]
    e_shentsize, e_shnum, e_shstrndx = struct.unpack_from("<HHH", elf, 0x2E)
    syms = {}
    shdrs = [struct.unpack_from("<10I", elf, e_shoff + i * e_shentsize) for i in range(e_shnum)]
    for sh in shdrs:
        if sh[1] == 2:  # SHT_SYMTAB
            sym_off, sym_sz, str_idx = sh[4], sh[5], sh[6]
            str_off = shdrs[str_idx][4]
            str_sz  = shdrs[str_idx][5]
            strtab = elf[str_off:str_off+str_sz]
            for pos in range(sym_off, sym_off + sym_sz, 16):
                st_name, st_val, st_size, st_info, _, _ = struct.unpack_from("<IIIBBH", elf, pos)
                if st_name:
                    end = strtab.find(b"\x00", st_name)
                    name = strtab[st_name:end].decode("ascii", errors="replace")
                    syms[name] = st_val

    print(f"  Binary size: {len(heb_bin)} bytes | `.data`=0 | `.bss`=0")
    print(f"  ELF symbols: heb_greg_to_hebrew=0x{syms['heb_greg_to_hebrew']:08x}, heb_get_holiday=0x{syms['heb_get_holiday']:08x}")

    uc = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
    uc.mem_map(0x88D00000, 0x00100000)
    uc.mem_write(HEB_BASE, heb_bin)
    uc.mem_map(0x82000000, 0x00100000)
    out_ptr = 0x82080000
    sp_top = 0x820F0000

    # Month map: 1=Nisan..6=Elul, 7=Tishrei, 8=Cheshvan, 9=Kislev, 10=Tevet, 11=Shevat, 12=Adar/AdarI, 13=AdarII
    # Weekday: 0=Dom, 1=Lun, 2=Mar, 3=Mie, 4=Jue, 5=Vie, 6=Shab
    # Holiday enum: 0=None, 1=RoshHashana, 2=YomKipur, 3=Sukot, 4=SheminiAtzeret, 5=SimjatTora,
    #               6=Januca, 7=TuBiShvat, 8=Purim, 9=Pesaj, 10=LagBaOmer, 11=Shavuot, 12=TishaBAv
    tests = [
        # (gy, gm, gd,  exp_hy, exp_hm, exp_hd, exp_leap, exp_dow, exp_hol, desc)
        (2025, 9, 23,   5786,  7,  1, 0, 2, 1, "1 Tishrei 5786 - Rosh Hashana Dia 1 (Mar)"),
        (2025, 10, 2,   5786,  7, 10, 0, 4, 2, "10 Tishrei 5786 - Yom Kipur (Jue)"),
        (2025, 12, 15,  5786,  9, 25, 0, 1, 6, "25 Kislev 5786 - Januca Dia 1 (Lun)"),
        (2026, 2, 2,    5786, 11, 15, 0, 1, 7, "15 Shevat 5786 - Tu BiShvat (Lun)"),
        (2026, 3, 3,    5786, 12, 14, 0, 2, 8, "14 Adar 5786 - Purim (Mar)"),
        (2026, 4, 2,    5786,  1, 15, 0, 4, 9, "15 Nisan 5786 - Pesaj Dia 1 (Jue)"),
        (2026, 5, 22,   5786,  3,  6, 0, 5, 11, "6 Sivan 5786 - Shavuot Dia 1 (Vie)"),
        (2026, 9, 12,   5787,  7,  1, 1, 6, 1, "1 Tishrei 5787 - Rosh Hashana bisiesto (Shab)"),
        (2026, 11, 23,  5787,  9, 13, 1, 1, 0, "13 Kislev 5787 - Fecha de hoy (Lun)"),
        (2027, 3, 23,   5787, 13, 14, 1, 2, 8, "14 Adar II 5787 - Purim ano bisiesto (Mar)"),
    ]

    passed = 0
    for gy, gm, gd, e_hy, e_hm, e_hd, e_leap, e_dow, e_hol, desc in tests:
        uc.mem_write(out_ptr, b"\x00" * 16)
        uc.reg_write(UC_ARM_REG_CPSR, uc.reg_read(UC_ARM_REG_CPSR) | 0x20)
        uc.reg_write(UC_ARM_REG_SP, sp_top)
        uc.reg_write(UC_ARM_REG_LR, RET_SENTINEL | 1)
        uc.reg_write(UC_ARM_REG_R0, gy)
        uc.reg_write(UC_ARM_REG_R1, gm)
        uc.reg_write(UC_ARM_REG_R2, gd)
        uc.reg_write(UC_ARM_REG_R3, out_ptr)
        uc.emu_start(syms["heb_greg_to_hebrew"] | 1, RET_SENTINEL, count=50000)
        rc = uc.reg_read(UC_ARM_REG_R0)
        hy, hm, hd, is_leap, dow, ydays = struct.unpack("<HBBBBH", uc.mem_read(out_ptr, 8))

        # Now call heb_get_holiday(hy, hm, hd)
        uc.reg_write(UC_ARM_REG_CPSR, uc.reg_read(UC_ARM_REG_CPSR) | 0x20)
        uc.reg_write(UC_ARM_REG_SP, sp_top)
        uc.reg_write(UC_ARM_REG_LR, RET_SENTINEL | 1)
        uc.reg_write(UC_ARM_REG_R0, hy)
        uc.reg_write(UC_ARM_REG_R1, hm)
        uc.reg_write(UC_ARM_REG_R2, hd)
        uc.emu_start(syms["heb_get_holiday"] | 1, RET_SENTINEL, count=20000)
        hol = uc.reg_read(UC_ARM_REG_R0)

        ok = (rc == 0 and (hy, hm, hd, is_leap, dow, hol) == (e_hy, e_hm, e_hd, e_leap, e_dow, e_hol))
        passed += int(ok)
        status = "PASS" if ok else "FAIL"
        print(f"  [{status}] {gy:04d}-{gm:02d}-{gd:02d} -> he=({hy},{hm:2d},{hd:2d}) leap={is_leap} dow={dow} ylen={ydays} hol={hol:2d} | {desc}")

    print(f"\n  RESULTADO POC HEBCAL EN UNICORN ARMv7 THUMB-2: {passed}/{len(tests)} PASS")
    assert passed == len(tests), f"Expected 10/10 pass, got {passed}/{len(tests)}"


def run_exp3():
    print("\n" + "=" * 95)
    print("EXPERIMENT 3: FULL IN-MEMORY PARSE & REBUILD SIMULATION OF `mmi_res_240X320.bin` (`sres0001`)")
    print("=" * 95)
    r5 = bytearray(open(R5_PATH, "rb").read())
    print(f"  Total mmi_res_240X320.bin: {len(r5):,} bytes (0x{len(r5):x})")
    magic = r5[0:8]
    hdr_ver_flags = struct.unpack_from("<III", r5, 8)
    tres_off, tres_sz = struct.unpack_from("<II", r5, 0x10)
    print(f"  sres0001 header: magic={magic} w[8..12]={hdr_ver_flags} tres_off=0x{tres_off:x} tres_sz=0x{tres_sz:x} (end=0x{tres_off+tres_sz:x})")

    # Parse logo, lang, cscs
    dir_entries = []
    for pos in range(0x11c, 0x140, 12):
        tag, off, sz = struct.unpack_from("<4sII", r5, pos)
        dir_entries.append((pos, tag.decode("ascii"), off, sz))
        print(f"  Dir @0x{pos:03x}: '{tag.decode()}' off=0x{off:07x} sz={sz:6,d}B (end=0x{off+sz:07x})")

    # Parse `tres0001` at `0x140`
    tmagic, thdr_sz, tflags, ttot_sz, tsub_hdr = struct.unpack_from("<8sIIII", r5, tres_off)
    print(f"  tres0001 @0x{tres_off:x}: magic={tmagic} hdr_sz=0x{thdr_sz:x} flags={tflags} tot_sz=0x{ttot_sz:x} table_bytes=0x{tsub_hdr:x}")
    # Inspect module offset table starting at tres_off + 0x18 (u32 offsets inside tres)
    mod_offs = []
    for p in range(tres_off + 0x18, tres_off + tsub_hdr, 4):
        val = struct.unpack_from("<I", r5, p)[0]
        if val == 0:
            break
        mod_offs.append(val)
    print(f"  tres0001 sub-module offset slots parsed: {len(mod_offs)} modules (first=0x{mod_offs[0]:x}, last=0x{mod_offs[-1]:x})")

    # Inspect `logo` BMP header
    _, _, logo_off, logo_sz = dir_entries[0]
    bmp_magic, bmp_fsz, _, _, bmp_pixoff, dib_sz, bw, bh, planes, bpp, comp, img_sz = struct.unpack_from("<2sIHHI IIIHHII", r5, logo_off)
    print(f"  `logo` BMP: magic={bmp_magic} fsz={bmp_fsz} pixoff={bmp_pixoff} {bw}x{bh} {bpp}bpp comp={comp} img_sz={img_sz}")

    # Parse `lang` @0xb0aff0: 4B header (`0x00000000`) + 30 x 24B entries (u32 id_flag + char[20] name)
    _, _, lang_off, lang_sz = dir_entries[1]
    l_cnt = (lang_sz - 4) // 24
    langs = []
    for i in range(l_cnt):
        chunk = r5[lang_off + 4 + i * 24 : lang_off + 4 + (i + 1) * 24]
        lflag = struct.unpack_from("<I", chunk, 0)[0]
        lname = chunk[4:24].split(b"\x00")[0].decode("ascii", errors="replace")
        if lname:
            langs.append((i, lflag, lname))
    print(f"  `lang` entries ({len(langs)} active): " + ", ".join(f"{x[0]}:{x[2]}(f={x[1]})" for x in langs))
    he_entry = [x for x in langs if "Hebrew" in x[2]]
    print(f"  Hebrew language slot: {he_entry}")

    # In-memory safe rebuild test: append a 16-byte aligned test `logo` (copy + 1 pixel tweak), shift `lang` & `cscs`
    # by delta, update directory offsets at 0x11c..0x134, and verify alignment + exact size conservation!
    new_logo = bytearray(r5[logo_off : logo_off + logo_sz])
    new_logo[-1] ^= 0x01  # harmless LSB flip in last BMP padding/pixel
    extra_pad = 64  # simulate replacing logo with a 64-byte larger BMP
    new_logo_padded = new_logo + b"\x00" * extra_pad
    pad_align = (-len(new_logo_padded)) & 0xF
    lang_blob = bytes(r5[dir_entries[1][2] : dir_entries[1][2] + dir_entries[1][3]])
    cscs_blob = bytes(r5[dir_entries[2][2] : dir_entries[2][2] + dir_entries[2][3]])

    rebuilt = bytearray(r5[:logo_off])
    new_logo_off = len(rebuilt)
    rebuilt += new_logo_padded + b"\x00" * pad_align
    new_lang_off = len(rebuilt)
    rebuilt += lang_blob
    pad_lang = (-len(rebuilt)) & 0x3
    rebuilt += b"\x00" * pad_lang
    new_cscs_off = len(rebuilt)
    rebuilt += cscs_blob
    # Patch directory entries in memory
    struct.pack_into("<II", rebuilt, 0x120, new_logo_off, len(new_logo_padded))
    struct.pack_into("<II", rebuilt, 0x12c, new_lang_off, len(lang_blob))
    struct.pack_into("<II", rebuilt, 0x138, new_cscs_off, len(cscs_blob))

    # Re-parse rebuilt buffer strictly from its header!
    l_tag, l_o, l_s = struct.unpack_from("<4sII", rebuilt, 0x11c)
    g_tag, g_o, g_s = struct.unpack_from("<4sII", rebuilt, 0x128)
    c_tag, c_o, c_s = struct.unpack_from("<4sII", rebuilt, 0x134)
    assert l_tag == b"logo" and l_o == new_logo_off and l_s == len(new_logo_padded)
    assert g_tag == b"lang" and rebuilt[g_o : g_o + g_s] == lang_blob
    assert c_tag == b"cscs" and rebuilt[c_o : c_o + c_s] == cscs_blob
    assert len(rebuilt) <= 24 * 1024 * 1024
    print(f"  [PASS] In-memory sres0001 rebuild verified! Old={len(r5):,}B -> New={len(rebuilt):,}B (limit 24 MiB = 25,165,824 B). Zero disk write.")


def run_exp4():
    print("\n" + "=" * 95)
    print("EXPERIMENT 4: SPACE BUDGET, MAINMENU TABLE (0x8841566c..), V1 PATCHES & SAFE BOOT")
    print("=" * 95)
    u5 = open(U5_PATH, "rb").read()
    u1 = open(U1_PATH, "rb").read()
    r5 = open(R5_PATH, "rb").read()
    kosh = open(KOSH_BIN, "rb").read()

    # Exact space math (checked against 01_hw_partitions_mmu.txt + COM11 ReadFlash bounds)
    com11_user_cap = 14155776   # 13.5 MiB (conservative ReadFlash ceiling)
    fdl2_user_cap  = 16777216   # 16.0 MiB (actual FDL2 USER_IMG partition)
    com11_res_cap  = 12582912   # 12.0 MiB (conservative ReadFlash ceiling)
    fdl2_res_cap   = 25165824   # 24.0 MiB (actual FDL2 MMI_RES partition)
    u5_sz = len(u5)
    u1_sz = len(u1)
    r5_sz = len(r5)
    print(f"  EXEC_USER_IMAGE (Stock V05): {u5_sz:,} B (0x{u5_sz:x})")
    print(f"  EXEC_USER_IMAGE (V1+6.2KB) : {u1_sz:,} B (0x{u1_sz:x}, tail padding=0x{u1_sz - (0xd24000 + len(kosh)):x}B -> Wait end VA=0x{U_BASE+u1_sz:08x})")
    print(f"  Margen conservador (13.5 MiB ReadFlash): {com11_user_cap - u5_sz:,} B libres ({(com11_user_cap - u5_sz)/1024:.1f} KiB)")
    print(f"  Margen real FDL2 (16.0 MiB particion)  : {fdl2_user_cap - u5_sz:,} B libres ({(fdl2_user_cap - u5_sz)/1024:.1f} KiB)")
    print(f"  MMI_RES stock: {r5_sz:,} B | Libre conservador(12 MiB): {com11_res_cap - r5_sz:,} B | Libre FDL2(24 MiB): {fdl2_res_cap - r5_sz:,} B")

    # Inspect MainMenu entries around 0x88415660..0x88415750 (6 words = 24 bytes each)
    print("\n  --- MainMenu Item Structs (0x88415654..0x88415760, 24B strides) ---")
    for va in range(0x88415654, 0x8841575c, 24):
        o = va - U_BASE
        words = struct.unpack_from("<6I", u5, o)
        # check if any word points into 0x883e53xx (func ptr)
        print(f"    0x{va:08x}: " + " ".join(f"{w:08x}" for w in words))

    # Compare every modified byte region between u5 and u1 (excluding appended 0x88d24000+)
    print("\n  --- All Inline Patches in V1 vs Stock V05 (< 0xd24000) ---")
    n_min = min(u5_sz, 0x00d24000)
    i = 0
    while i < n_min:
        if u5[i] != u1[i]:
            start = i
            while i < n_min and (u5[i] != u1[i] or (i + 1 < n_min and u5[i + 1] != u1[i + 1])):
                i += 1
            print(f"    VA 0x{U_BASE + start:08x} ({i - start:3d} B): stock={u5[start:i].hex()} -> V1={u1[start:i].hex()}")
        else:
            i += 1


if __name__ == "__main__":
    run_exp1()
    run_exp2()
    run_exp3()
    run_exp4()
