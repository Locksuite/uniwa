"""Build custom UNIWA V2000 ROM #2: G3_AR + Java (.jar/.jad) + Admin PIN Gate + 1,500 SMS.

Base & Guarantees:
- Inherits EVERY G3_AR Argentina feature cleanly from G3_full + V09 Stock:
  - Web Browser 100% disabled (8 entrypoints/procs RET0 + Shortcut 'Internet' hidden)
  - FM Radio 100% disabled (G8K1 bit 1 = 0x0002 + G3 0x88B1E4A0 hook preserved + FM_OpenWin2 RET0)
  - Threaded SMS (SMSX), Native Games (MMIGM), MMS & Argentina VoLTE/APNs (V1-V3, NO PDP firewall)
  - Default & factory-reset Spanish (0x0c) + full V09 32-language list restored
- Clean Jelatine JVM2 + boot.jar restoration (WITHOUT ALT Maaser block 0x88EA2F00..0x88EBFFFF):
  - DEFLATE (0x88E2CD00..70), KeyWin (0x88E50800..44), FULL JAR1/boot.jar (0x88E68000..0x88EA2E10,
    241,168 B verified valid ZIP), JVM2 (0x88EC0000..0x88EE3CDE)
  - Tools menu slot [8] -> Java (0x6d) + V09 MIME/extension strings ('jad'/'jar') + 29 mmi_res 'Java' labels
  - Preserves ALL G3 File Manager & FM Radio patches intact (no bogus V09 code reverts!)
- Admin PIN Guard + Settings -> 'Control JAR' (C payload at 0x88EFA000):
  - .data == 0, .bss == 0, static stack <= 512 B, -ffixed-r9, native 18px StatusBar (y=0..17) preserved
  - Persistent config in Kernel UserNV 0xC5C0 (tamper-proof, no C:\ writes; default PIN 1234, mode Solo nuevos)
  - Single authoritative launch hook at 0x88ECCB50 -> JVM_LaunchSlot (0x88ECBC28):
    - Browsing Tools->Java & icon/manifest loading works seamlessly (OpenSlot untouched)
    - Zero double-PIN prompt in Mode 1 (RunWpath 0x88ECBD80 untouched)
    - Saves JVM2 r9 (sb) on intercept and restores it via r9-switching trampoline on async PIN replay
    - Anti-rename (size + CRC-32) whitelist + ROM boot.jar bypass
- Maximum Safe Phone (ME) SMS Storage Expansion: 1,500 SMS (7.5x Stock 200):
  - Matches exact Kernel MNSMS ceiling MN_NEW_SMS_IN_NV_MAX_NUM = 0x5DC = 1500
  - Zero-collision UserNV map: rec_id 0..199 -> 0xC380..0xC447, rec_id 200..1499 -> 0xD000..0xD513
  - Split DelAllSmsItem preserves G3 NV (0xC448..0xC5BC), JarLock NV (0xC5C0), Contacts (0xCB50..0xCF48)
  - Compact 1-bit NV[8] lock flags (incl. NV8_LockList inline fix) + 4-bit nibble NV[17] folders with
    automatic backwards-compatible migration from Stock uint32[200]
- Keeps UNIWA_V2000_G3_AR_ES.pac (ROM #1) completely untouched.
"""

from __future__ import annotations

import hashlib
import io
import pathlib
import re
import struct
import subprocess
import zipfile

ROOT = pathlib.Path(__file__).resolve().parent
OUT_DIR = ROOT / "out"
OUT_PAC = OUT_DIR / "UNIWA_V2000_G3_AR_ES_JAR_LOCK.pac"
OUT_USER = OUT_DIR / "EXEC_USER_IMAGE_G3_AR_JAR_LOCK.bin"
OUT_RES = OUT_DIR / "mmi_res_240X320_G3_AR_JAR_LOCK.bin"
ELF_PATH = OUT_DIR / "jar_lock.elf"
BIN_PATH = OUT_DIR / "jar_lock.bin"

TOOLS_DIR = ROOT.parent / "tools" / "bin"
GCC = TOOLS_DIR / "arm-none-eabi-gcc.exe"
OBJCOPY = TOOLS_DIR / "arm-none-eabi-objcopy.exe"
OBJDUMP = TOOLS_DIR / "arm-none-eabi-objdump.exe"
SIZE = TOOLS_DIR / "arm-none-eabi-size.exe"
NM = TOOLS_DIR / "arm-none-eabi-nm.exe"

ZIP_PATH = pathlib.Path(r"C:\Users\israe\Downloads\UNIWA-20261211T062001Z-1-001.zip")
G3_FULL_PAC_IN_ZIP = "UNIWA/גרסה שלישית/3_ציבורית_מלאה_בלי_בחירה.pac"
V09_STOCK_PAC_IN_ZIP = "UNIWA/קושחות מקוריות/2/CT16S_LS01_240X320_B28B_V2000_IPS_V09_05202026.pac"
ALT_IMAGE_PATH = ROOT.parent / "herramientas_analisis" / "comparativa_roms_2026" / "extracted" / "blobs" / "52cbd7af9e5c__EXEC_USER_IMAGE.bin"
ROM1_PAC_PATH = ROOT.parent / "v2000_g3_ar" / "out" / "UNIWA_V2000_G3_AR_ES.pac"

BASE = 0x88000000
EXPECTED_USER_LEN = 16_773_120
EXPECTED_RES_LEN = 15_491_312

PAYLOAD_VA = 0x88EFA000
PAYLOAD_MAX_SZ = 24 * 1024
G8K1_RELOC_VA = 0x88FB4800


def _make_crc16_table() -> list[int]:
    tab = []
    for i in range(256):
        c = i
        for _ in range(8):
            c = ((c >> 1) ^ 0xA001) if (c & 1) else (c >> 1)
        tab.append(c & 0xFFFF)
    return tab


_CRC16_TAB = _make_crc16_table()


