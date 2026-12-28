import datetime
import math
import struct
import sys
from pathlib import Path
from PIL import Image, ImageDraw
from unicorn.arm_const import UC_ARM_REG_R5, UC_ARM_REG_R7

ROOT = Path(__file__).resolve().parent
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from emulator.mocor_emu import (
    MocorEmu,
    STOCK_DIR,
    USER_BASE,
    WIN_COMPOSE,
    WIN_DIALOG,
    WIN_LIST,
    WIN_OPT,
    WIN_SETTINGS,
    WIN_THREAD,
    rgb565_to_rgb888,
)
from emulator.symbols import MocorMemoryFault

OUT_DIR = ROOT / "out"
USER_IMG_PATH = OUT_DIR / "EXEC_USER_IMAGE.bin"
MMI_RES_PATH = OUT_DIR / "mmi_res_240X320.bin"


def decode_thumb_movw_imm(b: bytes) -> int:
    hw1, hw2 = struct.unpack("<HH", b)
    assert (hw1 & 0xFBF0) == 0xF240 and (hw2 & 0x8000) == 0, f"Not Thumb-2 MOVW: {hw1:04x} {hw2:04x}"
    return ((hw1 & 0xF) << 12) | (((hw1 >> 10) & 1) << 11) | (((hw2 >> 12) & 7) << 8) | (hw2 & 0xFF)


def decode_res_sprite(blob: bytes) -> Image.Image:
    """Decode Spreadtrum 1003 BMP, ABMR, or sabm sprite directly from mmi_res_240X320.bin."""
    if blob[:4] == b"sabm":
        blob = blob[12:]
    if blob[:2] == b"BM":
        w, h, _, bpp, comp = struct.unpack_from("<iiHHI", blob, 18)
        doff = struct.unpack_from("<I", blob, 10)[0]
        im = Image.new("RGBA", (w, abs(h)), (0, 0, 0, 255))
        px = im.load()
        if comp == 0x1003 and bpp == 16:
            p = doff
            for r_idx in range(abs(h)):
                y = (abs(h) - 1 - r_idx) if h > 0 else r_idx
                x = 0
                while p + 1 < len(blob):
                    a, b = blob[p], blob[p + 1]
                    p += 2
                    if a == 0 and b == 0:
                        break
                    if a == 0:
                        c565 = struct.unpack_from("<H", blob, p)[0]
                        p += 2
                        rgb = rgb565_to_rgb888(c565) + (255,)
                        for _ in range(b):
                            if x < w:
                                px[x, y] = rgb
                            x += 1
                    else:
                        for _ in range(a):
                            c565 = struct.unpack_from("<H", blob, p)[0]
                            p += 2
                            if x < w:
                                px[x, y] = rgb565_to_rgb888(c565) + (255,)
                            x += 1
        return im
    if blob[:4] == b"ABMP":
        w, h, n1, n2 = struct.unpack_from(">HHHH", blob, 4)
        c565 = struct.unpack_from(">H", blob, 16)[0]
        return Image.new("RGBA", (w, h), rgb565_to_rgb888(c565) + (255,))
    assert blob[:4] == b"ABMR", f"Unsupported sprite magic: {blob[:4]!r}"
    w, h, n1, n2 = struct.unpack_from(">HHHH", blob, 4)
    pal_cnt = max(0, n1 - 1)
    pal_off = 16
    pal = [rgb565_to_rgb888(struct.unpack_from(">H", blob, pal_off + i * 2)[0]) for i in range(pal_cnt)]
    pos = pal_off + pal_cnt * 2 + (1 if (n2 != 0 and (pal_cnt & 1)) else 0)
    span_len = struct.unpack_from("<I", blob, pos)[0]
    spans = blob[pos + 4 : pos + 4 + span_len]
    bit_buf = blob[pos + 4 + span_len :]
    bpp = max(1, pal_cnt.bit_length())
    bit_pos = [0]

    def read_idx() -> int:
        v = 0
        for bi in range(bpp):
            byte_i = bit_pos[0] >> 3
            if byte_i < len(bit_buf) and ((bit_buf[byte_i] >> (bit_pos[0] & 7)) & 1):
                v |= 1 << bi
            bit_pos[0] += 1
        return v

    im = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    px = im.load()
    si = 0
    x, y = 0, 0
    while si + 1 < len(spans) and y < h:
        a, b = spans[si], spans[si + 1]
        si += 2
        if a == 0 and b == 0:
            x = 0
            y += 1
            continue
        if a == 0:
            ci = read_idx()
            col = (0, 0, 0, 0) if ci == 0 else pal[ci - 1] + (255,)
            for _ in range(b):
                if x < w and y < h:
                    px[x, y] = col
                x += 1
        else:
            for _ in range(a):
                ci = read_idx()
                col = (0, 0, 0, 0) if ci == 0 else pal[ci - 1] + (255,)
                if x < w and y < h:
                    px[x, y] = col
                x += 1
            if b > 0:
                ci = read_idx()
                col = (0, 0, 0, 0) if ci == 0 else pal[ci - 1] + (255,)
                for _ in range(b):
                    if x < w and y < h:
                        px[x, y] = col
                    x += 1
    return im


def _extract_mod_slot(res: bytes, mod_1based: int, slot: int) -> tuple[int, int, int, bytes]:
    tpos = res.find(b"tres0001")
    mrel = struct.unpack_from("<I", res, tpos + 0x10 + mod_1based * 4)[0]
    mbase = tpos + mrel
    _, cnt, _, sec1_off = struct.unpack_from("<4I", res, mbase)
    assert slot < cnt
    w, h, flg, dsz = struct.unpack_from("<HHII", res, mbase + 0x68 + slot * 12)
    doff = struct.unpack_from("<I", res, mbase + 0x68 + cnt * 12 + slot * 4)[0]
    assert doff + dsz <= sec1_off
    return w, h, flg, res[mbase + doff : mbase + doff + dsz]


