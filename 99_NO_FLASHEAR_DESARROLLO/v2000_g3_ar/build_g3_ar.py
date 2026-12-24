"""Build custom UNIWA V2000 firmware (G3_full/V09 base) for Argentina + Spanish.

Profile:
- Base: G3_full (3_ציבורית_מלאה_בלי_בחירה.pac, V09 Stock base, Jelatine already stripped)
- Disabled: Web Browser (all 8 entrypoints/procs + Shortcut 'Internet' hidden), FM Radio (G8K1 bit 1 + FM_OpenWin2)
- Enabled/Kept: Threaded SMS, Games (MMIGM), MMS (Argentina APNs preserved/fixed), Hebrew/tools
- Argentina VoLTE: Disable IMS whitelist (V1), default & reset VoLTE ON (V2, V3), MCC 722 IMS/Net/MMS APNs (V4), NO PDP firewall
- Language: Default & factory reset Spanish (0x0c) + restore full V09 Stock language list (revert 7 G3 English/Hebrew-only filters)
"""

from __future__ import annotations

import hashlib
import pathlib
import struct
import zipfile

ROOT = pathlib.Path(__file__).resolve().parent
OUT_DIR = ROOT / "out"
OUT_PAC = OUT_DIR / "UNIWA_V2000_G3_AR_ES.pac"
OUT_USER = OUT_DIR / "EXEC_USER_IMAGE_G3_AR.bin"
OUT_RES = OUT_DIR / "mmi_res_240X320_G3_AR.bin"

ZIP_PATH = pathlib.Path(r"C:\Users\israe\Downloads\UNIWA-20261211T062001Z-1-001.zip")
G3_FULL_PAC_IN_ZIP = "UNIWA/גרסה שלישית/3_ציבורית_מלאה_בלי_בחירה.pac"
V09_STOCK_PAC_IN_ZIP = "UNIWA/קושחות מקוריות/2/CT16S_LS01_240X320_B28B_V2000_IPS_V09_05202026.pac"

BASE = 0x88000000
EXPECTED_USER_LEN = 16_773_120
EXPECTED_RES_LEN = 15_491_312

G8K1_RELOC_VA = 0x88E68100  # inside stripped Jelatine region (0x88e68000..0x88ea2fff all zeros in G3_full)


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
    print(f"  [USER] 0x{va:08x} ({len(replacement):2d}B) {desc}: {expected.hex()} -> {replacement.hex()}")


def patch_user_image(g3_user: bytes, v09_user: bytes) -> bytearray:
    if len(g3_user) != EXPECTED_USER_LEN:
        raise AssertionError(f"Unexpected G3 UserImg len: {len(g3_user)}")
    buf = bytearray(g3_user)

    # Verify Jelatine region is already completely stripped in G3_full (up to 0x88ea2f00)
    if any(buf[0x88E68000 - BASE : 0x88EA2F00 - BASE]):
        raise AssertionError("Expected 0x88e68000..0x88ea2eff to be all-zero in G3_full")

    ret0_thumb = bytes.fromhex("00207047")  # movs r0, #0; bx lr

    # 1. FM Radio disabled (G8K1 bit 1 = 0x0002 + FM_OpenWin2 RET0)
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

    # 3. Relocate G8K1 filter table (0x88fed500, 76 entries) to 0x88e68100 and hide Shortcut 'Internet' (0x000c00c9) via bit 1
    old_tbl_off = 0x88FED500 - BASE
    entries_76 = buf[old_tbl_off : old_tbl_off + 76 * 12]
    sentinel = buf[old_tbl_off + 76 * 12 : old_tbl_off + 77 * 12]
    if sentinel != b"\x00" * 12:
        raise AssertionError(f"Expected G8K1 table sentinel at entry 76, got {sentinel.hex()}")
    extra_entries = struct.pack(
        "<6I3I",
        0x881449FC, 0x000C00C9, 0x00000002,
        0x88144A18, 0x000C00C9, 0x00000002,
        0, 0, 0,
    )
    reloc_bytes = bytes(entries_76) + extra_entries
    reloc_off = G8K1_RELOC_VA - BASE
    if any(buf[reloc_off : reloc_off + len(reloc_bytes)]):
        raise AssertionError("Relocation target 0x88e68100 is not empty zeros")
    buf[reloc_off : reloc_off + len(reloc_bytes)] = reloc_bytes
    patch_exact(
        buf,
        0x88E51CFC,
        struct.pack("<I", 0x88FED500),
        struct.pack("<I", G8K1_RELOC_VA),
        "Redirect G8K1 menu filter table -> 0x88e68100 (+hide Shortcut Internet 0x000c00c9)",
    )

    # 4. VoLTE Argentina (V1-V3, NO PDP firewall)
    patch_exact(buf, 0x88AE36D0, bytes.fromhex("38b57a4c"), ret0_thumb, "V1 MMIENG_IsImsWhiteListOpen -> RET0")
    patch_exact(buf, 0x880B2B2E, bytes.fromhex("0024"), bytes.fromhex("0124"), "V2 Default VoLTE ON (movs r4, #1)")
    patch_exact(buf, 0x880B3424, bytes.fromhex("0020"), bytes.fromhex("0120"), "V3 Reset VoLTE ON (movs r0, #1)")

    # 5. Spanish (0x0c) default & fallback across boot, NV fallback, and factory reset
    patch_exact(buf, 0x880B27DE, bytes.fromhex("1620"), bytes.fromhex("0c20"), "B1 Default language -> Spanish (0x0c)")
    patch_exact(buf, 0x880B3232, bytes.fromhex("1624"), bytes.fromhex("0c24"), "I4 Factory reset language -> Spanish (0x0c)")
    patch_exact(buf, 0x88E67FBA, bytes.fromhex("1620"), bytes.fromhex("0c20"), "G3 NV 0x20005 missing fallback -> Spanish (0x0c)")
    patch_exact(buf, 0x880B3FD2, bytes.fromhex("0120"), bytes.fromhex("0c20"), "Boot lang==0 fallback -> Spanish (0x0c)")

    # 6. Restore full V09 Stock language list (revert G3 English/Hebrew-only restrictions)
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
    """Edit an MMIRes APN record strictly in-place without changing any field length."""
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
            # UTF-16LE name requires NUL terminator (2 zero bytes)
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