def sprd_crc16(buf: bytes) -> int:
    crc = 0
    tab = _CRC16_TAB
    for b in buf:
        crc = ((crc >> 8) ^ tab[(crc ^ b) & 0xFF]) & 0xFFFF
    return crc


def parse_pac(pac_bytes: bytes) -> tuple[bytes, int, list[tuple[bytearray, str, bytes]]]:
    total_sz = struct.unpack_from("<I", pac_bytes, 48)[0]
    if total_sz != len(pac_bytes):
        raise ValueError(f"PAC total_size mismatch: header={total_sz} vs actual={len(pac_bytes)}")
    file_count, entries_off = struct.unpack_from("<II", pac_bytes, 52 + 1024)
    hdr = pac_bytes[:2124]
    ent_sz = 2580
    if entries_off != 2124:
        raise ValueError(f"Unexpected entries_off: {entries_off}")
    entries: list[tuple[bytearray, str, bytes]] = []
    for idx in range(file_count):
        e = bytearray(pac_bytes[entries_off + idx * ent_sz : entries_off + (idx + 1) * ent_sz])
        sz = struct.unpack_from("<I", e, 1540)[0]
        off = struct.unpack_from("<I", e, 1552)[0]
        fname = bytes(e[516:1028]).decode("utf-16-le", "ignore").split("\x00", 1)[0]
        payload = pac_bytes[off : off + sz] if (sz > 0 and off > 0) else b""
        entries.append((e, fname, payload))
    return hdr, file_count, entries


def _encode_thumb_branch32(from_va: int, target_va: int, hw2_base: int) -> bytes:
    rel = (target_va & ~1) - (from_va + 4)
    if rel & 1:
        raise ValueError(f"Unaligned branch offset 0x{rel:x}")
    if not (-0x1000000 <= rel <= 0xFFFFFE):
        raise ValueError(f"Branch out of +/-16MB range: 0x{from_va:08x} -> 0x{target_va:08x}")
    s = (rel >> 24) & 1
    i1 = (rel >> 23) & 1
    i2 = (rel >> 22) & 1
    j1 = (~(i1 ^ s)) & 1
    j2 = (~(i2 ^ s)) & 1
    imm10 = (rel >> 12) & 0x3FF
    imm11 = (rel >> 1) & 0x7FF
    hw1 = 0xF000 | (s << 10) | imm10
    hw2 = hw2_base | (j1 << 13) | (j2 << 11) | imm11
    return struct.pack("<HH", hw1, hw2)


def encode_thumb_bl(from_va: int, target_va: int) -> bytes:
    """Encode 32-bit Thumb-2 BL instruction (from_va -> target_va)."""
    return _encode_thumb_branch32(from_va, target_va, 0xD000)


def encode_thumb_b_w(from_va: int, target_va: int) -> bytes:
    """Encode 32-bit Thumb-2 B.W T4 unconditional branch (from_va -> target_va)."""
    return _encode_thumb_branch32(from_va, target_va, 0x9000)


def patch_exact(buf: bytearray, va: int, expected: bytes, replacement: bytes, desc: str) -> None:
    if len(expected) != len(replacement):
        raise ValueError(f"Length mismatch at 0x{va:08x} ({desc})")
    off = va - BASE
    cur = bytes(buf[off : off + len(expected)])
    if cur != expected:
        raise AssertionError(
            f"Mismatch at 0x{va:08x} ({desc}): expected {expected.hex()}, got {cur.hex()}"
        )
    buf[off : off + len(replacement)] = replacement
    print(f"  [USER] 0x{va:08x} ({len(replacement):3d}B) {desc}: {expected[:8].hex()} -> {replacement[:8].hex()}")