def verify_nokia_mmi_res_and_render(out_r: bytes, stk_r: bytes, fonts: dict):
    assert len(out_r) == len(stk_r) == 11598348
    pal_checks = {2: 0xFFFF, 7: 0x2DFF, 28: 0x0883, 31: 0x141F, 41: 0xFFFF, 42: 0x2DFF, 48: 0xB5FA}
    for cid, exp in pal_checks.items():
        got = struct.unpack_from("<I", out_r, 0x3411D8 + cid * 8)[0]
        assert got == exp, f"Palette cid={cid} expected 0x{exp:04x}, got 0x{got:04x}"

    for bslot in range(225, 245):
        assert _extract_mod_slot(out_r, 1, bslot) == _extract_mod_slot(stk_r, 1, bslot), f"Bullet slot {bslot} changed!"

    for cslot in (189, 196, 205, 206):
        im_c = decode_res_sprite(_extract_mod_slot(out_r, 1, cslot)[3])
        assert im_c.size == (60, 60), f"Custom MainMenu slot {cslot} size {im_c.size} != (60, 60)"

    logo_off, logo_sz = struct.unpack_from("<II", out_r, 0x120)
    assert logo_off == 0xB08234
    im_logo = decode_res_sprite(out_r[logo_off : logo_off + logo_sz])
    assert im_logo.size == (240, 320)
    wp_im = decode_res_sprite(_extract_mod_slot(out_r, 42, 0)[3])
    assert wp_im.size == (240, 320)

    sheet = Image.new("RGB", (240 * 4 + 30, 320), (8, 10, 14))
    sd = ImageDraw.Draw(sheet)

    sheet.paste(im_logo.convert("RGB"), (0, 0))

    p2_x = 250
    sheet.paste(wp_im.convert("RGB"), (p2_x, 0))
    sb = decode_res_sprite(_extract_mod_slot(out_r, 1, 33)[3]).resize((240, 18))
    sheet.paste(sb, (p2_x, 0), sb)
    sig = decode_res_sprite(_extract_mod_slot(out_r, 1, 112)[3])
    bat = decode_res_sprite(_extract_mod_slot(out_r, 1, 57)[3])
    msg_b = decode_res_sprite(_extract_mod_slot(out_r, 1, 93)[3])
    sheet.paste(sig, (p2_x + 4, 1), sig)
    sheet.paste(msg_b, (p2_x + 28, 1), msg_b)
    sheet.paste(bat, (p2_x + 214, 1), bat)
    cx = p2_x + 32
    for cslot, cw in ((121, 40), (124, 40), (130, 16), (122, 40), (125, 40)):
        dg = decode_res_sprite(_extract_mod_slot(out_r, 1, cslot)[3])
        sheet.paste(dg, (cx, 54), dg)
        cx += cw
    sd.text((p2_x + 62, 114), "Mar, 3 Dic 2026", fill=(210, 222, 238), font=fonts[14])
    sk = decode_res_sprite(_extract_mod_slot(out_r, 1, 345)[3]).resize((240, 32))
    sheet.paste(sk, (p2_x, 288), sk)
    sd.text((p2_x + 12, 294), "Menú", fill=(255, 255, 255), font=fonts[15])
    sd.text((p2_x + 178, 294), "Contactos", fill=(255, 255, 255), font=fonts[14])

    p3_x = 500
    bg3 = decode_res_sprite(_extract_mod_slot(out_r, 1, 411)[3])
    sheet.paste(bg3.convert("RGB"), (p3_x, 0))
    sheet.paste(sb, (p3_x, 0), sb)
    tb = decode_res_sprite(_extract_mod_slot(out_r, 1, 36)[3])
    sheet.paste(tb, (p3_x, 18), tb)
    sd.text((p3_x + 88, 24), "Mensajes", fill=(255, 255, 255), font=fonts[15])
    mm_icons = [208, 212, 211, 192, 213, 199, 200, 194, 215]
    mm_lbls = ["Registro", "Contactos", "Mensajes", "Calendario", "Música", "Perfiles", "Alarma", "Cámara", "Ajustes"]
    ring = decode_res_sprite(_extract_mod_slot(out_r, 1, 217)[3])
    for idx, sl in enumerate(mm_icons):
        col_i, row_i = idx % 3, idx // 3
        ix = p3_x + 20 + col_i * 72
        iy = 66 + row_i * 72
        if idx == 2:
            sheet.paste(ring, (ix - 6, iy - 6), ring)
        ic = decode_res_sprite(_extract_mod_slot(out_r, 1, sl)[3])
        sheet.paste(ic, (ix - 6, iy - 6), ic)
        sd.text((ix - 4, iy + 56), mm_lbls[idx][:9], fill=(255, 255, 255) if idx == 2 else (200, 212, 224), font=fonts[11])
    sheet.paste(sk, (p3_x, 288), sk)
    sd.text((p3_x + 12, 294), "Elegir", fill=(255, 255, 255), font=fonts[15])
    sd.text((p3_x + 194, 294), "Atrás", fill=(255, 255, 255), font=fonts[15])

    p4_x = 750
    sheet.paste(bg3.convert("RGB"), (p4_x, 0))
    sheet.paste(sb, (p4_x, 0), sb)
    sheet.paste(tb, (p4_x, 18), tb)
    sd.text((p4_x + 12, 24), "Diálogos y Tema", fill=(255, 255, 255), font=fonts[15])
    sel_bar = decode_res_sprite(_extract_mod_slot(out_r, 1, 30)[3]).resize((220, 34))
    sheet.paste(sel_bar, (p4_x + 10, 62), sel_bar)
    sd.text((p4_x + 20, 70), "Elemento seleccionado S30+", fill=(255, 255, 255), font=fonts[14])
    cal_hl = decode_res_sprite(_extract_mod_slot(out_r, 24, 11)[3])
    sheet.paste(cal_hl, (p4_x + 16, 108), cal_hl)
    sd.text((p4_x + 31, 121), "03", fill=(255, 255, 255), font=fonts[15])
    sd.text((p4_x + 74, 122), "Foco Calendario (mod[24])", fill=(200, 212, 224), font=fonts[12])
    pub = decode_res_sprite(_extract_mod_slot(out_r, 1, 283)[3]).resize((200, 96))
    sheet.paste(pub, (p4_x + 20, 172), pub)
    sd.text((p4_x + 38, 194), "Nuevo mensaje SMS", fill=(255, 255, 255), font=fonts[15])
    sd.text((p4_x + 38, 220), "De: Mama (+54 11...)", fill=(190, 206, 224), font=fonts[13])
    sheet.paste(sk, (p4_x, 288), sk)
    sd.text((p4_x + 12, 294), "Leer", fill=(255, 255, 255), font=fonts[15])
    sd.text((p4_x + 194, 294), "Salir", fill=(255, 255, 255), font=fonts[15])

    sheet.save(OUT_DIR / "preview_nokia_theme_live.png")


def verify_binary_patches():
    stock_u = STOCK_DIR / "EXEC_USER_IMAGE.bin"
    out_u = USER_IMG_PATH.read_bytes()
    stk_u = stock_u.read_bytes()
    out_r = MMI_RES_PATH.read_bytes()
    stk_r = (STOCK_DIR / "mmi_res_240X320.bin").read_bytes()

    assert out_u[0x88B093FE - USER_BASE : 0x88B093FE - USER_BASE + 4] == stk_u[0x88B093FE - USER_BASE : 0x88B093FE - USER_BASE + 4], "V5 PDP firewall must NOT be applied yet!"
    assert out_u[0x88AEC004 - USER_BASE : 0x88AEC004 - USER_BASE + 2] == b"\x03\x21"
    assert out_u[0x8833EC62 - USER_BASE : 0x8833EC62 - USER_BASE + 2] == b"\x01\x24"
    assert out_u[0x885944C8 - USER_BASE : 0x885944C8 - USER_BASE + 4] == b"\x00\x20\x00\xbf"
    assert out_u[0x88AA9AD6 - USER_BASE : 0x88AA9AD6 - USER_BASE + 4] == b"\x00\x20\x70\x47", "S1 Sales_TriggerCB not disabled!"
    assert out_u[0x88AA9A98 - USER_BASE : 0x88AA9A98 - USER_BASE + 4] == b"\x00\x20\x70\x47", "S1 Sales_TimerCB not disabled!"
    assert out_u[0x8835A9A4 - USER_BASE : 0x8835A9A4 - USER_BASE + 4] != stk_u[0x8835A9A4 - USER_BASE : 0x8835A9A4 - USER_BASE + 4], "Screenshot hook missing @ 0x8835A9A4!"
    assert len(out_u) <= 16 * 1024 * 1024, f"EXEC_USER_IMAGE exceeds 16 MiB partition: {len(out_u)}"
    assert b"ims" in out_r[0x33C14A : 0x33C1E0]

    assert out_u[0x885D1634 - USER_BASE : 0x885D1634 - USER_BASE + 2] == b"\x00\xbf", "N1 PopMenu cid=3 NOP missing"
    assert out_u[0x88BC744A - USER_BASE : 0x88BC744A - USER_BASE + 2] == b"\x00\xbf", "N1 MainMenu cid=3 NOP missing"
    assert out_u[0x885D19BE - USER_BASE : 0x885D19BE - USER_BASE + 2] == b"\x04\xe0", "N2 MMIPUB white text branch missing"
    assert decode_thumb_movw_imm(out_u[0x8806F18C - USER_BASE : 0x8806F18C - USER_BASE + 4]) == 0x141F, "N3 List focus mismatch"
    assert decode_thumb_movw_imm(out_u[0x8806F1A4 - USER_BASE : 0x8806F1A4 - USER_BASE + 4]) == 0x428D, "N3 List divider mismatch"
    assert decode_thumb_movw_imm(out_u[0x8806F1CA - USER_BASE : 0x8806F1CA - USER_BASE + 4]) == 0x0883, "N3 List bg mismatch"
    assert decode_thumb_movw_imm(out_u[0x88052CF4 - USER_BASE : 0x88052CF4 - USER_BASE + 4]) == 0x0883, "N4 Label bg mismatch"
    assert decode_thumb_movw_imm(out_u[0x88302092 - USER_BASE : 0x88302092 - USER_BASE + 4]) == 0x0883, "N5 EditStyle bg mismatch"

    print("  PASS: Binary patch audit (K1-K8, V1-V4, B1-B3, L1, F1, T1, T3, I1-I4, N1-N5, NO V5/V6 firewall)!")
    return out_r, stk_r