def patch_mmi_res(g3_res: bytes) -> bytearray:
    if len(g3_res) != EXPECTED_RES_LEN:
        raise AssertionError(f"Unexpected G3 MMIRes len: {len(g3_res)}")
    res = bytearray(g3_res)

    def ims_fields(name_txt: str) -> dict[int, bytes]:
        return {
            0: name_txt.encode("utf-16-le"),
            1: b"",      # proxy empty
            4: b"",      # user empty
            5: b"",      # pass empty
            6: b"ims",   # APN = ims
            7: b"",      # homepage empty
        }

    # Movistar / Tuenti (MNC 10, 70, 7): convert WAP -> IMS; keep Net & Movistar MMS intact
    for off, mnc in [(0x349B2E, 10), (0x34A1A4, 70), (0x34A990, 7)]:
        edit_apn_record(
            res, off, mnc, 0x0003,
            new_port=0, new_typ=0x0503,
            field_updates=ims_fields("Movistar IMS"),
            desc="Movistar/Tuenti WAP -> IMS VoLTE",
        )

    # Claro (MNC 310, 320, 330): convert WAP -> IMS; keep Claro Net (31, 310) & Claro MMS (31, 310, 320, 330) intact
    for off, mnc in [(0x34A376, 310), (0x34A560, 320), (0x34A6D8, 330)]:
        edit_apn_record(
            res, off, mnc, 0x0003,
            new_port=0, new_typ=0x0503,
            field_updates=ims_fields("Claro IMS"),
            desc="Claro WAP -> IMS VoLTE",
        )

    # Personal (MNC 32, 34, 341, 36):
    # - 0x349da6 (MNC 32, AR-Personal Web): clear WAP proxy 172.16.0.20
    edit_apn_record(
        res, 0x349DA6, 32, 0x0000,
        new_port=0,
        field_updates={1: b""},
        desc="Clear Personal Web proxy",
    )
    # - 0x349eca (MNC 34) & 0x34a850 (MNC 341): convert Personal wap -> clean Personal Net
    for off, mnc in [(0x349ECA, 34), (0x34A850, 341)]:
        edit_apn_record(
            res, off, mnc, 0x0003,
            new_port=0, new_typ=0x0000,
            field_updates={0: "Personal Net".encode("utf-16-le"), 1: b"", 7: b""},
            desc="Clean Personal WAP proxy/homepage -> Net",
        )
    # - 0x34a064 (unused MNC 36 Personal wap): repurpose in-place -> MNC 341 Personal IMS!
    edit_apn_record(
        res, 0x34A064, 36, 0x0003,
        new_mnc=341, new_port=0, new_typ=0x0503,
        field_updates=ims_fields("Personal IMS"),
        desc="Repurpose MNC 36 WAP -> MNC 341 Personal IMS VoLTE",
    )
    # - Fix Personal MMS wrong stock APN ('mms.gprs.unifon.com.ar' -> 'mms') on MNC 36 & MNC 341
    for off, mnc in [(0x34A102, 36), (0x34A8EE, 341)]:
        edit_apn_record(
            res, off, mnc, 0x0103,
            field_updates={6: b"mms"},
            desc="Fix Personal MMS APN -> mms",
        )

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

    # Post-write integrity & SHA-256 verification of every partition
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
        f"{file_count - 2} untouched partitions SHA-256 identical to G3_full."
    )


def main() -> None:
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    print(f"Reading PACs from {ZIP_PATH} ...")
    with zipfile.ZipFile(ZIP_PATH) as zf:
        g3_pac = zf.read(G3_FULL_PAC_IN_ZIP)
        v09_pac = zf.read(V09_STOCK_PAC_IN_ZIP)

    _, _, g3_entries = parse_pac(g3_pac)
    _, _, v09_entries = parse_pac(v09_pac)

    g3_map = {name: data for _, name, data in g3_entries if data}
    v09_map = {name: data for _, name, data in v09_entries if data}

    print("\n--- Patching EXEC_USER_IMAGE.bin ---")
    new_user = patch_user_image(g3_map["EXEC_USER_IMAGE.bin"], v09_map["EXEC_USER_IMAGE.bin"])

    print("\n--- Patching mmi_res_240X320.bin ---")
    new_res = patch_mmi_res(g3_map["mmi_res_240X320.bin"])

    OUT_USER.write_bytes(bytes(new_user))
    OUT_RES.write_bytes(bytes(new_res))

    print("\n--- Repacking & verifying PAC ---")
    repack_pac(g3_pac, bytes(new_user), bytes(new_res), OUT_PAC)


if __name__ == "__main__":
    main()