def compile_payload() -> tuple[bytes, dict[str, int]]:
    cflags = [
        "-mcpu=cortex-a7", "-mthumb", "-mno-unaligned-access", "-ffixed-r9",
        "-ffreestanding", "-nostdlib", "-fno-builtin",
        "-O2", "-Wall", "-Wextra", "-Werror",
        f"-I{ROOT / 'include'}",
    ]
    sources = ["jar_lock.c", "sms_1500.c"]
    objs: list[pathlib.Path] = []
    su_files: list[pathlib.Path] = []

    for src_name in sources:
        stem = pathlib.Path(src_name).stem
        obj = OUT_DIR / f"{stem}.o"
        su = OUT_DIR / f"{stem}.su"
        subprocess.check_call([
            str(GCC), *cflags, "-fstack-usage", "-c",
            str(ROOT / "src" / src_name), "-o", str(obj),
        ])
        objs.append(obj)
        su_files.append(su)

    subprocess.check_call([
        str(GCC), *cflags,
        f"-T{ROOT / 'custom.ld'}",
        *[str(o) for o in objs], "-lgcc", "-o", str(ELF_PATH),
    ])
    subprocess.check_call([
        str(OBJCOPY), "-O", "binary", str(ELF_PATH), str(BIN_PATH),
    ])

    size_out = subprocess.check_output([str(SIZE), str(ELF_PATH)], text=True)
    m = re.search(r"^\s*(\d+)\s+(\d+)\s+(\d+)\s+", size_out, re.M)
    if not m:
        raise RuntimeError(f"Failed parsing arm-none-eabi-size output:\n{size_out}")
    t_sz, d_sz, b_sz = int(m.group(1)), int(m.group(2)), int(m.group(3))
    if d_sz != 0 or b_sz != 0:
        raise AssertionError(f"Forbidden .data/.bss non-zero: data={d_sz}, bss={b_sz}")

    max_frame = 0
    for su in su_files:
        for ln in su.read_text(encoding="utf-8").splitlines():
            parts = ln.split("\t")
            if len(parts) >= 3:
                st = int(parts[1])
                if st > 512:
                    raise AssertionError(f"Stack frame > 512 B: {ln}")
                if parts[2].strip() != "static":
                    raise AssertionError(f"Dynamic stack allocation forbidden: {ln}")
                max_frame = max(max_frame, st)

    payload_bin = BIN_PATH.read_bytes()
    if len(payload_bin) == 0 or len(payload_bin) > PAYLOAD_MAX_SZ:
        raise AssertionError(f"Payload binary size out of bounds: {len(payload_bin)} > {PAYLOAD_MAX_SZ}")

    # Mandatory hardware alignment gate (EXEC_KERNEL_IMAGE.bin permanently sets SCTLR.A = 1 at 0x81AC68A0/0x81AC6910!)
    disasm_out = subprocess.check_output([str(OBJDUMP), "-d", str(ELF_PATH)], text=True)
    unaligned_hits: list[str] = []
    cur_fn = ""
    for ln in disasm_out.splitlines():
        if ln.endswith(">:"):
            cur_fn = ln.strip()
        m_al = re.search(
            r"\b(ldr|str|ldrh|strh|ldrsh)(?:\.w)?\s+.*\[([^,\]]+),\s*#(-?(?:0x[0-9a-f]+|\d+))\]",
            ln,
        )
        if m_al:
            op, base_reg, off_s = m_al.group(1), m_al.group(2), m_al.group(3)
            off_val = int(off_s, 0)
            req_align = 2 if "h" in op else 4
            if base_reg != "pc" and (off_val % req_align != 0):
                unaligned_hits.append(f"{cur_fn} | {ln.strip()}")
    if unaligned_hits:
        raise AssertionError(
            "FATAL: Unaligned memory instructions found (UMS9117 Kernel sets SCTLR.A=1!):\n  "
            + "\n  ".join(unaligned_hits)
        )

    nm_out = subprocess.check_output([str(NM), "-n", str(ELF_PATH)], text=True)
    syms: dict[str, int] = {}
    for ln in nm_out.splitlines():
        cols = ln.split()
        if len(cols) >= 3:
            syms[cols[2]] = int(cols[0], 16)

    req_syms = [
        "jarlock_hook_settings_win",
        "jarlock_hook_jvm_launch_slot",
        "sms1500_get_max_nv_sms",
        "sms1500_read_nv_sms",
        "sms1500_write_nv_sms",
        "sms1500_del_all_nv_sms",
        "sms1500_nv8_get",
        "sms1500_nv8_set",
        "sms1500_nv8_locklist_bit",
        "sms1500_nv17_read",
        "sms1500_nv17_get_folder",
        "sms1500_nv17_set_folder_ram",
        "sms1500_nv17_set_folder",
    ]
    for s in req_syms:
        if s not in syms:
            raise KeyError(f"Missing symbol {s} in {ELF_PATH.name}")

    print(
        f"Payload compiled OK: .text={t_sz} B, .data={d_sz}, .bss={b_sz}, "
        f"bin={len(payload_bin)} B / {PAYLOAD_MAX_SZ} B, max_frame={max_frame} B"
    )
    return payload_bin, syms


def verify_boot_jar_integrity(buf: bytearray) -> None:
    """Verify transplanted JAR1 header and complete boot.jar ZIP CRC/EOCD integrity."""
    jar1_off = 0x88E68000 - BASE
    magic, cnt, total_sz = struct.unpack_from("<4sII", buf, jar1_off)
    if magic != b"JAR1" or cnt != 1 or total_sz != 0x3AE10:
        raise AssertionError(f"Invalid JAR1 header: magic={magic!r} cnt={cnt} total_sz=0x{total_sz:x}")
    ent_name = bytes(buf[jar1_off + 0x10 : jar1_off + 0x20]).split(b"\x00", 1)[0]
    ent_off, ent_sz = struct.unpack_from("<II", buf, jar1_off + 0x20)
    if ent_name != b"boot.jar" or ent_off != 0x50 or ent_sz != 0x3ADB9:
        raise AssertionError(f"Unexpected JAR1[0] entry: name={ent_name!r} off=0x{ent_off:x} sz=0x{ent_sz:x}")
    boot_jar = bytes(buf[jar1_off + ent_off : jar1_off + ent_off + ent_sz])
    with zipfile.ZipFile(io.BytesIO(boot_jar), "r") as zf:
        bad = zf.testzip()
        if bad is not None:
            raise AssertionError(f"boot.jar ZIP CRC failure on member: {bad}")
        names = zf.namelist()
    print(f"  [ZIP ] JAR1 boot.jar verified OK: {len(boot_jar):,} B, {len(names)} classes/files, testzip()=None")