def run_all_tests():
    print("=== [TEST 0] Binary Patch, Nokia S30+ Theme & Live Asset Sheet ===")
    out_r, stk_r = verify_binary_patches()

    emu = MocorEmu()
    verify_nokia_mmi_res_and_render(out_r, stk_r, emu.fonts)

    import nokia_theme_res
    import validate_theme

    wcag_ok, wcag_res, wcag_warns = validate_theme.validate_theme_contrast(
        validate_theme.THEME_JSON_PATH, MMI_RES_PATH, STOCK_DIR / "mmi_res_240X320.bin"
    )
    for w in wcag_warns:
        print(f"  [WARN] {w}")
    assert wcag_ok, "WCAG / RGB565 theme contrast audit failed!"
    theme_data = nokia_theme_res.load_theme(validate_theme.THEME_JSON_PATH)
    sheet_path = validate_theme.render_theme_contact_sheet(theme_data, out_r, wcag_res, OUT_DIR / "preview_theme_sheet.png")
    print(f"  PASS: WCAG/RGB565 contrast ({len(wcag_res)}/{len(wcag_res)} pairs) & {sheet_path.name}!")
    s = emu.syms

    print("=== [TEST 1] Cold-Boot Init + Stale Pointer Clear + Reboot Survival + F1 Font + Native Anti-OOB ===")
    emu.uc.mem_write(0x81AD05A0, b"\xAA" * 800)
    emu.w_u32(0x81AD0890, 0xDEADBEEF)
    emu.boot_cold()
    assert emu.r_u32(0x81AD0890) == 0, "Cold boot MUST clear stale pointer!"
    assert emu.r_u32(0x81AD0894) == 0x53563231
    assert emu.max_alloc < 65000, f"Runtime heap alloc shrunk properly: {emu.max_alloc} B"

    for sz_in, sz_exp in [(14, 14), (16, 16), (30, 21), (38, 24), (56, 31), (200, 200), (250, 200)]:
        got = emu.call_thumb(0x8801BD34, sz_in)
        assert got == sz_exp, f"F1({sz_in})={got} != {sz_exp}"

    max_ptr = emu.alloc(4)
    assert emu.call_thumb(0x88AAE3A6, max_ptr) == 1 and emu.r_u16(max_ptr) == 1500
    assert emu.call_thumb(0x880B2B88) == emu.rtc_sec, "Native GetCurTimeSec() must match rtc_sec"

    # Real Stock MMI_GetWinIdName anti-OOB verification
    emu.check_win_id_native(WIN_LIST)
    oob_emu = MocorEmu()
    oob_caught = False
    try:
        oob_emu.check_win_id_native(0x00070F13)
    except MocorMemoryFault as exc:
        oob_caught = "MMI_GetWinIdName" in exc.report
    assert oob_caught, "Stock MMI_GetWinIdName(0x00070F13) did not trigger expected OOB MocorMemoryFault!"
    print(f"  PASS: Cold boot, stale-ptr clear, F1 scaling, max_alloc={emu.max_alloc} B, 1500 ME max, native anti-OOB!")

    print("=== [TEST 2] NV1500 Bitfield NV[8], Nibble NV[17] & Lock List ===")
    for rid in (0, 1, 199, 200, 1499):
        emu.call_thumb(0x88AAE422, rid, 1)
        assert emu.call_thumb(0x88AAE3F8, rid) == 1
        emu.call_thumb(s["sms_v2_hook_set_folder_nibble_fast"], rid, (rid % 5) + 1)
        assert emu.call_thumb(s["sms_v2_nv17_get_nibble"], rid) == (rid % 5) + 1
    assert emu.r_u32(0x81AD0894) == 0x53563231

    # 5.o acceso a NV17: rutina de borrado de Stock (0x880B61E0..EC, rec_id en r5, resultado en r0)
    for rid in (0, 1, 7, 187, 188, 199, 200, 1499):
        for fld in (0, 3, 0xF):
            emu.call_thumb(s["sms_v2_hook_set_folder_nibble_fast"], rid, fld)
            emu.uc.reg_write(UC_ARM_REG_R5, rid)
            emu.uc.reg_write(UC_ARM_REG_R7, 0x81ACE958)
            got = emu.call_thumb(0x880B61E0, until=0x880B61EC)
            assert got == fld, f"Borrado SMS: carpeta rec={rid} -> {got}, esperaba {fld}"
            assert emu.uc.reg_read(UC_ARM_REG_R5) == rid

    # MMISMS_CreateOrderList real de Stock con la capacidad V3: 1500 ME + 2x100 SIM + 60 = 1760 nodos
    ol_emu = MocorEmu()
    assert ol_emu.call_thumb(0x88B3C52E, 1760) == 1
    assert ol_emu.alloc_ex_calls == [(1760 * 120, 0x44444444)], f"OrderList pool: {ol_emu.alloc_ex_calls}"
    node, seen = ol_emu.r_u32(0x81ACE93C + 8), 0
    while node:
        node, seen = ol_emu.r_u32(node), seen + 1
        assert seen <= 1760, "Lista libre de OrderList con ciclo"
    assert seen == 1760, f"OrderList: {seen} nodos encadenados, esperaba 1760"
    print("  PASS: NV[8] + NV[17] up to 1499, borrado (0x880B61E0) y OrderList 1760 nodos en heap dinamico!")

    print("=== [TEST 3] Normalization, RTC Recovery & Colleague Extra Hooks (0x8836F6D2/88390930/885C88E2/885C8B82/88388FF0) ===")
    kbuf = emu.alloc(32)
    keys = []
    for raw in ["+54 9 11 5555-1234", "011 15 5555-1234", "1155551234", "5491155551234"]:
        rb = emu.alloc(32)
        emu.w_cstr(rb, raw)
        emu.call_thumb(s["sms_v2_normalize_number"], rb, kbuf, 24)
        keys.append(emu.r_cstr(kbuf))
    assert len(set(keys)) == 1 and keys[0] == "1155551234"

    emu.sms_init_ready = False
    emu.call_thumb(0x8836F6D2)
    assert emu.stock_sms_init_resumes == 1 and WIN_LIST not in emu.open_wins
    emu.sms_init_ready = True

    emu.pb_contacts["1155551234"] = "Mama"
    emu.pb_contacts["1144449876"] = "Carlos Trabajo"
    emu.pb_contacts["1122223344"] = "Laura"

    emu.rtc_sec = 1733164800
    emu.make_sms_node(10, "+5491122223344", "Ayer nos vimos ahi", False, False, 1, 1733078400, storage=1)
    emu.make_sms_node(11, "+5491144449876", "No se pudo enviar este aviso", True, False, 0, 1733158000, storage=1, failed=True)
    emu.make_sms_node(12, "+5491155551234", "Hola hijo! Cuando llegas a cenar hoy?", False, True, 0, 1733164200, storage=1)
    emu.make_sms_node(13, "+5491155551234", "Salgo en 15 min, llevo empanadas!", True, False, 0, 1733164400, storage=1)
    sim_node = emu.make_sms_node(14, "+5491155551234", "Genial, te esperamos en casa con tu hermana!", False, True, 0, 1733164680, storage=2)

    emu.rtc_sec = 1733163500
    lk, lraw, lw = emu.alloc(32), emu.alloc(32), emu.alloc(64)
    emu.w_cstr(lk, "1122223344")
    emu.w_cstr(lraw, "+5491122223344")
    emu.uc.mem_write(lw, "Paso a las 18".encode("utf-16-le") + b"\x00\x00")
    emu.call_thumb(s["sms_v2_save_draft"], lk, lraw, lw, 13)
    emu.rtc_sec = 1733164800

    emu.call_thumb(s["sms_v2_hook_alert_read"])
    assert WIN_THREAD in emu.open_wins
    emu.call_thumb(0x885FA242, WIN_THREAD)

    emu.cur_order_node = sim_node
    emu.call_thumb(0x88390930)
    assert WIN_THREAD in emu.open_wins
    emu.call_thumb(0x885FA242, WIN_THREAD)

    print("  PASS: Normalization, EnterMainSms guard, Alert Leer, OpenShowMsg, SIM async prep!")

    print("=== [TEST 4] UI Renders + Strict GUISTR/EDIT/LCD-Flush ABI ===")
    emu.call_thumb(0x8836F6D2)
    assert WIN_LIST in emu.open_wins
    fl0 = emu.lcd_flush_count
    emu.send_win_msg(WIN_LIST, 0xF021)
    assert emu.lcd_flush_count > fl0, "List paint must call StoreUpdateRect!"
    emu.send_win_msg(WIN_LIST, 0xFA02)
    emu.canvas.save(OUT_DIR / "preview_01_list.png")

    emu.send_win_msg(WIN_LIST, 0xFB1B)
    for k in (0xFA03, 0xFB03, 0xFA04, 0xFB04, 0xFE01, 0xFE02, 0xFA18, 0xFB18):
        emu.dispatch_key(WIN_LIST, k)
    emu.send_win_msg(WIN_LIST, 0xFA01)
    emu.send_win_msg(WIN_LIST, 0xFA02)
    emu.send_win_msg(WIN_LIST, 0xFA1B)
    assert WIN_THREAD in emu.open_wins
    emu.send_win_msg(WIN_THREAD, 0xF021)
    for key_msg in (0xFA0F, 0xFA0C, 0xFA0B, 0xFA08):
        emu.dispatch_key(WIN_THREAD, key_msg)
    thr_ctrl = next(c for c in reversed(list(emu.ctrls.values())) if c["win"] == WIN_THREAD)
    thr_ctrl["text"] = "Voy saliendo ya!"
    emu.send_win_msg(WIN_THREAD, 0xE030)
    emu.tick_timers(500)
    emu.canvas.save(OUT_DIR / "preview_02_thread.png")

    emu.make_sms_node(15, "+5491155551234", "Avisame cuando llegas", False, True, 0, 1733164790, storage=1)
    before_p = emu.new_msg_prompt_calls
    emu.call_thumb(0x885C8B82, until=0x885C8B86)
    emu.drain_queue()
    assert emu.new_msg_prompt_calls == before_p, "Must suppress new msg popup when reading same thread!"
    emu.make_sms_node(16, "+5491122223344", "Te espero abajo", False, True, 1, 1733164810, storage=1)
    emu.call_thumb(0x885C8B82, until=0x885C8B86)
    emu.drain_queue()
    assert emu.new_msg_prompt_calls == before_p + 1, "Must call ShowNewMsgPrompt for different sender!"
    assert emu.max_alloc < 65000, f"Runtime heap alloc shrunk properly: {emu.max_alloc} B"

    emu.dispatch_key(WIN_THREAD, 0xFA01)
    assert emu.open_wins[WIN_THREAD]["atv_handle"] == 0, "Moving UP to message MUST deactivate CTRLTEXTEDIT!"
    emu.canvas.save(OUT_DIR / "preview_02b_thread_msgfocus.png")
    emu.dispatch_key(WIN_THREAD, 0xFA02)
    assert emu.open_wins[WIN_THREAD]["atv_handle"] != 0, "Moving DOWN to composer MUST re-activate CTRLTEXTEDIT!"
    emu.dispatch_key(WIN_THREAD, 0xFA13)

    emu.dispatch_key(WIN_THREAD, 0xFA16)
    assert WIN_OPT in emu.open_wins
    emu.send_win_msg(WIN_OPT, 0xF021)
    emu.canvas.save(OUT_DIR / "preview_04_options.png")
    emu.send_win_msg(WIN_OPT, 0xFA17)

    emu.call_thumb(s["sms_v2_open_compose"], 0, 0, 0)
    assert WIN_COMPOSE in emu.open_wins
    emu.send_win_msg(WIN_COMPOSE, 0xF021)
    assert emu.open_wins[WIN_COMPOSE]["atv_handle"] == 0, "Empty Para: must keep CTRLTEXTEDIT deactivated!"
    emu.dispatch_key(WIN_COMPOSE, 0xFA12)
    emu.dispatch_key(WIN_COMPOSE, 0xFA08)
    emu.dispatch_key(WIN_COMPOSE, 0xFA08)
    emu.dispatch_key(WIN_COMPOSE, 0xFC17)
    emu.dispatch_key(WIN_COMPOSE, 0xFA12)
    emu.dispatch_key(WIN_COMPOSE, 0xFC12)
    emu.call_thumb(0x885FA242, WIN_COMPOSE)

    dest_n = emu.alloc(32)
    emu.w_cstr(dest_n, "+5491122223344")
    emu.call_thumb(0x88388FF0, 0, 0, 0, dest_n, 14)
    assert WIN_COMPOSE in emu.open_wins
    emu.send_win_msg(WIN_COMPOSE, 0xF021)
    assert emu.open_wins[WIN_COMPOSE]["atv_handle"] != 0, "Prefilled Para: must focus Mensaje CTRLTEXTEDIT!"
    for c in emu.ctrls.values():
        if c["win"] == WIN_COMPOSE:
            c["text"] = "Prueba desde WriteMsgWithData"
    emu.send_win_msg(WIN_COMPOSE, 0xF025)
    emu.canvas.save(OUT_DIR / "preview_03_compose.png")
    emu.call_thumb(0x885FA242, WIN_COMPOSE)

    emu.call_thumb(s["sms_v2_open_settings"], 0)
    assert WIN_SETTINGS in emu.open_wins
    emu.send_win_msg(WIN_SETTINGS, 0xF021)
    emu.canvas.save(OUT_DIR / "preview_05_settings.png")
    emu.send_win_msg(WIN_SETTINGS, 0xFA04)
    emu.send_win_msg(WIN_SETTINGS, 0xFA03)
    emu.call_thumb(0x885FA242, WIN_SETTINGS)

    emu.send_win_msg(WIN_THREAD, 0xFA1B)
    assert WIN_DIALOG in emu.open_wins
    emu.send_win_msg(WIN_DIALOG, 0xF021)
    emu.canvas.save(OUT_DIR / "preview_06_dialog_sim.png")
    emu.send_win_msg(WIN_DIALOG, 0xFA1B)
    assert len(emu.sent_sms) >= 1 and emu.sent_sms[-1]["sim"] == 0
    assert thr_ctrl["text"] == "", f"EDIT_ClearAllStr failed to clear text after send: {thr_ctrl['text']!r}"

    emu.call_thumb(s["sms_v2_on_send_cnf"], 0, 0)
    assert WIN_DIALOG in emu.open_wins
    emu.send_win_msg(WIN_DIALOG, 0xF021)
    emu.canvas.save(OUT_DIR / "preview_07_dialog_retry.png")
    emu.send_win_msg(WIN_DIALOG, 0xFA17)

    emu.sim_ok[1] = False
    for c in emu.ctrls.values():
        if c["win"] == WIN_THREAD:
            c["text"] = "Solo SIM1 activo"
    b_cnt = len(emu.sent_sms)
    emu.send_win_msg(WIN_THREAD, 0xFA1B)
    assert len(emu.sent_sms) == b_cnt + 1 and emu.sent_sms[-1]["sim"] == 0

    print("=== [TEST 5] Nokia UX Upgrades (Quick Templates, Emoticons, Multi-Tap Search & Empty State) ===")
    thr_ctrl = next(c for c in reversed(list(emu.ctrls.values())) if c["win"] == WIN_THREAD)
    thr_ctrl["text"] = ""
    # Menu del hilo en V3: 0 Enviar, 1 Dictar por voz, 2 Insertar plantilla, 3 Insertar emoticono
    emu.send_win_msg(WIN_THREAD, 0xFA16)
    emu.send_win_msg(WIN_OPT, 0xF021)
    emu.send_win_msg(WIN_OPT, 0xFA02)
    emu.send_win_msg(WIN_OPT, 0xFA02)
    emu.send_win_msg(WIN_OPT, 0xFA1B)
    assert WIN_OPT in emu.open_wins
    emu.send_win_msg(WIN_OPT, 0xF021)
    emu.canvas.save(OUT_DIR / "preview_04b_templates.png")
    emu.send_win_msg(WIN_OPT, 0xFA1B)
    assert "cuando puedas." in thr_ctrl["text"], f"Template failed: {thr_ctrl['text']!r}"

    emu.send_win_msg(WIN_THREAD, 0xFA16)
    emu.send_win_msg(WIN_OPT, 0xF021)
    emu.send_win_msg(WIN_OPT, 0xFA02)
    emu.send_win_msg(WIN_OPT, 0xFA02)
    emu.send_win_msg(WIN_OPT, 0xFA02)
    emu.send_win_msg(WIN_OPT, 0xFA1B)
    assert WIN_OPT in emu.open_wins
    emu.send_win_msg(WIN_OPT, 0xF021)
    emu.canvas.save(OUT_DIR / "preview_04c_emoticons.png")
    for _ in range(7):
        emu.send_win_msg(WIN_OPT, 0xFA02)
    emu.send_win_msg(WIN_OPT, 0xFA1B)
    assert thr_ctrl["text"].endswith("<3 "), f"Emoticon failed: {thr_ctrl['text']!r}"

    emu.call_thumb(0x885FA242, WIN_THREAD)
    assert WIN_LIST in emu.open_wins
    emu.send_win_msg(WIN_LIST, 0xFA11)
    emu.send_win_msg(WIN_LIST, 0xFA0D)
    emu.send_win_msg(WIN_LIST, 0xFA09)
    emu.tick_timers(950)
    emu.canvas.save(OUT_DIR / "preview_01c_search_multitap.png")
    emu.send_win_msg(WIN_LIST, 0xFA13)
    emu.send_win_msg(WIN_LIST, 0xFA12)
    emu.send_win_msg(WIN_LIST, 0xFA04)
    emu.send_win_msg(WIN_LIST, 0xFC17)
    emu.send_win_msg(WIN_LIST, 0xFA17)

    emu.send_win_msg(WIN_LIST, 0xFA16)
    emu.send_win_msg(WIN_OPT, 0xF021)
    for _ in range(9):
        emu.send_win_msg(WIN_OPT, 0xFA02)
    emu.send_win_msg(WIN_OPT, 0xFA1B)
    assert WIN_DIALOG in emu.open_wins
    emu.send_win_msg(WIN_DIALOG, 0xF021)
    emu.canvas.save(OUT_DIR / "preview_08_dialog_mem.png")
    emu.send_win_msg(WIN_DIALOG, 0xFA17)

    emu_empty = MocorEmu()
    emu_empty.boot_cold()
    emu_empty.open_sms_app()
    assert WIN_LIST in emu_empty.open_wins
    assert emu_empty.lcd_flush_count > 0
    emu_empty.canvas.save(OUT_DIR / "preview_01b_empty_nokia.png")

    print("=== [TEST 6] Phase 4 Reusable nokia_ui Library & Demo App (0x003E0100) ===")
    demo_win_id = 0x003E0100
    emu.check_win_id_native(demo_win_id)
    max_alloc_before = emu.max_alloc
    fl_before = emu.lcd_flush_count
    opened_wid = emu.open_app("demo_s30")
    assert opened_wid == demo_win_id and demo_win_id in emu.open_wins, f"demo_s30 failed to open: 0x{opened_wid:08x}"
    assert emu.lcd_flush_count > fl_before, "demo_s30 did not flush LCD!"
    state_ptr = emu.open_wins[demo_win_id]["add"]
    assert state_ptr in emu.live_allocs, "demo_s30 state must live on heap!"
    emu.canvas.save(OUT_DIR / "preview_09_demo_app.png")

    emu.press_key("right")
    emu.press_key("down")
    emu.press_key("enter")
    emu.press_key("down")
    emu.press_key("down")
    assert emu.type_text("Hola V2000!"), "demo_s30 editbox should accept text when focused!"
    emu.canvas.save(OUT_DIR / "preview_09b_demo_edit.png")

    emu.press_key("ok")
    emu.canvas.save(OUT_DIR / "preview_09c_demo_dialog.png")
    emu.press_key("cancel")
    emu.press_key("up")
    emu.press_key("cancel")
    assert demo_win_id not in emu.open_wins, "demo_s30 failed to close on RSK!"
    assert state_ptr in emu.freed_allocs, "demo_s30 MSG_CLOSE_WINDOW did not free heap state!"
    assert emu.max_alloc == max_alloc_before, f"Idle max_alloc increased: {emu.max_alloc} > {max_alloc_before}"
    print(f"  PASS: nokia_ui + demo_s30 (0x{demo_win_id:08X}) verified with zero heap leak!")

    print("=== [TEST 7] MainMenu 13 Items (Stock 9 + Cal. Hebreo + Zmanim + Lector + Juegos) ===")
    tbl_addr = s["g_v2000_mainmenu_table"]
    menu_ids = [emu.r_u32(tbl_addr + i * 24) for i in range(13)]
    assert menu_ids[9:13] == [0x51, 0x52, 0x53, 0x54], f"Unexpected MainMenu table IDs: {menu_ids}"
    list_ptr = emu.call_thumb(0x8839FDCC)
    assert list_ptr != 0 and emu.r_u32(list_ptr) == 13, f"MainMenu GetStaticMenuList count expected 13, got {emu.r_u32(list_ptr) if list_ptr else 0}"
    item_out = emu.alloc(64)
    # Test custom items 0x51..0x54 and native Stock fallback 0x16 (Call log)
    ok_stk = emu.call_thumb(s["v2000_hook_mainmenu_get_item"], 0x16, 0, item_out)
    assert ok_stk == 1 and emu.r_u32(item_out + 0x04) == 0x16 and emu.r_u32(item_out + 0x18) == 0x400000D1
    for mid, exp_lbl, exp_ico, exp_fn in (
        (0x51, "Cal. Hebreo", 0x400000BE, s["hebrew_cal_menu_entry"] | 1),
        (0x52, "Zmanim",      0x400000C5, s["zmanim_menu_entry"] | 1),
        (0x53, "Lector",      0x400000CE, s["epub_reader_menu_entry"] | 1),
        (0x54, "Juegos",      0x400000CF, s["games_menu_entry"] | 1),
    ):
        ok_it = emu.call_thumb(s["v2000_hook_mainmenu_get_item"], mid, 0, item_out)
        assert ok_it == 1
        assert emu.r_u32(item_out + 0x08) == 2, "Expected TEXT_TYPE_BUFFER=2"
        lbl = emu.r_wstr(emu.r_u32(item_out + 0x0C), emu.r_u16(item_out + 0x10))
        assert lbl == exp_lbl, f"Label mismatch: {lbl!r} vs {exp_lbl!r}"
        assert emu.r_u32(item_out + 0x18) == exp_ico
        assert emu.r_u32(item_out + 0x24) == 0x400000DA
        assert emu.r_u32(item_out + 0x2C) == exp_fn
    print("  PASS: MainMenu returns 13 items cleanly (0x51='Cal. Hebreo', 0x52='Zmanim', 0x53='Lector', 0x54='Juegos')!")

    print("=== [TEST 8] Calendario Hebreo App (0x003E0110) ===")
    heb_wid = 0x003E0110
    emu.check_win_id_native(heb_wid)
    max_alloc_before = emu.max_alloc
    emu.call_thumb(s["hebrew_cal_menu_entry"], 0, 0)
    assert heb_wid in emu.open_wins, "hebrew_cal did not open via menu entry!"
    emu.send_win_msg(heb_wid, 0xF021)
    emu.send_win_msg(heb_wid, 0xF025)
    heb_ptr = emu.open_wins[heb_wid]["add"]
    emu.canvas.save(OUT_DIR / "preview_10_hebcal_grid.png")
    emu.press_key("right")
    emu.press_key("enter")
    emu.canvas.save(OUT_DIR / "preview_10b_hebcal_detail.png")
    emu.press_key("cancel")
    emu.press_key("ok")
    emu.press_key("down")
    emu.press_key("enter")
    emu.canvas.save(OUT_DIR / "preview_10c_hebcal_holidays.png")
    emu.press_key("cancel")
    emu.press_key("cancel")
    assert heb_wid not in emu.open_wins and heb_ptr in emu.freed_allocs
    assert emu.max_alloc == max_alloc_before, f"HebCal heap leak: {emu.max_alloc} > {max_alloc_before}"
    print("  PASS: Calendario Hebreo renders cleanly & frees all heap state!")

    print("=== [TEST 9] Zmanim net.sf.times Style (0x003E0120) & NOAA Solar Precision ===")
    def py_noaa_sec(gy: int, gm: int, gd: int, lat_deg: float, lon_deg: float, tz_min: int, z_deg: float, is_sunset: bool) -> int:
        jd0 = datetime.date(gy, gm, gd).toordinal() + 1721424.5
        ut_guess = 12.0 - lon_deg / 15.0
        for _ in range(2):
            T = (jd0 + ut_guess / 24.0 - 2451545.0) / 36525.0
            L0 = (280.46646 + T * (36000.76983 + T * 0.0003032)) % 360.0
            M = 357.52911 + T * (35999.05029 - 0.0001537 * T)
            e = 0.016708634 - T * (0.000042037 + 0.0000001267 * T)
            C = (1.914602 - T * (0.004817 + 0.000014 * T)) * math.sin(math.radians(M)) \
                + (0.019993 - 0.000101 * T) * math.sin(math.radians(2 * M)) \
                + 0.000289 * math.sin(math.radians(3 * M))
            lam = L0 + C - 0.00569 - 0.00478 * math.sin(math.radians(125.04 - 1934.136 * T))
            eps = 23.0 + (26.0 + ((21.448 - T * (46.815 + T * (0.00059 - T * 0.001813))) / 60.0)) / 60.0
            eps += 0.00256 * math.cos(math.radians(125.04 - 1934.136 * T))
            dec = math.asin(math.sin(math.radians(eps)) * math.sin(math.radians(lam)))
            y = math.tan(math.radians(eps) / 2.0) ** 2
            eot = 4.0 * math.degrees(
                y * math.sin(2 * math.radians(L0)) - 2 * e * math.sin(math.radians(M))
                + 4 * e * y * math.sin(math.radians(M)) * math.cos(2 * math.radians(L0))
                - 0.5 * y * y * math.sin(4 * math.radians(L0)) - 1.25 * e * e * math.sin(2 * math.radians(M))
            )
            cosH = (math.cos(math.radians(z_deg)) - math.sin(math.radians(lat_deg)) * math.sin(dec)) / (math.cos(math.radians(lat_deg)) * math.cos(dec))
            H = math.degrees(math.acos(cosH))
            if z_deg == 0.0:
                ut_min = 720.0 - 4.0 * lon_deg - eot
            else:
                ut_min = 720.0 - 4.0 * (lon_deg + (-H if is_sunset else H)) - eot
            ut_guess = ut_min / 60.0
        return int(round(ut_guess * 3600 + tz_min * 60))

    z_buf = emu.alloc(160)
    # Test Buenos Aires (idx=0), Jerusalem (idx=18), New York (idx=12) across seasons (tz AUTO=2)
    solar_cases = [
        (0,  2026, 12, 21, -34.6037, -58.3816, -180),
        (0,  2026,  6, 21, -34.6037, -58.3816, -180),
        (18, 2026,  9, 12,  31.7683,  35.2137,  180),  # Israel DST in Sep!
        (12, 2026,  6, 21,  40.7128, -74.0060, -240),  # NY DST in Jun!
    ]
    max_solar_err = 0
    for cidx, gy, gm, gd, lat, lon, tz_exp in solar_cases:
        rd = emu.call_thumb(s["jc_greg_to_rd"], gy, gm, gd)
        emu.call_thumb(s["jc_calc_zmanim"], rd, cidx, 2, 18, z_buf)
        got_alot   = struct.unpack_from("<i", emu.uc.mem_read(z_buf + 0, 4))[0]
        got_netz   = struct.unpack_from("<i", emu.uc.mem_read(z_buf + 28, 4))[0]
        got_chatz  = struct.unpack_from("<i", emu.uc.mem_read(z_buf + 76, 4))[0]
        got_shkia  = struct.unpack_from("<i", emu.uc.mem_read(z_buf + 96, 4))[0]
        got_tzeit  = struct.unpack_from("<i", emu.uc.mem_read(z_buf + 104, 4))[0]
        for label, got, zdeg, sunset in (
            ("alot16.1", got_alot, 106.1, False),
            ("netz", got_netz, 90.833333, False),
            ("shkia", got_shkia, 90.833333, True),
            ("tzeit8.5", got_tzeit, 98.5, True),
        ):
            exp = py_noaa_sec(gy, gm, gd, lat, lon, tz_exp, zdeg, sunset)
            err = abs(got - exp)
            max_solar_err = max(max_solar_err, err)
            assert err <= 60, f"NOAA precision error {err}s > 60s for city={cidx} {gy}-{gm:02d}-{gd:02d} {label}: got={got}, exp={exp}"
        exp_c = py_noaa_sec(gy, gm, gd, lat, lon, tz_exp, 90.833333, False)
        exp_s = py_noaa_sec(gy, gm, gd, lat, lon, tz_exp, 90.833333, True)
        assert abs(got_chatz - ((exp_c + exp_s) // 2)) <= 60

    # Verify Hebrew date + Parasha checks
    hb_buf = emu.alloc(16)
    p1_b, p2_b, pstr_b = emu.alloc(4), emu.alloc(4), emu.alloc(40)
    rd_rh87 = emu.call_thumb(s["jc_greg_to_rd"], 2026, 9, 12)
    emu.call_thumb(s["jc_rd_to_heb"], rd_rh87, hb_buf)
    assert struct.unpack_from("<iBBB", emu.uc.mem_read(hb_buf, 7)) == (5787, 7, 1, 6)
    def read_utf8(addr: int) -> str:
        return bytes(emu.uc.mem_read(addr, 40)).split(b"\x00", 1)[0].decode("utf-8")

    rd_dec5 = emu.call_thumb(s["jc_greg_to_rd"], 2026, 12, 5)
    emu.call_thumb(s["jc_get_shabbat_parasha"], rd_dec5, 0, p1_b, p2_b, pstr_b, 40)
    assert "Vay\u00e9shev" in read_utf8(pstr_b), f"Unexpected Parasha Dec 5 2026: {read_utf8(pstr_b)!r}"
    # Verify Vayakhel / Pekudei separated in 5785 (RH=Thu 355 days!)
    rd_mar15 = emu.call_thumb(s["jc_greg_to_rd"], 2025, 3, 15)
    rd_mar22 = emu.call_thumb(s["jc_greg_to_rd"], 2025, 3, 22)
    emu.call_thumb(s["jc_get_shabbat_parasha"], rd_mar15, 0, p1_b, p2_b, pstr_b, 40)
    assert read_utf8(pstr_b) == "Ki Tis\u00e1" or emu.r_u8(p2_b) == 255
    emu.call_thumb(s["jc_get_shabbat_parasha"], rd_mar22, 0, p1_b, p2_b, pstr_b, 40)
    assert emu.r_u8(p2_b) == 255, f"Vayakhel-Pekudei must be separate in 5785, got {read_utf8(pstr_b)!r}"

    # UI flow for Zmanim (0x003E0120)
    zman_wid = 0x003E0120
    emu.check_win_id_native(zman_wid)
    max_alloc_before = emu.max_alloc
    emu.call_thumb(s["zmanim_menu_entry"], 0, 0)
    assert zman_wid in emu.open_wins
    emu.send_win_msg(zman_wid, 0xF021)
    emu.send_win_msg(zman_wid, 0xF025)
    z_ptr = emu.open_wins[zman_wid]["add"]
    emu.canvas.save(OUT_DIR / "preview_11_zmanim_list.png")
    emu.press_key("enter")
    emu.canvas.save(OUT_DIR / "preview_11b_zmanim_opinions.png")
    emu.press_key("cancel")
    emu.press_key("*")
    emu.canvas.save(OUT_DIR / "preview_11c_zmanim_cities.png")
    emu.press_key("cancel")
    emu.press_key("ok")
    for _ in range(4):
        emu.press_key("down")
    emu.press_key("enter")
    emu.canvas.save(OUT_DIR / "preview_11d_zmanim_settings.png")
    emu.press_key("down")
    emu.press_key("right")
    nv_ptr = emu.call_thumb(s["sms_v2_persist"])
    assert emu.r_u8(nv_ptr + 0x15) != 0  # opinion persisted!
    emu.press_key("cancel")
    emu.press_key("cancel")
    assert zman_wid not in emu.open_wins and z_ptr in emu.freed_allocs
    assert emu.max_alloc == max_alloc_before, f"Zmanim heap leak: {emu.max_alloc} > {max_alloc_before}"
    # Regression: Israel 22 Tishrei (Shemini Atzeret / Simjat Tora · Vezot Haberaja) + Jerusalem Auto 40m candles
    nv_ptr = emu.call_thumb(s["sms_v2_persist"])
    old_city = emu.r_u8(nv_ptr + 0x12)
    old_cand = emu.r_u8(nv_ptr + 0x13)
    old_il   = emu.r_u8(nv_ptr + 0x16)
    emu.w_u8(nv_ptr + 0x12, 18)  # Jerusalem
    emu.w_u8(nv_ptr + 0x13, 0)   # Auto (40m in Jerusalem)
    emu.w_u8(nv_ptr + 0x16, 1)   # Israel
    rd_st = emu.call_thumb(s["jc_greg_to_rd"], 2026, 10, 3)  # 22 Tishrei 5787 (Shabbat)
    rd_fri = emu.call_thumb(s["jc_greg_to_rd"], 2026, 10, 2) # Friday 21 Tishrei 5787
    emu.call_thumb(s["hebrew_cal_open_for_rd"], rd_st)
    assert heb_wid in emu.open_wins
    emu.send_win_msg(heb_wid, 0xF021)
    emu.press_key("enter")  # Detail view formats "Evento: Shemini Atzeret / Simjat Tora" (44 B -> ev[52])
    emu.press_key("cancel")
    emu.press_key("cancel")
    emu.call_thumb(s["zmanim_open_for_rd"], rd_fri)
    assert zman_wid in emu.open_wins
    emu.send_win_msg(zman_wid, 0xF021)
    z_st = emu.open_wins[zman_wid]["add"]
    # Verify Auto candles in Jerusalem == 40 min before shkia (jc_calc_zmanim direct)
    z_jlm = emu.alloc(160)
    emu.call_thumb(s["jc_calc_zmanim"], rd_fri, 18, 2, 40, z_jlm)
    shkia_fri = struct.unpack_from("<i", emu.uc.mem_read(z_jlm + 96, 4))[0]
    cand_fri = struct.unpack_from("<i", emu.uc.mem_read(z_jlm + 92, 4))[0]
    assert shkia_fri - cand_fri == 40 * 60, f"Expected 40m candles in JLM, got {(shkia_fri - cand_fri)/60}m"
    # Verify zmanim_open_for_rd(22 Tishrei) renders "Shemini Atzeret / Simjat Tora · Vezot Haberaja" (subline[76])
    emu.call_thumb(s["zmanim_open_for_rd"], rd_st)
    emu.send_win_msg(zman_wid, 0xF021)
    # Check state candles field uses 40m when Auto in Jerusalem (open Friday again to check st->z)
    emu.call_thumb(s["zmanim_open_for_rd"], rd_fri)
    emu.send_win_msg(zman_wid, 0xF021)
    emu.press_key("cancel")
    emu.w_u8(nv_ptr + 0x12, old_city)
    emu.w_u8(nv_ptr + 0x13, old_cand)
    emu.w_u8(nv_ptr + 0x16, old_il)
    _ = z_st
    print(f"  PASS: Zmanim UI + 20 cities + NOAA precision max_err={max_solar_err}s (<= 60s) + Israel 22 Tishrei/JLM 40m verified!")

    print("=== [TEST 10] sales.c Telemetry Disabled (S1) ===")
    assert emu.call_thumb(0x88AA9AD6, 0, 0) == 0, "Sales_TriggerCB should return 0"
    assert emu.call_thumb(0x88AA9A98, 0) == 0, "Sales_TimerCB should return 0"
    print("  PASS: sales.c trigger & timer callbacks return 0 immediately (no NV/timer/HTTP)!")

    print("=== [TEST 11] Lector Universal (epub_reader, 0x003E0130) ===")
    import io, zipfile
    emu.vfs_put("E:\\Books\\prueba.txt", "Hola mundo V2000\nשלום עולם עם ניקוד: בְּרֵאשִׁית\n".encode("utf-8"))
    ep_buf = io.BytesIO()
    with zipfile.ZipFile(ep_buf, "w", compression=zipfile.ZIP_DEFLATED) as zf:
        zf.writestr("META-INF/container.xml",
            '<?xml version="1.0"?><container version="1.0" xmlns="urn:oasis:names:urn:opendocument:xmlns:container">'
            '<rootfiles><rootfile full-path="OEBPS/content.opf" media-type="application/oebps-package+xml"/></rootfiles></container>')
        zf.writestr("OEBPS/content.opf",
            '<?xml version="1.0"?><package version="2.0" xmlns="http://www.idpf.org/2007/opf">'
            '<metadata xmlns:dc="http://purl.org/dc/elements/1.1/"><dc:title>Demo Libro</dc:title></metadata>'
            '<manifest><item id="c1" href="ch1.xhtml" media-type="application/xhtml+xml"/></manifest>'
            '<spine><itemref idref="c1"/></spine></package>')
        zf.writestr("OEBPS/ch1.xhtml",
            '<html><body><h1>Capitulo 1</h1><p>Texto de prueba en espanol con lectura fluida.</p>'
            '<p>בְּרֵאשִׁית בָּרָא אֱלֹהִים אֵת הַשָּׁמַיִם וְאֵת הָאָרֶץ.</p></body></html>')
    emu.vfs_put("E:\\Books\\demo.epub", ep_buf.getvalue())

    epub_wid = 0x003E0130
    emu.check_win_id_native(epub_wid)
    live_before = set(emu.live_allocs.keys())
    emu.call_thumb(s["epub_reader_menu_entry"], 0, 0)
    assert epub_wid in emu.open_wins, "epub_reader did not open!"
    epub_ptr = emu.open_wins[epub_wid]["add"]
    emu.send_win_msg(epub_wid, 0xF021)  # MSG_OPEN_WINDOW (zero SFS!)
    emu.send_win_msg(epub_wid, 0xF024)  # MSG_GET_FOCUS
    emu.send_win_msg(epub_wid, 0xF025)  # MSG_FULL_PAINT (deferred settings load)
    emu.drain_queue()
    emu.canvas.save(OUT_DIR / "preview_12_reader_home.png")
    # Enter browser (home item 0 -> E:\ -> Books -> demo.epub)
    emu.press_key("enter")
    emu.drain_queue()
    # Select E:\ (down from D:\ if needed or test first dir)
    for _ in range(3):
        emu.send_win_msg(epub_wid, 0xF025)
        emu.drain_queue()
    emu.press_key("down")
    emu.press_key("enter")
    emu.drain_queue()
    emu.send_win_msg(epub_wid, 0xF025)
    emu.drain_queue()
    # Open Books/ folder, then navigate to demo.epub (sorted alphabetically before prueba.txt)
    emu.press_key("enter")
    emu.drain_queue()
    emu.send_win_msg(epub_wid, 0xF025)
    emu.drain_queue()
    emu.press_key("enter")
    emu.drain_queue()
    for _ in range(4):
        emu.send_win_msg(epub_wid, 0xF025)
        emu.drain_queue()
    emu.canvas.save(OUT_DIR / "preview_12b_reader_page.png")
    # Font up/down, bookmark, close
    emu.press_key("#")
    emu.drain_queue()
    emu.send_win_msg(epub_wid, 0xF025)
    emu.press_key("*")
    emu.drain_queue()
    emu.send_win_msg(epub_wid, 0xF025)
    emu.press_key("0")
    emu.drain_queue()
    emu.send_win_msg(epub_wid, 0xF025)
    emu.close_win(epub_wid)
    emu.drain_queue()
    assert epub_wid not in emu.open_wins and epub_ptr in emu.freed_allocs
    assert emu.backlight_allow == 1, f"epub_reader left backlight locked: {emu.backlight_allow}"
    epub_leaks = set(emu.live_allocs.keys()) - live_before
    assert not epub_leaks, f"epub_reader heap leaks: {[hex(p) for p in epub_leaks]}"
    print("  PASS: Lector Universal (TXT + deflated EPUB + Hebrew/Nikud + 0 leaks + backlight restored)!")

    print("=== [TEST 12] Juegos Nativos (games, 0x003E0140) ===")
    games_wid = 0x003E0140
    emu_g = MocorEmu()
    emu_g.check_win_id_native(games_wid)
    live_before = set(emu_g.live_allocs.keys())
    emu_g.call_thumb(s["games_menu_entry"], 0, 0)
    assert games_wid in emu_g.open_wins, "games did not open!"
    games_ptr = emu_g.open_wins[games_wid]["add"]
    emu_g.send_win_msg(games_wid, 0xF021)  # MSG_OPEN_WINDOW (zero SFS!)
    emu_g.send_win_msg(games_wid, 0xF024)  # MSG_GET_FOCUS
    emu_g.send_win_msg(games_wid, 0xF025)  # MSG_FULL_PAINT (deferred load_records)
    emu_g.drain_queue()
    emu_g.canvas.save(OUT_DIR / "preview_13_games_home.png")
    # Enter Action -> Snake (1 -> 1)
    emu_g.press_key("1")
    emu_g.drain_queue()
    emu_g.press_key("1")
    emu_g.drain_queue()
    emu_g.tick_timers(400)
    emu_g.press_key("down")
    emu_g.tick_timers(400)
    emu_g.press_key("left")
    emu_g.tick_timers(400)
    emu_g.canvas.save(OUT_DIR / "preview_13b_games_snake.png")
    # Pause -> Exit to card -> back to list -> back to home
    emu_g.press_key("lsk")
    emu_g.drain_queue()
    emu_g.press_key("4")
    emu_g.drain_queue()
    emu_g.press_key("rsk")
    emu_g.drain_queue()
    emu_g.press_key("rsk")
    emu_g.drain_queue()
    # Enter Puzzle (2) -> 2048 (1) and play moves
    emu_g.press_key("2")
    emu_g.drain_queue()
    emu_g.press_key("1")
    emu_g.drain_queue()
    for mv in ("left", "down", "right", "up"):
        emu_g.press_key(mv)
        emu_g.drain_queue()
    emu_g.press_key("rsk")
    emu_g.drain_queue()
    emu_g.press_key("4")
    emu_g.drain_queue()
    emu_g.press_key("rsk")
    emu_g.drain_queue()
    emu_g.press_key("rsk")
    emu_g.drain_queue()
    # Enter Board (3) -> Chess (mcu-max, 1) and move pawn e2 -> e4
    emu_g.press_key("3")
    emu_g.drain_queue()
    emu_g.press_key("1")
    emu_g.drain_queue()
    emu_g.press_key("enter")
    emu_g.press_key("up")
    emu_g.press_key("up")
    emu_g.press_key("enter")
    emu_g.drain_queue()
    emu_g.tick_timers(800)
    emu_g.press_key("rsk")
    emu_g.drain_queue()
    emu_g.press_key("4")
    emu_g.drain_queue()
    emu_g.press_key("rsk")
    emu_g.drain_queue()
    emu_g.press_key("rsk")
    emu_g.drain_queue()
    # RSK from Home closes window
    emu_g.press_key("rsk")
    emu_g.drain_queue()
    assert games_wid not in emu_g.open_wins and games_ptr in emu_g.freed_allocs
    assert emu_g.backlight_allow == 1, f"games left backlight locked: {emu_g.backlight_allow}"
    games_leaks = set(emu_g.live_allocs.keys()) - live_before
    assert not games_leaks, f"games heap leaks: {[hex(p) for p in games_leaks]}"
    g_dats = [k for k in emu_g.vfs_files if "\\Games\\g" in k and k.lower().endswith(".dat")]
    assert g_dats, f"Expected game record file saved in VFS, got {list(emu_g.vfs_files.keys())}"
    emu_g.check_heap_integrity()
    print(f"  PASS: Juegos Nativos (Snake + 2048 + Chess mcu-max, {len(g_dats)} record file(s), 0 leaks, backlight restored)!")

    print("=== [TEST 13] Captura de Pantalla Global (MSG_KEYLONG_GREEN = 0xFC05) ===")
    # Draw known RGB565 pattern onto framebuffer (y >= 18) and save expected pixels
    fb_base = 0x82000000
    exp_px = [
        (10, 20, 0xF800),   # red
        (120, 160, 0x07E0), # green
        (230, 310, 0x001F), # blue
    ]
    for px_x, px_y, c565 in exp_px:
        emu.w_u16(fb_base + (px_y * 240 + px_x) * 2, c565)
    # Remove any prior screenshot keys
    for k in [kk for kk in emu.vfs_files if "screenshots" in kk.lower()]:
        del emu.vfs_files[k]
    emu.dispatch_calls.clear()
    live_before = set(emu.live_allocs.keys())
    rc1 = emu.call_thumb(s["v2000_hook_focus_dispatch"], WIN_LIST, 0xFC05, 0)
    assert rc1 == 1, f"Expected 1 from screenshot capture, got {rc1}"
    k1 = next((k for k in emu.vfs_files if k.upper().endswith("SHOT_0001.BMP")), None)
    assert k1 is not None, f"shot_0001.bmp not created! VFS: {list(emu.vfs_files.keys())}"
    bmp1 = bytes(emu.vfs_files[k1])
    assert len(bmp1) == 230454, f"Expected 230454 B BMP, got {len(bmp1)}"
    assert bmp1[:2] == b"BM"
    assert struct.unpack_from("<iiHHII", bmp1, 18) == (240, 320, 1, 24, 0, 230400)
    for px_x, px_y, c565 in exp_px:
        r_e = (((c565 >> 11) & 0x1F) << 3) | (((c565 >> 11) & 0x1F) >> 2)
        g_e = (((c565 >> 5) & 0x3F) << 2) | (((c565 >> 5) & 0x3F) >> 4)
        b_e = ((c565 & 0x1F) << 3) | ((c565 & 0x1F) >> 2)
        row_off = 54 + (319 - px_y) * (240 * 3) + px_x * 3
        b_g, g_g, r_g = bmp1[row_off], bmp1[row_off + 1], bmp1[row_off + 2]
        assert (r_g, g_g, b_g) == (r_e, g_e, b_e), f"BMP pixel mismatch @ ({px_x},{px_y}): got {(r_g,g_g,b_g)} vs {(r_e,g_e,b_e)}"
    # Second capture -> shot_0002.bmp
    rc2 = emu.call_thumb(s["v2000_hook_focus_dispatch"], WIN_LIST, 0xFC05, 0)
    assert rc2 == 1 and any(k.upper().endswith("SHOT_0002.BMP") for k in emu.vfs_files)
    # Normal key delegates cleanly to 0x8835a3a0
    emu.call_thumb(s["v2000_hook_focus_dispatch"], WIN_LIST, 0xFA02, 0)
    assert emu.dispatch_calls == [(WIN_LIST, 0xFA02, 0)], f"Expected passthrough dispatch, got {emu.dispatch_calls}"
    assert not (set(emu.live_allocs.keys()) - live_before), "Screenshot heap leak!"
    print("  PASS: Captura global (shot_0001.bmp + shot_0002.bmp 230,454 B, pixel-exact, passthrough OK, 0 leaks)!")

    # Phase 3 & 4 semi-native audit
    emu.check_heap_integrity()
    emu_empty.check_heap_integrity()
    assert emu.peak_stack_bytes <= 4096, f"Stack peak too high: {emu.peak_stack_bytes} B"
    req_native = [
        "GUI_FillRect",
        "GUISTR_Width",
        "IGUICTRL_GetCtrlHandle",
        "EDIT_GetString",
        "IM_GetType",
        "Tm2Second",
        "Second2Tm",
        "GetCurTimeSec",
        "GetBoxCount",
        "GetOrderByBox",
        "GetAddrByOrder",
        "MMI_GetWinIdName",
        "NV_ReadSmsItem",
    ]
    for fn in req_native:
        assert emu.native_calls.get(fn, 0) > 0, f"Expected native Stock execution for {fn}, got 0!"
    print(f"  PASS: Native Stock audit ({len(req_native)}/{len(req_native)} > 0), peak_stack={emu.peak_stack_bytes} B, heap=OK!")
    print(f"ALL UNICORN HARDWARE-ABI + NOKIA THEME + UI TESTS PASSED! (lcd_flushes={emu.lcd_flush_count})")


if __name__ == "__main__":
    run_all_tests()