def patch_user_image(
    g3_user: bytes,
    v09_user: bytes,
    alt_user: bytes,
    payload_bin: bytes,
    syms: dict[str, int],
) -> bytearray:
    if len(g3_user) != EXPECTED_USER_LEN or len(alt_user) != EXPECTED_USER_LEN:
        raise AssertionError(f"Unexpected UserImg lengths: g3={len(g3_user)} alt={len(alt_user)}")
    buf = bytearray(g3_user)

    ret0_thumb = bytes.fromhex("00207047")  # movs r0, #0; bx lr

    # --- A. Preserve G3_AR core features ---
    # 1. FM Radio disabled (G8K1 bit 1 = 0x0002 + G3 0x88B1E4A0 hook kept intact + FM_OpenWin2 RET0)
    patch_exact(buf, 0x88E51248, bytes.fromhex("40f20002"), bytes.fromhex("40f20202"), "G8K1 config mask = 0x0002 (FM Radio OFF)")
    patch_exact(buf, 0x88B216AA, bytes.fromhex("6f480021"), ret0_thumb, "FM_OpenWin2 -> RET0")

    # 2. Web Browser completely disabled (all 8 entrypoints + window procs)
    browser_patches = [
        (0x88B7B09A, "2de9f041", "MMIBROWSER_Entry"),
        (0x88B7B238, "1fb5e3f7", "MMIBROWSER_Start"),
        (0x88B7B69A, "feb50646", "MMIBROWSER_Start2 (STK Launch Browser)"),
        (0x88B77D10, "44480021", "Brw_OpenMainWin"),
        (0x88B77BE2, "2de9ff5f", "Brw2_MsgProc"),
        (0x88B77D22, "2de9f74f", "Brw_WinProc2"),
        (0x88B7814E, "2de9f04f", "Brw_WinProc"),
        (0x88B78538, "f0b54ff2", "Brw_WinProc4"),
    ]
    for va, exp_hex, name in browser_patches:
        patch_exact(buf, va, bytes.fromhex(exp_hex), ret0_thumb, f"{name} -> RET0")

    # 3. Relocate G8K1 filter table -> 0x88FB4800 (EXCLUDE entry [0] menu_id=0x6d so Java shows; +hide Shortcut Internet 0x000c00c9)
    old_tbl_off = 0x88FED500 - BASE
    entries_76 = buf[old_tbl_off : old_tbl_off + 76 * 12]
    sentinel = buf[old_tbl_off + 76 * 12 : old_tbl_off + 77 * 12]
    if sentinel != b"\x00" * 12:
        raise AssertionError(f"Expected G8K1 table sentinel at entry 76, got {sentinel.hex()}")
    e0 = struct.unpack_from("<3I", entries_76, 0)
    if e0 != (0x88140494, 0x0000006D, 0x00000800):
        raise AssertionError(f"Unexpected G8K1[0]: {[hex(x) for x in e0]}")
    extra_entries = struct.pack(
        "<6I3I",
        0x881449FC, 0x000C00C9, 0x00000002,
        0x88144A18, 0x000C00C9, 0x00000002,
        0, 0, 0,
    )
    reloc_bytes = bytes(entries_76[12:]) + extra_entries  # 75 + 2 + 1 = 78 entries = 936 B
    reloc_off = G8K1_RELOC_VA - BASE
    if any(buf[reloc_off : reloc_off + 0x800]):
        raise AssertionError("G8K1 relocation target 0x88FB4800..0x88FB5000 is not empty zeros")
    buf[reloc_off : reloc_off + len(reloc_bytes)] = reloc_bytes
    patch_exact(
        buf,
        0x88E51CFC,
        struct.pack("<I", 0x88FED500),
        struct.pack("<I", G8K1_RELOC_VA),
        "Redirect G8K1 menu filter table -> 0x88FB4800 (keep 0x6d Java, hide Shortcut Internet)",
    )

    # 4. VoLTE Argentina (V1-V3, NO PDP firewall at 0x88B093FE)
    patch_exact(buf, 0x88AE36D0, bytes.fromhex("38b57a4c"), ret0_thumb, "V1 MMIENG_IsImsWhiteListOpen -> RET0")
    patch_exact(buf, 0x880B2B2E, bytes.fromhex("0024"), bytes.fromhex("0124"), "V2 Default VoLTE ON (movs r4, #1)")
    patch_exact(buf, 0x880B3424, bytes.fromhex("0020"), bytes.fromhex("0120"), "V3 Reset VoLTE ON (movs r0, #1)")

    # 5. Spanish (0x0c) default & fallback across boot, NV fallback, and factory reset
    patch_exact(buf, 0x880B27DE, bytes.fromhex("1620"), bytes.fromhex("0c20"), "B1 Default language -> Spanish (0x0c)")
    patch_exact(buf, 0x880B3232, bytes.fromhex("1624"), bytes.fromhex("0c24"), "I4 Factory reset language -> Spanish (0x0c)")
    patch_exact(buf, 0x88E67FBA, bytes.fromhex("1620"), bytes.fromhex("0c20"), "G3 NV 0x20005 missing fallback -> Spanish (0x0c)")
    patch_exact(buf, 0x880B3FD2, bytes.fromhex("0120"), bytes.fromhex("0c20"), "Boot lang==0 fallback -> Spanish (0x0c)")

    # 6. Restore full V09 Stock 32-language list (revert 8 G3 filters)
    lang_restore_ranges = [
        (0x880B272A, 18, "MMISET_SetLanguageType remove Hebrew/English force"),
        (0x880B3476, 8, "Language list builder loop 1 restore MMISET_IsLanguageValid"),
        (0x880B357C, 8, "Language list builder loop 2 restore MMISET_IsLanguageValid"),
        (0x880B364E, 2, "Language menu index subs r4, #1 restore"),
        (0x880B3F3A, 2, "Language init mov r4, r0 restore"),
        (0x880B3F52, 2, "Language init subs r0, #1 restore"),
        (0x880B4418, 8, "Language option popup restore MMISET_IsLanguageValid"),
        (0x88AF78A4, 8, "Language active count loop restore MMISET_IsLanguageValid"),
    ]
    for va, ln, desc in lang_restore_ranges:
        o = va - BASE
        v09_slice = v09_user[o : o + ln]
        g3_slice = bytes(buf[o : o + ln])
        if v09_slice == g3_slice:
            raise AssertionError(f"Expected diff at 0x{va:08x}, bytes already equal")
        patch_exact(buf, va, g3_slice, v09_slice, desc)

    # --- B. Transplant ALL 5 clean ALT Java blocks (FULL JAR1 ..0x88EA2E10, FULL JREL ..0x88EE3CE0, + VTABLE 0x88FA4800!) ---
    # CRITICAL FIX: 0x88ED61B6 (Jelatine classloader resolve_methods) calls BL 0x88FA4800 on EVERY subclass load!
    # Missing 0x88FA4800..0x88FA4880 caused instant crash/reboot when opening any .jar app in Applications!
    java_blocks = [
        ("DEFLATE", 0x88E2CD00, 0x88E2CD70),
        ("KeyWin",  0x88E50800, 0x88E50844),
        ("JAR1",    0x88E68000, 0x88EA2E10),  # Full 0x3AE10 B = 241,168 B (fixes 3-byte boot.jar EOCD truncation!)
        ("JVM2",    0x88EC0000, 0x88EE3CE0),  # Full code + RWPI .data + all 798 JREL entries (ends 0x88EE3CE0!)
        ("VTABLE",  0x88FA4800, 0x88FA4880),  # Jelatine package-override helper called by 0x88ED61B6 (114 B -> 0x88FA4872)
    ]
    for nm, start, end in java_blocks:
        s_off, e_off = start - BASE, end - BASE
        if any(buf[s_off:e_off]):
            raise AssertionError(f"Target Java transplant range {nm} 0x{start:08x}..0x{end:08x} not empty zeros!")
        buf[s_off:e_off] = alt_user[s_off:e_off]
        print(f"  [JAVA] 0x{start:08x}..0x{end:08x} ({e_off-s_off:6d}B) Transplant ALT {nm} block OK")

    # Verify VTABLE helper @0x88FA4800 & callsite @0x88ED61B6
    if bytes(buf[0xFA4800:0xFA4804]) != bytes.fromhex("70b50446"):
        raise AssertionError("VTABLE helper at 0x88FA4800 did not match expected prologue 70b50446!")

    # Verify gap between JAR1 end (0x88EA2E10) and G3 code (0x88EA2F00) remains all zeros
    if any(buf[0x88EA2E10 - BASE : 0x88EA2F00 - BASE]):
        raise AssertionError("Gap 0x88EA2E10..0x88EA2F00 must remain zero!")
    verify_boot_jar_integrity(buf)

    # --- C. Restore Tools Menu 0x6d ('Java') & legitimate V09 Java MIME/extension strings ONLY ---
    # NOTE: Do NOT revert G3's FM Radio (0x88B1E4A0/50A/F36E) or File Manager (0x886284FC/88B5CE..) patches!
    alt_menu_entry = alt_user[0x88F2F118 - BASE : 0x88F2F140 - BASE]
    if struct.unpack_from("<I", alt_menu_entry, 0)[0] != 0x6D:
        raise AssertionError("Expected menu_id 0x6d at ALT 0x88f2f118")
    patch_exact(buf, 0x88D87D30, b"\x00" * 0x28, alt_menu_entry, "Tools menu slot [8] -> Java (0x6d)")
    patch_exact(buf, 0x881404AC, struct.pack("<I", 8), struct.pack("<I", 9), "Tools menu item count 8 -> 9")
    patch_exact(buf, 0x88D4920E, bytes.fromhex("00bf00bf"), bytes.fromhex("7bf1fbfb"), "MILN menu 0x6d dispatcher -> bl 0x88ec4a08")

    # Restore ONLY the 14 legitimate V09 Java MIME / FMM extension strings (so .jar/.jad work via USB/BT/FMM)
    v09_java_str_spans = [
        (0x880DC2A8, 4,  "Java MIME string 'java'"),
        (0x8829E881, 31, "User-Agent suffix /MIDP-2.0Configuration/CLDC-1.1"),
        (0x8840494D, 4,  "Folder/module tag 'JAVA'"),
        (0x88695520, 3,  "FMM/OPP extension 'jad'"),
        (0x88695530, 3,  "FMM/OPP extension 'jar'"),
        (0x886B91BD, 4,  "Scheme 'j2me'"),
        (0x886B91EC, 4,  "Label 'Java'"),
        (0x887ED65C, 33, "Profile/MIDP-2.0 Config/CLDC-1.1"),
        (0x88B9C004, 4,  "MIME subdir 'java'"),
        (0x88D37A8A, 4,  "MIME type 'java'"),
        (0x88D37AA5, 4,  "MIME subtype 'j2me'"),
        (0x88D4074C, 3,  "FMM ext table 'jad'"),
        (0x88D40750, 3,  "FMM ext table 'jar'"),
        (0x88D41990, 4,  "Module tag 'java'"),
    ]
    for va, ln, desc in v09_java_str_spans:
        o = va - BASE
        v09_s = v09_user[o : o + ln]
        g3_s = bytes(buf[o : o + ln])
        patch_exact(buf, va, g3_s, v09_s, f"Restore V09 {desc}")

    # --- D. Inject combined C payload (jar_lock + sms_1500) at 0x88EFA000 ---
    pay_off = PAYLOAD_VA - BASE
    if any(buf[pay_off : pay_off + PAYLOAD_MAX_SZ]):
        raise AssertionError("Payload space 0x88EFA000..0x88F00000 is not all-zero!")
    buf[pay_off : pay_off + len(payload_bin)] = payload_bin
    print(f"  [PAYL] 0x{PAYLOAD_VA:08x} ({len(payload_bin):5d}B) Injected jar_lock + sms_1500 payload OK")

    # --- E. Settings -> 'Control JAR' + Single Authoritative JVM2 Launch Hook ---
    patch_exact(buf, 0x8863E14C, bytes.fromhex("0a21"), bytes.fromhex("0c21"), "Settings GUILIST MaxItem 10 -> 12")
    patch_exact(
        buf,
        0x88814B18,
        struct.pack("<I", 0x88EF6581),
        struct.pack("<I", syms["jarlock_hook_settings_win"] | 1),
        "Settings MainWinProc -> jarlock_hook_settings_win",
    )
    patch_exact(
        buf,
        0x88ECCB50,
        encode_thumb_bl(0x88ECCB50, 0x88ECBC28),
        encode_thumb_bl(0x88ECCB50, syms["jarlock_hook_jvm_launch_slot"]),
        "JVM2 LaunchSlot (0x88ECCB50) -> jarlock_hook_jvm_launch_slot",
    )

    # --- F. Maximum Safe ME SMS Storage Expansion: 1,500 SMS (14 verified hooks) ---
    # 0. CRITICAL BOOTLOOP FIX: Move MMISMS_CreateOrderList (0x880AC6B8) pool from
    #    Static Byte Heap (0x22222222, ONLY 918.0 KB total in Kernel .data 0x8170003C[0],
    #    exhausted by 211,200 B alloc -> SCI_ASSERT bootloop!) to Dynamic App Heap
    #    (0x44444444, ~6 MB free, used by 524 callers incl. MMISMS & SCI_ALLOC_APP).
    patch_exact(
        buf, 0x880AC6B8,
        bytes.fromhex("4ff02231"),
        bytes.fromhex("4ff04431"),
        "SMS1500 OrderList pool 0x22222222 (918KB Static) -> 0x44444444 (~6MB Dynamic App Heap)",
    )

    # 1. MNSMS NV callback entries (4 B Thumb-2 B.W at function entry)
    patch_exact(
        buf, 0x882DB516, bytes.fromhex("70b50c00"),
        encode_thumb_b_w(0x882DB516, syms["sms1500_read_nv_sms"]),
        "SMS1500 ReadNvSms -> sms1500_read_nv_sms",
    )
    patch_exact(
        buf, 0x882DB550, bytes.fromhex("10b50124"),
        encode_thumb_b_w(0x882DB550, syms["sms1500_write_nv_sms"]),
        "SMS1500 WriteNvSms -> sms1500_write_nv_sms",
    )
    patch_exact(
        buf, 0x882DB572, bytes.fromhex("c249c823"),
        encode_thumb_b_w(0x882DB572, syms["sms1500_get_max_nv_sms"]),
        "SMS1500 GetMaxNvSms -> sms1500_get_max_nv_sms (1500)",
    )
    patch_exact(
        buf, 0x882DB588, bytes.fromhex("f8b54cf2"),
        encode_thumb_b_w(0x882DB588, syms["sms1500_del_all_nv_sms"]),
        "SMS1500 DelAllNvSms -> sms1500_del_all_nv_sms (split safe)",
    )

    # 2. NV[8] packed 1-bit lock flags (200 B = 1,600 bits)
    patch_exact(
        buf, 0x882DB5C4, bytes.fromhex("30b5b3b0"),
        encode_thumb_b_w(0x882DB5C4, syms["sms1500_nv8_get"]),
        "SMS1500 NV8_Get -> sms1500_nv8_get (1-bit packed)",
    )
    patch_exact(
        buf, 0x882DB5EE, bytes.fromhex("70b5b2b0"),
        encode_thumb_b_w(0x882DB5EE, syms["sms1500_nv8_set"]),
        "SMS1500 NV8_Set -> sms1500_nv8_set (1-bit packed)",
    )
    # Inline fix inside V09 NV8_LockList (0x880ADA5C): replace strb r6, [r2, r1] (stack overflow >=200)
    patch_exact(
        buf, 0x880ADAB4,
        bytes.fromhex("816845f001055654"),
        bytes.fromhex("45f00105") + encode_thumb_bl(0x880ADAB8, syms["sms1500_nv8_locklist_bit"]),
        "SMS1500 NV8_LockList inline -> orr r5,#1 + bl sms1500_nv8_locklist_bit",
    )

    # 3. NV[17] packed 4-bit folder nibbles (800 B @ 0x81ACD98C = 1,500 nibbles + '15NV' migration magic)
    # Hook MMISMS_NV17_Read (0x882DB654) so legacy uint32[200] -> nibble migration runs ONCE at boot
    # in MMISMS_Init (shallow 0x20 B stack), keeping BootRead1/2 as pure 0-byte-stack leaf reads!
    patch_exact(
        buf, 0x882DB654, bytes.fromhex("10b50400"),
        encode_thumb_b_w(0x882DB654, syms["sms1500_nv17_read"]),
        "SMS1500 MMISMS_NV17_Read -> sms1500_nv17_read (safe boot migration)",
    )
    patch_exact(
        buf, 0x885EF254, bytes.fromhex("914a02eb"),
        encode_thumb_b_w(0x885EF254, syms["sms1500_nv17_set_folder"]),
        "SMS1500 MMISMS_SetNvFolderType -> sms1500_nv17_set_folder",
    )
    # Inline RAM folder write at 0x880AE838..0x880AE84B (20 B)
    patch_exact(
        buf, 0x880AE838,
        bytes.fromhex("844ac0f38241a06802eb800000f58050c0f8481c"),
        bytes.fromhex("c0f38241a068")
        + encode_thumb_bl(0x880AE83E, syms["sms1500_nv17_set_folder_ram"])
        + bytes.fromhex("00bf" * 5),
        "SMS1500 NV17 inline RAM write -> bl sms1500_nv17_set_folder_ram",
    )
    # DeleteFolder check at 0x880BF0E8..0x880BF0F3 (12 B, record_id in r5; r0..r3 dead, result -> r0 -> cbz r0)
    patch_exact(
        buf, 0x880BF0E8,
        bytes.fromhex("07eb850000f58050d0f8480c"),
        bytes.fromhex("2846")
        + encode_thumb_bl(0x880BF0EA, syms["sms1500_nv17_get_folder"])
        + bytes.fromhex("00bf" * 3),
        "SMS1500 NV17 DeleteFolder (r5) -> bl sms1500_nv17_get_folder",
    )
    # BootRead1 at 0x885D05CE..0x885D05DB (14 B, record_id in r7)
    patch_exact(
        buf, 0x885D05CE,
        bytes.fromhex("234800eb870000f5805090f8481c"),
        bytes.fromhex("3846")
        + encode_thumb_bl(0x885D05D0, syms["sms1500_nv17_get_folder"])
        + bytes.fromhex("0146" + "00bf" * 3),
        "SMS1500 NV17 BootRead1 (r7) -> bl sms1500_nv17_get_folder",
    )
    # BootRead2 at 0x885D09C2..0x885D09CF (14 B, record_id in r6)
    patch_exact(
        buf, 0x885D09C2,
        bytes.fromhex("334800eb860000f5805090f8481c"),
        bytes.fromhex("3046")
        + encode_thumb_bl(0x885D09C4, syms["sms1500_nv17_get_folder"])
        + bytes.fromhex("0146" + "00bf" * 3),
        "SMS1500 NV17 BootRead2 (r6) -> bl sms1500_nv17_get_folder",
    )

    return buf


def edit_apn_record(
    res: bytearray,
    hdr_off: int,
    exp_mnc: int,
    exp_typ: int,
    *,
    new_mnc: int | None = None,
    new_port: int | None = None,
    new_typ: int | None = None,
    field_updates: dict[int, bytes] | None = None,
    desc: str = "",
) -> None:
    w0, mcc, mnc, port, w4, typ, w6, w7 = struct.unpack_from("<8H", res, hdr_off)
    if (w0, mcc, mnc, typ) != (5, 722, exp_mnc, exp_typ):
        raise AssertionError(
            f"APN @ 0x{hdr_off:06x} mismatch: got w0={w0}, mcc={mcc}, mnc={mnc}, typ=0x{typ:04x}"
        )
    if new_mnc is not None:
        struct.pack_into("<H", res, hdr_off + 4, new_mnc)
    if new_port is not None:
        struct.pack_into("<H", res, hdr_off + 6, new_port)
    if new_typ is not None:
        struct.pack_into("<H", res, hdr_off + 10, new_typ)

    cur = hdr_off + 16
    field_spans: list[tuple[int, int]] = []
    for _ in range(8):
        ln = struct.unpack_from("<H", res, cur)[0]
        field_spans.append((cur + 2, ln))
        cur += 2 + ln

    for fi, new_raw in (field_updates or {}).items():
        data_off, cap = field_spans[fi]
        if fi == 0:
            if len(new_raw) + 2 > cap:
                raise ValueError(f"Field [0] too long @0x{hdr_off:06x}: {len(new_raw)+2} > {cap}")
            padded = new_raw.ljust(cap, b"\x00")
        else:
            if len(new_raw) + 1 > cap:
                raise ValueError(f"Field [{fi}] too long @0x{hdr_off:06x}: {len(new_raw)+1} > {cap}")
            padded = b"\x00" * cap if len(new_raw) == 0 else new_raw.ljust(cap, b"\x00")
        res[data_off : data_off + cap] = padded

    name_now = res[field_spans[0][0] : field_spans[0][0] + field_spans[0][1]].decode("utf-16-le", "ignore").rstrip("\x00")
    apn_now = res[field_spans[6][0] : field_spans[6][0] + field_spans[6][1]].decode("ascii", "ignore").rstrip("\x00")
    prx_now = res[field_spans[1][0] : field_spans[1][0] + field_spans[1][1]].decode("ascii", "ignore").rstrip("\x00")
    fin_mnc, fin_port, _, fin_typ = struct.unpack_from("<4H", res, hdr_off + 4)
    print(f"  [RES ] @0x{hdr_off:06x} MCC722 MNC={fin_mnc:<3d} typ=0x{fin_typ:04x} port={fin_port:<4d} name={name_now!r} apn={apn_now!r} proxy={prx_now!r} ({desc})")


def patch_mmi_res(g3_res: bytes, v09_res: bytes) -> bytearray:
    if len(g3_res) != EXPECTED_RES_LEN:
        raise AssertionError(f"Unexpected G3 MMIRes len: {len(g3_res)}")
    res = bytearray(g3_res)

    def ims_fields(name_txt: str) -> dict[int, bytes]:
        return {
            0: name_txt.encode("utf-16-le"),
            1: b"", 4: b"", 5: b"", 6: b"ims", 7: b"",
        }

    # 1. Argentina APNs (identical to G3_AR)
    for off, mnc in [(0x349B2E, 10), (0x34A1A4, 70), (0x34A990, 7)]:
        edit_apn_record(res, off, mnc, 0x0003, new_port=0, new_typ=0x0503,
                        field_updates=ims_fields("Movistar IMS"), desc="Movistar/Tuenti WAP -> IMS VoLTE")
    for off, mnc in [(0x34A376, 310), (0x34A560, 320), (0x34A6D8, 330)]:
        edit_apn_record(res, off, mnc, 0x0003, new_port=0, new_typ=0x0503,
                        field_updates=ims_fields("Claro IMS"), desc="Claro WAP -> IMS VoLTE")
    edit_apn_record(res, 0x349DA6, 32, 0x0000, new_port=0, field_updates={1: b""}, desc="Clear Personal Web proxy")
    for off, mnc in [(0x349ECA, 34), (0x34A850, 341)]:
        edit_apn_record(res, off, mnc, 0x0003, new_port=0, new_typ=0x0000,
                        field_updates={0: "Personal Net".encode("utf-16-le"), 1: b"", 7: b""},
                        desc="Clean Personal WAP proxy/homepage -> Net")
    edit_apn_record(res, 0x34A064, 36, 0x0003, new_mnc=341, new_port=0, new_typ=0x0503,
                    field_updates=ims_fields("Personal IMS"), desc="Repurpose MNC 36 WAP -> MNC 341 Personal IMS VoLTE")
    for off, mnc in [(0x34A102, 36), (0x34A8EE, 341)]:
        edit_apn_record(res, off, mnc, 0x0103, field_updates={6: b"mms"}, desc="Fix Personal MMS APN -> mms")

    # 2. Restore V09 'Java' UI string entries zeroed in G3 across languages + Java module
    java_res_offsets = [
        (0x1B5EEC, b"Java\x00"), (0x1BE24C, b"Java\x00"), (0x1C5DE0, b"Java\x00"),
        (0x1CE20C, b"JAVA\x00"), (0x1D93D8, b"Java\x00"), (0x1EE1E8, b"Java\x00"),
        (0x1F6854, b"Java\x00"), (0x1FEE98, b"Java\x00"), (0x208524, b"Java\x00"),
        (0x21453C, b"Java\x00"), (0x2292D4, b"Java\x00"), (0x234C70, b"Java\x00"),
        (0x23E3C4, b"Java\x00"), (0x249854, b"Java\x00"), (0x253E3C, b"Java\x00"),
        (0x25D528, b"Java\x00"), (0x2747CC, b"Java\x00"), (0x27F180, b"Java\x00"),
        (0x289790, b"Java\x00"), (0x2946B8, b"Java\x00"), (0x29EC2C, b"Java\x00"),
        (0x2A73BC, b"Java\xa0"), (0x2AFBAC, b"Java\x00"), (0x2B99FC, b"Java\x00"),
        (0x2C206C, b"Java\x00"), (0x2CCFE0, b"Java\x00"), (0x2D7550, b"Java\x00"),
        (0x2E053C, b"Java\x00"), (0xA8DDE0, b"Java\x00"),
    ]
    restored = 0
    for off, exp in java_res_offsets:
        ln = len(exp)
        if v09_res[off : off + ln] != exp:
            raise AssertionError(f"v09_res mismatch @0x{off:x}: got {v09_res[off:off+ln]!r}")
        if bytes(res[off : off + ln]) != b"\x00" * ln:
            raise AssertionError(f"g3_res expected zeros @0x{off:x}, got {bytes(res[off:off+ln])!r}")
        res[off : off + ln] = exp
        restored += 1
    print(f"  [RES ] Restored {restored} V09 'Java' string entries in mmi_res_240X320.bin")

    if len(res) != EXPECTED_RES_LEN:
        raise AssertionError("MMIRes length changed unexpectedly")
    return res


def repack_pac(base_pac: bytes, new_user: bytes, new_res: bytes, out_pac: pathlib.Path) -> None:
    hdr, file_count, orig_entries = parse_pac(base_pac)
    ent_sz = 2580
    entries_off = 2124
    out = bytearray(hdr)
    out.extend(b"\x00" * (file_count * ent_sz))
    cur_data_off = entries_off + file_count * ent_sz

    orig_sha_by_idx: dict[int, tuple[str, str]] = {}
    rep_u = rep_r = False
    for idx, (e, fname, payload) in enumerate(orig_entries):
        orig_sha_by_idx[idx] = (fname, hashlib.sha256(payload).hexdigest())
        if fname == "EXEC_USER_IMAGE.bin":
            payload = new_user
            rep_u = True
        elif fname == "mmi_res_240X320.bin":
            payload = new_res
            rep_r = True
        new_sz = len(payload)
        if new_sz > 0:
            struct.pack_into("<I", e, 1540, new_sz)
            struct.pack_into("<I", e, 1552, cur_data_off)
            cur_data_off += new_sz
            out.extend(payload)
        else:
            struct.pack_into("<I", e, 1540, 0)
            struct.pack_into("<I", e, 1552, 0)
        out[entries_off + idx * ent_sz : entries_off + (idx + 1) * ent_sz] = e

    if not (rep_u and rep_r):
        raise RuntimeError(f"Missing replacement entries: USER={rep_u}, RES={rep_r}")

    struct.pack_into("<I", out, 48, len(out))
    wcrc1 = sprd_crc16(bytes(out[:2120]))
    wcrc2 = sprd_crc16(bytes(out[2124:]))
    struct.pack_into("<HH", out, 0x848, wcrc1, wcrc2)

    out_pac.write_bytes(bytes(out))

    chk = out_pac.read_bytes()
    if struct.unpack_from("<HH", chk, 0x848) != (sprd_crc16(chk[:2120]), sprd_crc16(chk[2124:])):
        raise AssertionError("PAC CRC self-check failed")
    _, chk_cnt, chk_entries = parse_pac(chk)
    assert chk_cnt == file_count
    for idx, (_, fname, payload) in enumerate(chk_entries):
        got_sha = hashlib.sha256(payload).hexdigest()
        if fname == "EXEC_USER_IMAGE.bin":
            assert got_sha == hashlib.sha256(new_user).hexdigest()
        elif fname == "mmi_res_240X320.bin":
            assert got_sha == hashlib.sha256(new_res).hexdigest()
        else:
            exp_name, exp_sha = orig_sha_by_idx[idx]
            assert fname == exp_name and got_sha == exp_sha, f"Partition {fname} altered!"

    print(
        f"\nPAC built & verified OK: {out_pac}\n"
        f"  Size={len(chk):,} B (expected {len(base_pac):,} B) | "
        f"wCRC1=0x{wcrc1:04x}, wCRC2=0x{wcrc2:04x} | "
        f"SHA256={hashlib.sha256(chk).hexdigest()} | "
        f"{file_count - 2} untouched partitions SHA-256 identical to G3_full."
    )


def main() -> None:
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    rom1_sha_before = hashlib.sha256(ROM1_PAC_PATH.read_bytes()).hexdigest() if ROM1_PAC_PATH.exists() else None

    print("--- Compiling jar_lock.c + sms_1500.c payload ---")
    payload_bin, syms = compile_payload()

    print(f"\nReading PACs from {ZIP_PATH} & ALT from {ALT_IMAGE_PATH.name} ...")
    with zipfile.ZipFile(ZIP_PATH) as zf:
        g3_pac = zf.read(G3_FULL_PAC_IN_ZIP)
        v09_pac = zf.read(V09_STOCK_PAC_IN_ZIP)
    alt_user = ALT_IMAGE_PATH.read_bytes()

    _, _, g3_entries = parse_pac(g3_pac)
    _, _, v09_entries = parse_pac(v09_pac)
    g3_map = {name: data for _, name, data in g3_entries if data}
    v09_map = {name: data for _, name, data in v09_entries if data}

    print("\n--- Patching EXEC_USER_IMAGE.bin ---")
    new_user = patch_user_image(g3_map["EXEC_USER_IMAGE.bin"], v09_map["EXEC_USER_IMAGE.bin"], alt_user, payload_bin, syms)

    print("\n--- Patching mmi_res_240X320.bin ---")
    new_res = patch_mmi_res(g3_map["mmi_res_240X320.bin"], v09_map["mmi_res_240X320.bin"])

    OUT_USER.write_bytes(bytes(new_user))
    OUT_RES.write_bytes(bytes(new_res))

    print("\n--- Repacking & verifying PAC ---")
    repack_pac(g3_pac, bytes(new_user), bytes(new_res), OUT_PAC)

    if rom1_sha_before is not None:
        rom1_sha_after = hashlib.sha256(ROM1_PAC_PATH.read_bytes()).hexdigest()
        assert rom1_sha_before == rom1_sha_after, "ROM #1 UNIWA_V2000_G3_AR_ES.pac was modified!"
        print(f"ROM #1 verified untouched (SHA-256={rom1_sha_before[:16]}...).")


if __name__ == "__main__":
    main()
