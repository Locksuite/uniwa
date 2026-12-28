import os
import re
import sys
import json
import shutil
import struct
import hashlib
import argparse
import subprocess
from pathlib import Path
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB

# ---------------------------------------------------------------------------
# Rutas portables: la raiz se deduce de la ubicacion de este archivo.
#   V2000_ROOT       otra raiz del proyecto (opcional)
#   V2000_TOOLS      carpeta con arm-none-eabi-* (default: <root>/99_NO_FLASHEAR_DESARROLLO/tools/bin)
#   V2000_TOOLCHAIN  gcc | clang (default: gcc si esta arm-none-eabi-gcc; si no, clang + ld.lld)
# ---------------------------------------------------------------------------
ROOT = Path(__file__).resolve().parent
V2000_ROOT = Path(os.environ.get("V2000_ROOT") or ROOT.parents[1])
TOOLS = Path(os.environ.get("V2000_TOOLS", str(V2000_ROOT / "99_NO_FLASHEAR_DESARROLLO" / "tools" / "bin")))
_EXE = ".exe" if os.name == "nt" else ""


def _tool(name: str) -> Path:
    cand = TOOLS / f"{name}{_EXE}"
    if cand.is_file():
        return cand
    found = shutil.which(name)
    return Path(found) if found else cand


GCC = _tool("arm-none-eabi-gcc")
TOOLCHAIN = os.environ.get("V2000_TOOLCHAIN") or ("gcc" if GCC.is_file() or not shutil.which("clang") else "clang")
if TOOLCHAIN == "clang":
    GCC = _tool("clang")
    OBJCOPY = _tool("llvm-objcopy")
    OBJDUMP = _tool("llvm-objdump")
    NM = _tool("llvm-nm")
else:
    OBJCOPY = _tool("arm-none-eabi-objcopy")
    OBJDUMP = _tool("arm-none-eabi-objdump")
    NM = _tool("arm-none-eabi-nm")

STOCK_DIR = V2000_ROOT / "99_NO_FLASHEAR_DESARROLLO" / "scratch" / "fw_b28b"
STOCK_USER_IMG = STOCK_DIR / "EXEC_USER_IMAGE.bin"
STOCK_MMI_RES = STOCK_DIR / "mmi_res_240X320.bin"
STOCK_PAC = V2000_ROOT / "02_BACKUP_STOCK_V05" / "CT16S_LS01_240X320_B28B_V2000_IPS_V05_10222025.pac"
FOX_PAC = V2000_ROOT / "01_FLASHEAR_AQUI" / "CT16S_V2000_B28B_FOX_S30.pac"

OUT_DIR = ROOT / "out"
ELF_PATH = OUT_DIR / "sms_v2.elf"
BIN_PATH = OUT_DIR / "sms_v2_payload.bin"
OUT_USER_IMG = OUT_DIR / "EXEC_USER_IMAGE.bin"
OUT_MMI_RES = OUT_DIR / "mmi_res_240X320.bin"
# Nombre propio: los de antes son iguales a los de ROMs que en el telefono se reiniciaban.
OUT_PAC = OUT_DIR / "V2000_ROM_V3.pac"
DELIVERY_PAC = V2000_ROOT / "05_ROM_LISTA_PARA_FLASHEAR" / "V2000_ROM_V3.pac"

USER_BASE = 0x88000000
# SHA-256 del EXEC_USER_IMAGE.bin de Stock V05 10222025: todos los VAs de este script valen solo para el
STOCK_USER_SHA256 = "774161dc80171c73128c47c8168ad576ef7eba9677863309493a20d695925b03"
PAYLOAD_BASE = 0x88D24000
PAYLOAD_MAX = 512 * 1024

SRCS = [
    "src/nokia_ui.c",
    "src/sms_v2_nv1500.c",
    "src/sms_v2_rtc_draft.c",
    "src/sms_v2_store.c",
    "src/sms_v2_ui_common.c",
    "src/sms_v2_ui_list.c",
    "src/sms_v2_ui_thread.c",
    "src/sms_v2_ui_compose.c",
    "src/sms_v2_voice.c",
    "src/sms_v2_voice_red.c",
    "src/voz/vd_client.c",
    "src/voz/vd_crypto.c",
    "src/voz/vd_adpcm.c",
    "src/voz/vd_conf.c",
    "src/v2000_screenshot.c",
    "src/sms_v2_main.c",
    "apps/hebrew_cal/jewish_core.c",
]


def load_apps_registry() -> list[dict]:
    reg_path = ROOT / "apps_registry.json"
    if not reg_path.is_file():
        return []
    data = json.loads(reg_path.read_text(encoding="utf-8"))
    return [app for app in data.get("apps", []) if app.get("enabled", True)]

RET0 = bytes.fromhex("00207047")  # movs r0, #0 ; bx lr
NOP2 = bytes.fromhex("00bf00bf")  # nop ; nop

# Colleague verified patches: K1-K7, V1-V4 (NO V5/V6 firewall per user request), B1-B3, L1, F1, T1, T3, K8, I1-I4
ENTRADAS_RET0 = [
    # K3 Radio FM
    ("K3", 0x887E33C0, "7cf45eb6", "FM_Dispatch1"),
    ("K3", 0x887E33C4, "7ff461b7", "FM_Dispatch2"),
    ("K3", 0x88060080, "10b50020", "MMIFM_OpenMainWin"),
    ("K3", 0x8806328A, "6f480021", "MMIFM_OpenWin2"),
    # K4 Juegos
    ("K4", 0x8836E4B2, "10b5f3f7", "Game_Entry1"),
    ("K4", 0x88B58E14, "2de9f74f", "Game_Entry2"),
    ("K4", 0x88B5823E, "9a4910b5", "Game_Entry3"),
    ("K4", 0x88B79AA0, "10b5f948", "Game_OpenWin"),
    # K5 Navegador
    ("K5", 0x885D19DE, "2de9f041", "Browser_OpenMainWin"),
    ("K5", 0x885CF32A, "2de9ff5f", "Browser_Entry2"),
    # K6 MMS
    ("K6", 0x885B6BDC, "70b50025", "MMIAPIMMS_CreateNewMms"),
    ("K6", 0x885B6E64, "70b50024", "MMS_EditExisting"),
    # V1 VoLTE whitelist off (allows Argentina carriers)
    ("V1", 0x88AC7254, "38b57a4c", "MMIENG_IsImsWhiteListOpen"),
    # S1 Disable Stock V05 sales.c telemetry (sales_statistics.52wre.com)
    ("S1", 0x88AA9AD6, "feb5564d", "Sales_TriggerCB"),
    ("S1", 0x88AA9A98, "10b50446", "Sales_TimerCB"),
]

MMS_MENUS = [
    (0x88141220, 2, [0x6001E, 0x6001F], 1, "Responder"),
    (0x88409874, 3, [0x1C0018, 0x1C0019, 0x1C001A], 1, "Enviar"),
    (0x88BEA258, 2, [0x95, 0x96], 1, "Escribir mensaje (menu 0)"),
    (0x88BEA1CC, 2, [0x4E, 0x4F], 1, "Opcion"),
    (0x88BF49BC, 2, [0xE003D, 0xE003E], 1, "Registros de llamada"),
    (0x8813878C, 2, [0x7003A, 0x7002A], 1, "Bandeja De Entrada"),
]

LANG_TAB = 0x8813177C
LANG_OFF = [0, 1, 2, 3, 4, 5, 6, 8, 9, 10, 11, 14, 15, 17, 18, 19, 20, 21, 24, 25, 26, 42, 43, 44, 47, 60, 63, 64, 65]

I4 = [
    (0x8833F39A, "2046", "0c20", "Reset de fabrica: idioma castellano"),
    (0x88336BD6, "0120", "0c20", "Idioma por defecto si NV vacia (1)"),
    (0x88338204, "0120", "0c20", "Idioma por defecto si NV vacia (2)"),
    (0x8836F9D6, "0020", "3e20", "Idioma escritura por defecto: castellano"),
    (0x8836FA68, "2846", "3e20", "Reset de fabrica: escritura castellano"),
    (0x883400EA, "0120", "0c20", "Subtitulo idioma escritura: castellano"),
    (0x882EE2F2, "2020", "3e20", "Ventana idioma escritura: castellano"),
]

APN_PLAN = {
    0x33C0C4: "attach",  # 722-10  AR-Movstar Web
    0x33C14A: "ims",     # 722-10  Movistar wap
    0x33C1F0: "anular",  # 722-10  Movistar mms
    0x33C296: "attach",  # 722-31  Claro AR
    0x33C314: "ims",     # 722-31  MMS GPRS AR
    0x33C3C2: "attach",  # 722-32  AR-Personal Web
    0x33C44C: "ims",     # 722-32  AR - Personal MMS
    0x33C4E6: "attach",  # 722-34  Personal wap
    0x33C584: "anular",  # 722-34  AR - Personal MMS
    0x33C61E: "igual",   # 722-34  Personal IMS
    0x33C680: "attach",  # 722-36  Personal wap
    0x33C71E: "ims",     # 722-36  Personal mms
    0x33C7C0: "attach",  # 722-70  Movistar wap
    0x33C866: "ims",     # 722-70  Movistar mms
    0x33C90C: "attach",  # 722-310 AR-Cloar Web
    0x33C992: "ims",     # 722-310 Claro AR wap
    0x33CA58: "attach",  # 722-310 AR-CTI Web
    0x33CACA: "anular",  # 722-310 Claro AR mms
    0x33CB7C: "attach",  # 722-320 Claro AR wap
    0x33CC42: "ims",     # 722-320 Claro AR mms
    0x33CCF4: "attach",  # 722-330 Claro AR wap
    0x33CDBA: "ims",     # 722-330 Claro AR mms
    0x33CE6C: "attach",  # 722-341 Personal wap
    0x33CF0A: "ims",     # 722-341 Personal mms
    0x33CFAC: "attach",  # 722-07  Movistar WAP
    0x33D036: "ims",     # 722-07  Movistar MMS
}
IMS_FLAGS = bytes.fromhex("0100030500010002")


def encode_thumb_branch(src_va: int, dst_va: int, link: bool) -> bytes:
    """Encode 32-bit Thumb-2 BL (link=True) or B.W (link=False)."""
    src = src_va & ~1
    dst = dst_va & ~1
    off = dst - (src + 4)
    if off & 1:
        raise ValueError(f"Odd target offset: 0x{off:x}")
    if off < -16777216 or off > 16777214:
        raise ValueError(f"Thumb-2 branch out of range from 0x{src:08x} to 0x{dst:08x}: off={off}")
    s = (off >> 24) & 1
    i1 = (off >> 23) & 1
    i2 = (off >> 22) & 1
    j1 = (~(i1 ^ s)) & 1
    j2 = (~(i2 ^ s)) & 1
    imm10 = (off >> 12) & 0x3FF
    imm11 = (off >> 1) & 0x7FF
    hw1 = 0xF000 | (s << 10) | imm10
    hw2 = (0xD000 if link else 0x9000) | (j1 << 13) | (j2 << 11) | imm11
    return struct.pack("<HH", hw1, hw2)


def encode_thumb_movw(rd: int, imm16: int) -> bytes:
    """Encode 32-bit Thumb-2 MOVW Rd, #imm16."""
    imm4 = (imm16 >> 12) & 0xF
    i = (imm16 >> 11) & 1
    imm3 = (imm16 >> 8) & 0x7
    imm8 = imm16 & 0xFF
    hw1 = 0xF240 | (i << 10) | imm4
    hw2 = (imm3 << 12) | ((rd & 0xF) << 8) | imm8
    return struct.pack("<HH", hw1, hw2)


def run_checked(cmd):
    print("+", " ".join(str(x) for x in cmd))
    res = subprocess.run([str(x) for x in cmd], cwd=str(ROOT), capture_output=True, text=True)
    if res.stdout:
        print(res.stdout.strip())
    if res.stderr:
        print(res.stderr.strip(), file=sys.stderr)
    if res.returncode != 0:
        raise RuntimeError(f"Command failed with exit code {res.returncode}")
    return res


def load_elf_symbols(elf_path: Path) -> dict:
    res = run_checked([NM, elf_path])
    syms = {}
    for line in res.stdout.splitlines():
        parts = line.split()
        if len(parts) >= 3:
            syms[parts[2]] = int(parts[0], 16)
    return syms


# ---------------------------------------------------------------------------
# Compilacion endurecida para UMS9117 (MOCOR 20A)
#  - -mno-unaligned-access: el Kernel V05/V09 deja SCTLR.A = 1 (MMU_Init
#    0x81AC68A0/0x81AC6910). Un LDR/STR desalineado = Data Abort = reinicio
#    (causa exacta del apagado de ROM #2, ARCHIVO_MAESTRO seccion 23).
#  - Gates: 0 accesos desalineados, frames <= 512 B y sin alloca/VLA, y
#    profundidad maxima de pila de nuestro codigo <= MAX_CHAIN_STACK.
# ---------------------------------------------------------------------------
CFLAGS = [
    "-mcpu=cortex-a7", "-mthumb", "-mno-unaligned-access",
    "-ffreestanding", "-nostdlib", "-fno-builtin",
    "-O2", "-Wall", "-Wextra", "-Werror",
    # Dictado por 4G. Sin servidor configurado en el telefono no llama a ninguna API de audio ni de red.
    # V2000_DICTADO=0 lo deja afuera por completo.
    *(["-DSMSV2_VOICE_BACKEND=3", "-DSMSV2_VOICE_APIS_VERIFIED=1"] if os.environ.get("V2000_DICTADO", "1") != "0" else []),
]
LINK_LIBS = ["-lgcc"]
if TOOLCHAIN == "clang":
    # Mismas opciones que GCC. ld.lld no trae libgcc: la division de 64 bits sale de
    # toolchain_clang/aeabi_int64.c y cualquier otra __aeabi_* faltante corta el enlace.
    # -Wno-string-concatenation: aviso solo de clang sobre "\xC3\xAD" "o" (corte a proposito
    # para que el escape hexadecimal no se coma la letra siguiente); GCC no lo tiene.
    CFLAGS = ["--target=arm-none-eabi", "-mfloat-abi=soft", *CFLAGS, "-Wno-string-concatenation"]
    LINK_LIBS = ["-fuse-ld=lld", "-Wl,--no-undefined"]
TOOLCHAIN_SRCS = ["toolchain_clang/aeabi_int64.c"] if TOOLCHAIN == "clang" else []

from payload_gates import gate_unaligned, gate_stack_frames, gate_call_chain  # noqa: E402


# ---------------------------------------------------------------------------
# FIX ANTI-BOOTLOOP 1500 SMS: pool de MMISMS_CreateOrderList
# Con 1500 SMS, MMISMS pide (1500 + 200 + 60) x 120 B = 211,200 B contiguos.
# En V09 eso salia del "Static Byte Heap" (0x22222222, solo 918 KB para todo
# el RTOS) -> TX_NO_MEMORY -> SCI_ASSERT -> bootloop real en hardware
# (ARCHIVO_MAESTRO seccion 21). El fix es pedir al "Dynamic App Heap"
# (0x44444444, ~6 MB). En V05 la direccion no esta catalogada todavia, asi que
# la buscamos por firma y SOLO parcheamos si hay exactamente 1 candidato.
# ---------------------------------------------------------------------------
def _thumb_movw_imm32_regs(img: bytearray, imm_hw2_lo: int):
    """Yield (offset, rd) de 'mov.w rd, #imm' (T2, imm replicado) para rd en r0..r7."""
    for rd in range(8):
        pat = bytes([0x4F, 0xF0, imm_hw2_lo, 0x30 | rd])
        start = 0
        while True:
            i = img.find(pat, start)
            if i < 0:
                break
            if i % 2 == 0:
                yield i, rd
            start = i + 2


def locate_orderlist_pool(img: bytearray, cs) -> list:
    cands = []
    for off, rd in _thumb_movw_imm32_regs(img, 0x22):
        win = bytes(img[max(0, off - 96): off + 96])
        has_120 = False
        for j in range(0, len(win) - 1, 2):
            # movs rX, #0x78 (16-bit)  /  mov.w rX, #0x78  /  movw rX, #0x78
            if win[j] == 0x78 and (win[j + 1] & 0xF8) == 0x20:
                has_120 = True
            if j + 3 < len(win) and win[j:j + 2] == b"\x4f\xf0" and win[j + 2] == 0x78 and (win[j + 3] & 0xF0) == 0x00:
                has_120 = True
            if j + 3 < len(win) and win[j + 1] == 0xF2 and (win[j] & 0xF0) == 0x40 and win[j + 2] == 0x78 and (win[j + 3] & 0x70) == 0x00:
                has_120 = True
        if not has_120:
            continue
        va = USER_BASE + off
        ins = list(cs.disasm(bytes(img[off:off + 4]), va))
        if ins and ins[0].mnemonic.startswith("mov") and "#0x22222222" in ins[0].op_str:
            cands.append((va, rd))
    return cands


def apply_orderlist_pool_fix(img: bytearray, cs, apply_patch, forced_va, skip: bool) -> None:
    print("\n== FIX anti-bootloop 1500 SMS (MMISMS_CreateOrderList -> Dynamic App Heap) ==")
    if skip:
        print("  !!! ADVERTENCIA: --sin-fix-orderlist. Con 1500 SMS esto puede causar BOOTLOOP (seccion 21).")
        return
    if forced_va is not None:
        off = forced_va - USER_BASE
        cur = bytes(img[off:off + 4])
        if cur[0:3] != bytes([0x4F, 0xF0, 0x22]) or (cur[3] & 0xF8) != 0x30:
            raise RuntimeError(f"--orderlist-va 0x{forced_va:08x}: se esperaba mov.w rX,#0x22222222, hay {cur.hex()}")
        cands = [(forced_va, cur[3] & 7)]
    else:
        cands = locate_orderlist_pool(img, cs)
    for va, rd in cands:
        print(f"  candidato: 0x{va:08x} mov.w r{rd}, #0x22222222")
    if len(cands) != 1:
        raise RuntimeError(
            f"FIX ORDERLIST: {len(cands)} candidatos (se necesita exactamente 1). "
            "Verifica MMISMS_CreateOrderList en Stock V05 con "
            ".agents/skills/mocor-v2000/scripts/inspect_stock_api.py y pasa --orderlist-va 0x... "
            "(o --sin-fix-orderlist bajo tu responsabilidad).")
    va, rd = cands[0]
    apply_patch(va, "mov", bytes([0x4F, 0xF0, 0x44, 0x30 | rd]),
                "SMS1500 OrderList pool 0x22222222 (Static 918KB) -> 0x44444444 (Dynamic App Heap)")


def sprd_crc16(data: bytes) -> int:
    t0 = [0] * 256
    for i in range(256):
        c = i
        for _ in range(8):
            c = ((c >> 1) ^ 0xA001) if (c & 1) else (c >> 1)
        t0[i] = c
    t2 = [0] * 65536
    for i in range(65536):
        c1 = (i >> 8) ^ t0[i & 0xFF]
        t2[i] = (c1 >> 8) ^ t0[c1 & 0xFF]
    mv = memoryview(data)
    n = len(mv)
    crc = 0
    for w in mv[: (n // 2) * 2].cast("H"):
        crc = t2[crc ^ w]
    if n & 1:
        crc = (crc >> 8) ^ t0[(crc ^ mv[-1]) & 0xFF]
    return crc


def apply_colleague_user_patches(img: bytearray, patch_code):
    """Apply K1-K8, V1-V3 (NO V5/V6 firewall), B1-B3, L1, I1-I4."""
    def patch_hex(va: int, exp_hex: str, new_hex_or_bytes, label: str):
        off = va - USER_BASE
        exp = bytes.fromhex(exp_hex)
        cur = bytes(img[off : off + len(exp)])
        assert cur == exp, f"[{label}] @ 0x{va:08x}: expected {exp.hex()}, got {cur.hex()}"
        new_b = bytes.fromhex(new_hex_or_bytes) if isinstance(new_hex_or_bytes, str) else new_hex_or_bytes
        patch_code(va, None, new_b, label)

    def patch_data(off: int, exp: bytes, new: bytes, label: str):
        cur = bytes(img[off : off + len(exp)])
        assert cur == exp, f"[{label}] @ 0x{USER_BASE + off:08x}: expected {exp.hex()}, got {cur.hex()}"
        img[off : off + len(new)] = new
        print(f"  DATA  0x{USER_BASE + off:08x} ({len(new):2d}B) [{label}]")

    # K1: remove 0x32 (Radio FM) from Multimedia menu (8 -> 7)
    g11 = 0x88694398 - USER_BASE
    items = [bytes(img[g11 + i * 40 : g11 + (i + 1) * 40]) for i in range(8)]
    mids = [struct.unpack_from("<I", it, 0)[0] for it in items]
    assert 0x32 in mids, f"K1 mids unexpected: {mids}"
    keep = [it for it in items if struct.unpack_from("<I", it, 0)[0] != 0x32]
    assert [struct.unpack_from("<I", it, 0)[0] for it in keep] == [0x2A, 0x5F, 0x2B, 0x31, 0x30, 0x26, 0x2C]
    img[g11 : g11 + 8 * 40] = b"".join(keep) + b"\x00" * 40
    patch_data(0x88BEA1C8 - USER_BASE, struct.pack("<H", 8), struct.pack("<H", 7), "K1 Multimedia count 8->7")

    # K2: remove 0x000B0002 (Games) from submenu (4 -> 2)
    g6 = 0x88BE9F8C - USER_BASE
    items = [bytes(img[g6 + i * 40 : g6 + (i + 1) * 40]) for i in range(4)]
    keep = [it for it in items if struct.unpack_from("<I", it, 0)[0] not in (0x000B0002, 0)]
    assert [struct.unpack_from("<I", it, 0)[0] for it in keep] == [0x5F, 0x60]
    img[g6 : g6 + 4 * 40] = b"".join(keep) + b"\x00" * 40 * (4 - len(keep))
    patch_data(0x88BEA13C - USER_BASE, struct.pack("<H", 4), struct.pack("<H", len(keep)), "K2 Submenu Games 4->2")

    # K3-K5, K6(part), V1 -> return 0
    for cid, va, exp_hex, lbl in ENTRADAS_RET0:
        patch_hex(va, exp_hex, RET0, f"{cid} {lbl} -> ret 0")

    # K6 Write Message direct -> New SMS (0x88389DA0), then intercepted cleanly by WriteMsgWithData
    patch_hex(0x88B72A1E, "44480021", encode_thumb_branch(0x88B72A1E, 0x88389DA0, False), "K6 WriteMsg -> New SMS")

    # Kosher Idle D-Pad Right shortcut: replace dead FM Radio (7) -> Messages (3)
    patch_hex(0x88AEC004, "0721", "0321", "Kosher Idle D-Pad Right FM(7)->Messages(3)")

    # K7 Remove MMS option from 6 SMS/MMS menus
    for g, cnt, mids, k, lbl in MMS_MENUS:
        o = g - USER_BASE
        assert struct.unpack_from("<I", img, o + 24)[0] == cnt
        ptr = struct.unpack_from("<I", img, o)[0] - USER_BASE
        items = [bytes(img[ptr + 40 * i : ptr + 40 * (i + 1)]) for i in range(cnt)]
        assert [struct.unpack_from("<I", it, 0)[0] for it in items] == mids
        assert struct.unpack_from("<I", items[k], 20)[0] == 0x40000C06
        img[ptr : ptr + 40 * cnt] = b"".join(items[:k] + items[k + 1:]) + items[k]
        patch_data(o + 24, struct.pack("<I", cnt), struct.pack("<I", cnt - 1), f"K7 '{lbl}' no MMS")

    # V2 & V3 VoLTE ON by default + post-reset (NO V5/V6 PDP firewall!)
    patch_hex(0x8833EC62, "0024", "0124", "V2 VoLTE ON default")
    patch_hex(0x8833F540, "0020", "0120", "V3 VoLTE ON post-reset")

    # B1-B3 Spanish default + silent power on/off
    patch_hex(0x8833E90A, "0120", "0c20", "B1 Default Spanish (1)")
    patch_hex(0x8833E912, "0120", "0c20", "B1 Default Spanish (2)")
    patch_hex(0x885944C8, "51f0bef9", "002000bf", "B2 No startup sound")
    patch_hex(0x88594560, "16f740f6", NOP2, "B3 No shutdown sound")

    # L1 Compact List Styles (13 styles, preserving exp_f under F1)
    def patch_list(va: int, exp_h: int, new_h: int, slots):
        o = va - USER_BASE
        assert struct.unpack_from("<HH", img, o) == (exp_h, exp_h), f"L1 @ 0x{va:08x}"
        struct.pack_into("<HH", img, o, new_h, new_h)
        for idx, exp_r, exp_rf, exp_f, new_r, _new_f in slots:
            so = o + 4 + idx * 32
            assert struct.unpack_from("<4h", img, so + 4) == exp_r
            assert struct.unpack_from("<4h", img, so + 12) == exp_rf
            assert struct.unpack_from("<II", img, so + 20) == (exp_f, exp_f)
            struct.pack_into("<4h4hII", img, so + 4, *new_r, *new_r, exp_f, exp_f)
        print(f"  [L1]  0x{va:08x} height {exp_h}->{new_h} ({len(slots)} slots)")

    patch_list(0x8840AFF4, 86, 46, [(0, (5, 0, 48, 83), (5, 0, 48, 83), 0, (5, 1, 48, 44), 0),
                                    (1, (53, 0, 229, 42), (53, 0, 229, 42), 38, (53, 2, 229, 25), 22),
                                    (2, (53, 43, 229, 85), (53, 43, 229, 85), 16, (53, 26, 229, 44), 16)])
    patch_list(0x887FC2F4, 86, 44, [(0, (5, 0, 81, 83), (5, 0, 81, 83), 0, (5, 1, 48, 43), 0),
                                    (1, (91, 0, 224, 83), (91, 0, 224, 83), 38, (53, 2, 229, 42), 22)])
    patch_list(0x88BF8124, 86, 44, [(0, (5, 0, 48, 83), (5, 0, 48, 83), 0, (5, 1, 48, 43), 0),
                                    (1, (53, 0, 229, 83), (53, 0, 229, 83), 38, (53, 2, 229, 42), 22)])
    patch_list(0x886A91B4, 43, 32, [(0, (5, 0, 229, 42), (5, 0, 229, 42), 38, (5, 0, 229, 31), 22)])
    patch_list(0x887FBBC8, 43, 32, [(0, (5, 0, 229, 42), (5, 0, 229, 42), 38, (5, 0, 229, 31), 22)])
    patch_list(0x8840AA60, 43, 32, [(0, (10, 0, 224, 42), (10, 0, 224, 42), 38, (10, 0, 224, 31), 22)])
    patch_list(0x88BF79F8, 43, 32, [(0, (5, 1, 29, 41), (5, 1, 29, 41), 0, (5, 1, 29, 30), 0),
                                    (1, (34, 0, 224, 42), (34, 0, 224, 42), 38, (34, 0, 224, 31), 22)])
    patch_list(0x8840A8C8, 43, 32, [(0, (5, 1, 29, 41), (5, 1, 29, 41), 0, (5, 1, 29, 30), 0),
                                    (1, (34, 0, 234, 42), (34, 0, 234, 42), 38, (34, 0, 234, 31), 22)])
    patch_list(0x8813C6D4, 43, 32, [(0, (5, 1, 29, 42), (5, 1, 29, 41), 0, (5, 1, 29, 30), 0),
                                    (1, (34, 1, 66, 42), (34, 1, 58, 41), 0, (34, 1, 58, 30), 0),
                                    (2, (66, 0, 234, 43), (63, 0, 234, 42), 38, (63, 0, 234, 31), 22)])
    patch_list(0x886A9418, 86, 46, [(0, (5, 0, 234, 42), (5, 0, 234, 42), 38, (5, 2, 234, 25), 22),
                                    (1, (5, 43, 234, 80), (5, 43, 234, 80), 16, (5, 26, 234, 44), 16)])
    patch_list(0x887FBE2C, 86, 46, [(0, (5, 0, 155, 42), (5, 0, 155, 42), 38, (5, 2, 155, 25), 22),
                                    (1, (157, 0, 234, 42), (157, 0, 234, 42), 16, (157, 2, 234, 25), 16),
                                    (2, (5, 43, 155, 80), (5, 43, 155, 80), 16, (5, 26, 155, 44), 16),
                                    (3, (157, 43, 234, 80), (157, 43, 234, 80), 16, (157, 26, 234, 44), 16)])
    patch_list(0x88BF7C5C, 86, 46, [(0, (5, 1, 29, 42), (5, 1, 29, 42), 0, (5, 2, 29, 30), 0),
                                    (1, (34, 0, 234, 42), (34, 0, 234, 42), 38, (34, 2, 234, 25), 22),
                                    (2, (34, 43, 234, 82), (34, 43, 234, 82), 16, (34, 26, 234, 44), 16)])
    patch_list(0x8840AB2C, 86, 46, [(0, (5, 1, 29, 42), (5, 1, 29, 42), 0, (5, 2, 29, 30), 0),
                                    (1, (34, 0, 58, 42), (34, 0, 58, 42), 0, (34, 2, 58, 30), 0),
                                    (2, (63, 0, 234, 42), (63, 0, 234, 42), 38, (63, 2, 234, 25), 22),
                                    (3, (34, 43, 234, 79), (34, 43, 234, 79), 16, (34, 26, 234, 44), 16)])

    # T3 Title bar 45->28px, font 38->30 (21px under F1) + K8 lock envelope padding 8->30
    patch_hex(0x88B31AD2, "2d20", "1c20", "T3 TitleHeight portrait 45->28")
    patch_hex(0x88B31B66, "2d20", "1c20", "T3 ClientRectBoth title 45->28")
    patch_hex(0x88B31C9C, "2c30", "1b30", "T3 TitleRectBoth L 44->27")
    patch_hex(0x88B31CB6, "2c31", "1b31", "T3 TitleRectBoth P 44->27")
    patch_hex(0x88B31CF2, "2d20", "1c20", "T3 ClientRectEx2 title 45->28")
    patch_hex(0x88B4FB44, "2620", "1e20", "T3 TitleStyle font 38->30")
    patch_hex(0x88378DE2, "0822", "1e22", "K8 Keylock envelope pad 8->30")

    # Nokia S30+ Global Dark Theme Binary Color/Contrast Fixes (pure visual!)
    if str(ROOT) not in sys.path:
        sys.path.insert(0, str(ROOT))
    import nokia_theme_res
    theme = nokia_theme_res.THEME
    c_focus = nokia_theme_res.get_fw_color_patch_565(theme, "list_focus_highlight")
    c_div   = nokia_theme_res.get_fw_color_patch_565(theme, "list_divider")
    c_bg    = nokia_theme_res.get_fw_color_patch_565(theme, "list_bg")
    c_lbl   = nokia_theme_res.get_fw_color_patch_565(theme, "label_bg")
    c_edit  = nokia_theme_res.get_fw_color_patch_565(theme, "edit_bg")

    patch_hex(0x885D1634, "c043", "00bf", "N1 PopMenu cid=3 keep white font")
    patch_hex(0x88BC744A, "c043", "00bf", "N1 MainMenu softkey cid=3 keep white font")
    patch_hex(0x885D19BE, "06e0", "04e0", "N2 PubWin all alerts use white font (0xffff)")
    patch_hex(0x8806F18C, "46f67e60", encode_thumb_movw(0, c_focus).hex(), "N3 ListStyle focus highlight -> Nokia Blue #0075F6")
    patch_hex(0x8806F1A4, "48f21040", encode_thumb_movw(0, c_div).hex(), "N3 ListStyle divider hairline -> Dark slate #242930")
    patch_hex(0x8806F1CA, "4ef67d70", encode_thumb_movw(0, c_bg).hex(), "N3 ListStyle fallback bg -> Dark #12161C")
    patch_hex(0x88052CF4, "48f21041", encode_thumb_movw(1, c_lbl).hex(), "N4 LabelStyle bg -> Dark #12161C")
    patch_hex(0x88302092, "4ff6ff70", encode_thumb_movw(0, c_edit).hex(), "N5 EditStyle fallback bg -> Dark #12161C")

    # I1-I4 Spanish + Hebrew only
    activos = [i for i in range(83) if struct.unpack_from("<H", img, LANG_TAB + i * 42 + 0x28 - USER_BASE)[0]]
    assert sorted(activos) == sorted(LANG_OFF + [12, 22]), f"I1 langs: {activos}"
    for i in LANG_OFF:
        patch_data(LANG_TAB + i * 42 + 0x28 - USER_BASE, b"\x01\x00", b"\x00\x00", f"I1 lang {i} off")
    patch_hex(0x8833EEC0, "0846", "00bf", "I2 IsLanguageValid keep selection")
    patch_hex(0x8833F76A, "641e", "00bf", "I2 Writing lang skip Auto offset")
    patch_hex(0x88340060, "2046fff776fabdf80010401e884201d12546", "dff82804bdf80010406930b130f8115003e0", "I2 Writing lang list[sel]")
    patch_hex(0x882EE040, "666a42f3400342185b1c", "53089a4302f001034218", "I3 # English only ASCII fields")
    for va, exp_h, new_h, lbl in I4:
        patch_hex(va, exp_h, new_h, f"I4 {lbl}")


def patch_mmi_res(res: bytearray):
    """Apply V4 (26 AR APNs) and T1 (in-place ES strings) keeping EXACT byte size."""
    orig_len = len(res)

    def _cstr(off, text):
        ln = struct.unpack_from("<H", res, off)[0]
        assert len(text) < ln, f"text {text!r} > {ln}B @ 0x{off:x}"
        res[off + 2 : off + 2 + ln] = text + b"\x00" * (ln - len(text))

    def _wstr(off, text):
        ln = struct.unpack_from("<H", res, off)[0]
        enc = text.encode("utf-16le")
        if len(enc) + 2 > ln:
            enc = "AR IMS".encode("utf-16le")
        assert len(enc) + 2 <= ln
        res[off + 2 : off + 2 + ln] = enc + b"\x00" * (ln - len(enc))

    def _campos(idx):
        p = idx + 18
        nlen = struct.unpack_from("<H", res, p)[0]
        cur = p + 2 + nlen
        f = []
        for _ in range(7):
            ln = struct.unpack_from("<H", res, cur)[0]
            f.append(cur)
            cur += 2 + ln
        return p, f

    # V4: 26 Argentina MCC 722 APNs
    found = []
    pos = 0
    while True:
        i = res.find(b"\x02\x00\x05\x00\xd2\x02", pos)
        if i < 0:
            break
        found.append(i)
        pos = i + 6
    assert sorted(found) == sorted(APN_PLAN), f"Unexpected 722 APNs: {[hex(x) for x in found]}"
    for idx in sorted(found):
        acc = APN_PLAN[idx]
        pname, f = _campos(idx)
        if acc == "igual":
            pass
        elif acc == "attach":
            assert res[idx + 13] == 0
            struct.pack_into("<H", res, idx + 8, 0)
            _cstr(f[0], b"")
            _cstr(f[6], b"")
        elif acc == "ims":
            struct.pack_into("<H", res, idx + 8, 0)
            res[idx + 10 : idx + 18] = IMS_FLAGS
            _wstr(pname, "IMS")
            _cstr(f[0], b"")
            _cstr(f[1], b"0.0.0.0")
            _cstr(f[2], b"0.0.0.0")
            _cstr(f[3], b"")
            _cstr(f[4], b"")
            _cstr(f[5], b"ims")
            _cstr(f[6], b"")
        elif acc == "anular":
            struct.pack_into("<H", res, idx + 8, 0)
            _cstr(f[0], b"")
            _cstr(f[3], b"")
            _cstr(f[4], b"")
            ln = struct.unpack_from("<H", res, f[5])[0]
            _cstr(f[5], b"blocked" if ln >= 8 else b"blk")
            _cstr(f[6], b"")
    print(f"  [V4] Patched {len(found)} MCC-722 APNs cleanly")

    # T1: In-place Spanish fixes (Menu, days D L M M J V S, 16 SOS strings)
    def _ptr(sid, lang=10):
        m, i = (sid >> 16) & 0xFF, sid & 0xFFFF
        mb = 0x140 + struct.unpack_from("<I", res, 0x154 + m * 4)[0]
        tb = mb + struct.unpack_from("<I", res, mb + 9 * 4)[0]
        lo = struct.unpack_from("<I", res, tb + lang * 8)[0]
        pe = mb + lo + (i - 1) * 4
        return mb, pe, mb + struct.unpack_from("<I", res, pe)[0]

    def _in_place(sid, old_b, new_b):
        _, _, a = _ptr(sid)
        assert bytes(res[a : a + len(old_b) + 1]) == old_b + b"\x00", f"T1 0x{sid:x}"
        esp = len(old_b) + 1
        while res[a + esp] == 0:
            esp += 1
        assert len(new_b) + 1 <= esp, f"T1 0x{sid:x}: {new_b!r} > {esp}B"
        res[a : a + esp] = new_b + b"\x00" * (esp - len(new_b))

    def _point(sid, dst):
        mb, pe, _ = _ptr(sid)
        struct.pack_into("<I", res, pe, dst - mb)

    _, _, menu = _ptr(0x4000000E)
    _, _, menup = _ptr(0x40000CB0)
    assert bytes(res[menu : menu + 5]) == b"Men\xfa\x00" and bytes(res[menup : menup + 16]) == b"Men\xfa principal\x00\x00"
    _point(0x40000CB0, menu)
    res[menup : menup + 16] = b"D" + b"\x00" * 15
    _point(0x400000D1, menup)
    _in_place(0x400000D2, b"M", b"L")
    _in_place(0x400000D4, b"W", b"M")
    _, _, mie = _ptr(0x400000D4)
    _point(0x400000D3, mie)
    _in_place(0x400000D5, b"T", b"J")
    _in_place(0x400000D6, b"F", b"V")

    sos_pairs = [
        (0x40000E52, b"SOS settings", b"Ajustes SOS"),
        (0x40000E53, b"Emergency SOS call...", b"Llamada SOS..."),
        (0x40000E54, b"to set SOS Number ?", "¿Poner número SOS?".encode("latin1")),
        (0x40000E55, b"SOS turned off", b"SOS desactivado"),
        (0x40000E56, b"NO SOS number", "Sin número SOS".encode("latin1")),
        (0x40000E57, b"SOS aborted", b"SOS anulado"),
        (0x400C00F6, b"SOS Status", b"Estado SOS"),
        (0x400C00F7, b"SOS Number", "Número SOS".encode("latin1")),
        (0x400C00F8, b"SOS Time", b"Tiempo SOS"),
        (0x400C00F9, b"Emergency alert", b"Alerta de SOS"),
        (0x400C00FA, b"SOS HELP", b"AYUDA SOS"),
        (0x400C0100, b"SOS Number Null", "Sin número SOS".encode("latin1")),
        (0x400C0105, b"Now you are in SOS", b"Modo SOS activo"),
        (0x400C010C, b"SOS Message", b"Mensaje SOS"),
        (0x400C010D, b"Emergency,please help me!", "Emergencia, ¡ayúdenme!".encode("latin1")),
        (0x400C010E, b"SOS SMS Status", b"Estado SMS SOS"),
    ]
    for sid, old_b, new_b in sos_pairs:
        _in_place(sid, old_b, new_b)

    # Apply Nokia S30+ theme palette, chrome bars, icons, wallpapers & splash
    if str(ROOT) not in sys.path:
        sys.path.insert(0, str(ROOT))
    import nokia_theme_res
    nokia_theme_res.apply_nokia_theme_to_res(res)

    assert len(res) == orig_len, f"mmi_res size changed: {len(res)} != {orig_len}"
    print(f"  [T1+Nokia] Patched UI strings & Nokia S30+ theme (exact size preserved: {len(res):,} bytes)")


def extract_pac_entry(pac_path: Path, target_name: str) -> bytes:
    data = pac_path.read_bytes()
    file_count, entries_off = struct.unpack_from("<II", data, 52 + 1024)
    ent_sz = 2580
    for i in range(file_count):
        pos = entries_off + i * ent_sz
        e = data[pos : pos + ent_sz]
        sz = struct.unpack_from("<I", e, 1540)[0]
        off = struct.unpack_from("<I", e, 1552)[0]
        fname = e[516:1028].decode("utf-16-le", "ignore").split("\x00", 1)[0]
        if fname == target_name:
            return data[off : off + sz]
    raise RuntimeError(f"PAC entry not found in {pac_path}: {target_name}")


def repack_pac(stock_pac: Path, new_user_bytes: bytes, new_mmi_res_bytes: bytes, out_pac: Path):
    data = stock_pac.read_bytes()
    hdr = bytearray(data[:2124])
    file_count, entries_off = struct.unpack_from("<II", hdr, 52 + 1024)
    ent_sz = 2580

    entries = []
    for i in range(file_count):
        pos = entries_off + i * ent_sz
        e = bytearray(data[pos : pos + ent_sz])
        sz = struct.unpack_from("<I", e, 1540)[0]
        off = struct.unpack_from("<I", e, 1552)[0]
        name_raw = bytes(e[516:1028]).decode("utf-16-le", "ignore").split("\x00", 1)[0]
        fid_raw = bytes(e[4:516]).decode("utf-16-le", "ignore").split("\x00", 1)[0]
        payload = data[off : off + sz] if (sz > 0 and off > 0) else b""
        entries.append((e, fid_raw, name_raw, payload))

    out = bytearray(hdr)
    cur_data_off = entries_off + file_count * ent_sz
    entry_table_pos = len(out)
    out.extend(b"\x00" * (file_count * ent_sz))

    rep_u = False
    rep_r = False
    for idx, (e, fid, fname, payload) in enumerate(entries):
        if fname == "EXEC_USER_IMAGE.bin":
            payload = new_user_bytes
            rep_u = True
        elif fname == "mmi_res_240X320.bin":
            payload = new_mmi_res_bytes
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
        out[entry_table_pos + idx * ent_sz : entry_table_pos + (idx + 1) * ent_sz] = e

    if not rep_u or not rep_r:
        raise RuntimeError(f"Missing PAC entry replacement: USER={rep_u}, MMI_RES={rep_r}")

    struct.pack_into("<I", out, 48, len(out))
    wcrc1 = sprd_crc16(bytes(out[:2120]))
    wcrc2 = sprd_crc16(bytes(out[2124:]))
    struct.pack_into("<HH", out, 0x848, wcrc1, wcrc2)
    assert len(out) == cur_data_off, f"PAC size mismatch: {len(out)} vs {cur_data_off}"
    out_pac.write_bytes(bytes(out))

    chk = out_pac.read_bytes()
    assert struct.unpack_from("<HH", chk, 0x848) == (sprd_crc16(chk[:2120]), sprd_crc16(chk[2124:])), "PAC CRC mismatch!"
    c_cnt, c_off = struct.unpack_from("<II", chk, 52 + 1024)
    assert c_cnt == file_count
    for idx in range(c_cnt):
        e = chk[c_off + idx * ent_sz : c_off + (idx + 1) * ent_sz]
        sz = struct.unpack_from("<I", e, 1540)[0]
        off = struct.unpack_from("<I", e, 1552)[0]
        fname = e[516:1028].decode("utf-16-le", "ignore").split("\x00", 1)[0]
        p = chk[off : off + sz] if (sz > 0 and off > 0) else b""
        if fname == "EXEC_USER_IMAGE.bin":
            assert hashlib.sha256(p).hexdigest() == hashlib.sha256(new_user_bytes).hexdigest()
        elif fname == "mmi_res_240X320.bin":
            assert hashlib.sha256(p).hexdigest() == hashlib.sha256(new_mmi_res_bytes).hexdigest()
        else:
            assert hashlib.sha256(p).hexdigest() == hashlib.sha256(entries[idx][3]).hexdigest(), f"SHA mismatch on {fname}"
    print(f"PAC verified OK: EXEC_USER_IMAGE.bin + mmi_res_240X320.bin updated, other {file_count - 2} entries SHA-256 identical, wCRC1=0x{wcrc1:04x}, wCRC2=0x{wcrc2:04x}.")


def compile_payload():
    OUT_DIR.mkdir(parents=True, exist_ok=True)

    # 0. Sync C theme header from declarative theme_nokia.json
    if str(ROOT) not in sys.path:
        sys.path.insert(0, str(ROOT))
    import nokia_theme_res
    gen_h = nokia_theme_res.generate_c_theme_header()
    print(f"Synced {gen_h.name} from theme_nokia.json")

    # 1. Compile & Link
    reg_apps = load_apps_registry()
    app_incs = []
    app_srcs = []
    for app in reg_apps:
        inc_dir = app.get("include_dir")
        src_rel = app.get("source")
        src_list = app.get("sources")
        if inc_dir:
            app_incs.append(f"-I{inc_dir}")
        if src_rel:
            app_srcs.append(src_rel)
        if src_list:
            app_srcs.extend(src_list)

    objs = []
    su_files = []
    obj_dir = OUT_DIR / "obj"
    obj_dir.mkdir(parents=True, exist_ok=True)
    for src in [*SRCS, *app_srcs, *TOOLCHAIN_SRCS]:
        stem = Path(src).with_suffix("").as_posix().replace("/", "__")
        obj = obj_dir / f"{stem}.o"
        run_checked([GCC, *CFLAGS, "-Iinclude", *app_incs, "-fstack-usage", "-c", src, "-o", obj])
        objs.append(obj)
        su_files.append(obj.with_suffix(".su"))
    run_checked([GCC, *CFLAGS, "-T", "custom.ld", *objs, *LINK_LIBS, "-o", str(ELF_PATH)])
    hdrs = run_checked([OBJDUMP, "-h", ELF_PATH]).stdout
    for line in hdrs.splitlines():
        parts = line.split()
        if len(parts) >= 3 and parts[1] in (".data", ".bss"):
            assert int(parts[2], 16) == 0, f"Non-zero {parts[1]} size: {parts[2]}"
    disasm = run_checked([OBJDUMP, "-d", ELF_PATH]).stdout
    gate_unaligned(disasm)
    frames = gate_stack_frames(su_files)
    gate_call_chain(disasm, frames)
    run_checked([OBJCOPY, "-O", "binary", ELF_PATH, BIN_PATH])

    payload = BIN_PATH.read_bytes()
    print(f"Compiled payload size: {len(payload)} bytes (limit {PAYLOAD_MAX} bytes)")
    if len(payload) == 0 or len(payload) > PAYLOAD_MAX:
        raise RuntimeError(f"Invalid payload size: {len(payload)}")

    syms = load_elf_symbols(ELF_PATH)
    req_syms = [
        "sms_v2_hook_boot_post_nv17",
        "sms_v2_hook_get_max_me",
        "sms_v2_hook_nv17_write",
        "sms_v2_hook_nv8_get",
        "sms_v2_hook_nv8_set",
        "sms_v2_hook_nv8_lock_list",
        "sms_v2_hook_set_folder_nibble",
        "sms_v2_hook_set_folder_nibble_fast",
        "sms_v2_hook_get_folder_nibble",
        "sms_v2_hook_bootread_me",
        "sms_v2_hook_send_cnf",
        "sms_v2_hook_status_cnf",
        "sms_v2_hook_sms_ind",
        "sms_v2_hook_status_rep",
        "sms_v2_hook_enter_main",
        "sms_v2_hook_enter_main_pre",
        "sms_v2_hook_enter_box_entry",
        "sms_v2_hook_enter_new_sms",
        "sms_v2_hook_show_msg",
        "sms_v2_hook_alert_read",
        "sms_v2_hook_incoming_refresh",
        "sms_v2_hook_write_with_data",
        "sms_v2_hook_font_conv",
        "g_v2000_mainmenu_table",
        "v2000_hook_mainmenu_get_item",
        "v2000_hook_focus_dispatch",
        "hebrew_cal_menu_entry",
        "zmanim_menu_entry",
        "epub_reader_menu_entry",
        "games_menu_entry",
    ]
    for s in req_syms:
        if s not in syms:
            raise RuntimeError(f"Missing required ELF symbol: {s}")
        print(f"  sym {s:38s} = 0x{syms[s]:08x}")
    for app in reg_apps:
        entry_sym = app.get("entry_symbol", "")
        if entry_sym:
            if entry_sym not in syms:
                raise RuntimeError(f"Missing registered app entry symbol: {entry_sym}")
            print(f"  app {app['name']:16s} {entry_sym:19s} = 0x{syms[entry_sym]:08x}")
    return payload, syms, reg_apps


def build_payload_only():
    payload, _syms, _apps = compile_payload()
    print(f"OK payload {len(payload)} B: gates superados (sin tocar ROM stock).")


def build(orderlist_va=None, skip_orderlist_fix=False):
    payload, syms, reg_apps = compile_payload()

    # 2. Prepare Stock V05 EXEC_USER_IMAGE copy
    orig = bytearray(STOCK_USER_IMG.read_bytes())
    orig_sha = hashlib.sha256(orig).hexdigest()
    if orig_sha != STOCK_USER_SHA256:
        raise RuntimeError(f"{STOCK_USER_IMG.name} no es el de Stock V05 10222025: SHA256={orig_sha}")
    orig_dhtb_sz = struct.unpack_from("<I", orig, 0x30)[0]
    assert orig_dhtb_sz == len(orig) - 0x200, f"Unexpected DHTB size: 0x{orig_dhtb_sz:x} vs 0x{len(orig)-0x200:x}"

    pad_needed = (PAYLOAD_BASE - USER_BASE) - len(orig)
    if pad_needed < 0:
        raise RuntimeError(f"Stock image overlaps PAYLOAD_BASE: len=0x{len(orig):x}")
    img = orig + bytearray(b"\xFF" * pad_needed) + bytearray(payload)
    while len(img) % 16 != 0:
        img.append(0xFF)
    struct.pack_into("<I", img, 0x30, len(img) - 0x200)

    # 3. Apply & Capstone-verify every inline hook
    cs = Cs(CS_ARCH_ARM, CS_MODE_THUMB)

    def apply_patch(va: int, expect_mnem, new_bytes: bytes, desc: str):
        off = va - USER_BASE
        old_bytes = bytes(img[off : off + len(new_bytes)])
        pre = [(ins.mnemonic, ins.op_str) for ins in cs.disasm(old_bytes, va)]
        if expect_mnem is not None:
            assert pre and pre[0][0].startswith(expect_mnem), f"{desc}: unexpected pre-insn @ 0x{va:08x}: {pre}"
        img[off : off + len(new_bytes)] = new_bytes
        post = [f"{ins.mnemonic} {ins.op_str}" for ins in cs.disasm(new_bytes, va)]
        assert len(post) >= 1, f"{desc}: Capstone failed to decode patched bytes @ 0x{va:08x}"
        pre_s = f"{pre[0][0]} {pre[0][1]}" if pre else old_bytes.hex()
        print(f"  PATCH 0x{va:08x} ({len(new_bytes):2d}B) [{desc}]: {pre_s} -> {' ; '.join(post)}")

    print("\n== Colleague Stable Patches (K1-K8, V1-V3, B1-B3, L1, T3, I1-I4) ==")
    apply_colleague_user_patches(img, apply_patch)

    apply_orderlist_pool_fix(img, cs, apply_patch, orderlist_va, skip_orderlist_fix)

    print("\n== F1 Font Scale + Messages V2 Hardware Hooks ==")
    # F1 Font Scaler
    apply_patch(0x8801BD34, "mov", encode_thumb_branch(0x8801BD34, syms["sms_v2_hook_font_conv"], False), "F1 GUI_ConvertSize -> hook")

    # Boot & NV1500 capacity & storage hooks
    apply_patch(0x885e7d20, "blx", encode_thumb_branch(0x885e7d20, syms["sms_v2_hook_boot_post_nv17"], True), "Boot post-NV17 init")
    apply_patch(0x88aae3a6, "ldr", encode_thumb_branch(0x88aae3a6, syms["sms_v2_hook_get_max_me"], False), "GetMaxSmsNumCB 1500")
    apply_patch(0x88aae470, "cbz", encode_thumb_branch(0x88aae470, syms["sms_v2_hook_nv17_write"], False), "NV17 write sanitize")
    apply_patch(0x88aae3f8, "push", encode_thumb_branch(0x88aae3f8, syms["sms_v2_hook_nv8_get"], False), "NV8 get bit")
    apply_patch(0x88aae422, "push", encode_thumb_branch(0x88aae422, syms["sms_v2_hook_nv8_set"], False), "NV8 set bit")
    apply_patch(0x88b3d910, "push", encode_thumb_branch(0x88b3d910, syms["sms_v2_hook_nv8_lock_list"], False), "NV8 lock list 1500 fix")
    apply_patch(0x885e8f2c, "ldr", encode_thumb_branch(0x885e8f2c, syms["sms_v2_hook_set_folder_nibble"], False), "NV17 set folder")

    # 12-byte inline folder nibble write in 0x88b3e6f4..0x88b3e6ff
    p_fldr = encode_thumb_branch(0x88b3e6f4, syms["sms_v2_hook_set_folder_nibble_fast"], True) + (b"\x00\xbf" * 4)
    apply_patch(0x88b3e6f4, "add", p_fldr, "Inline NV17 set nibble")

    # 12 bytes: rutina de borrado (rec_id=r5) leia nv17 como uint32[rec]; equivalente V05 del 0x880BF0E8 de V09
    off_del = 0x880b61e0 - USER_BASE
    assert bytes(img[off_del : off_del + 12]) == bytes.fromhex("07eb850000f58050d0f8480c"), "NV17 delete site: bytes inesperados"
    p_del = struct.pack("<H", 0x4628) + encode_thumb_branch(0x880b61e2, syms["sms_v2_hook_get_folder_nibble"], True) + (b"\x00\xbf" * 3)
    apply_patch(0x880b61e0, "add", p_del, "Delete SMS: NV17 folder nibble")

    # 14-byte inline BootRead1 (rec_id=r7, time=[sp+0x144]) and BootRead2 (rec_id=r6, time=[sp+0x144])
    p_br1 = (
        struct.pack("<H", 0x4638) +               # mov r0, r7
        struct.pack("<HH", 0xF20D, 0x1144) +      # addw r1, sp, #0x144
        encode_thumb_branch(0x88b5b944, syms["sms_v2_hook_bootread_me"], True) +
        struct.pack("<H", 0x4601) +               # mov r1, r0
        struct.pack("<H", 0xBF00)                 # nop
    )
    apply_patch(0x88b5b93e, "ldr", p_br1, "BootRead1 RTC+nibble")

    p_br2 = (
        struct.pack("<H", 0x4630) +               # mov r0, r6
        struct.pack("<HH", 0xF20D, 0x1144) +      # addw r1, sp, #0x144
        encode_thumb_branch(0x88b5bd38, syms["sms_v2_hook_bootread_me"], True) +
        struct.pack("<H", 0x4601) +               # mov r1, r0
        struct.pack("<H", 0xBF00)                 # nop
    )
    apply_patch(0x88b5bd32, "ldr", p_br2, "BootRead2 RTC+nibble")

    # Signal Switch hooks (Status CNF / Send CNF / MT SMS Ind / Delivery Status Report)
    apply_patch(0x885e8094, "bl", encode_thumb_branch(0x885e8094, syms["sms_v2_hook_status_cnf"], True), "MMISMS Status CNF")
    apply_patch(0x885e80a2, "bl", encode_thumb_branch(0x885e80a2, syms["sms_v2_hook_send_cnf"], True), "MMISMS Send CNF")
    apply_patch(0x885e80b2, "bl", encode_thumb_branch(0x885e80b2, syms["sms_v2_hook_sms_ind"], True), "MMISMS MT Ind")
    apply_patch(0x885e80c0, "bl", encode_thumb_branch(0x885e80c0, syms["sms_v2_hook_status_rep"], True), "MMISMS Status Rep")

    # SMS App Entry & Colleague Extra SMS Hooks
    apply_patch(0x8836f6d2, "movs", encode_thumb_branch(0x8836f6d2, syms["sms_v2_hook_enter_main_pre"], False), "EnterMainSms -> V2 Pre-Check")
    apply_patch(0x88388d08, "b", encode_thumb_branch(0x88388d08, syms["sms_v2_hook_enter_main"], False), "EnterSmsMainMenu -> V2")
    apply_patch(0x8838b124, "push", encode_thumb_branch(0x8838b124, syms["sms_v2_hook_enter_box_entry"], False), "EnterMessageBox -> V2")
    apply_patch(0x880c0f66, "b", encode_thumb_branch(0x880c0f66, syms["sms_v2_hook_enter_new_sms"], False), "WriteNewMsg -> V2 Compose")
    apply_patch(0x88388ff0, "push", encode_thumb_branch(0x88388ff0, syms["sms_v2_hook_write_with_data"], False), "WriteMsgWithData -> V2 Compose")
    apply_patch(0x88390930, "push", encode_thumb_branch(0x88390930, syms["sms_v2_hook_show_msg"], False), "OpenShowMsg -> Thread V2")
    apply_patch(0x883909ac, "push", encode_thumb_branch(0x883909ac, syms["sms_v2_hook_show_msg"], False), "OpenChatShowMsg -> Thread V2")
    apply_patch(0x885c88e2, "movs", encode_thumb_branch(0x885c88e2, syms["sms_v2_hook_alert_read"], True) + bytes.fromhex("24e0"), "Alert 'Leer' -> Thread/List V2 (skip 0x88B3C686)")
    apply_patch(0x885c8b82, "bl", encode_thumb_branch(0x885c8b82, syms["sms_v2_hook_incoming_refresh"], True), "Incoming SMS -> Live refresh / prompt")

    # Global Screenshot Hook (long-press Green = MSG_KEYLONG_GREEN 0xFC05 -> E:\Screenshots\shot_NNNN.bmp)
    apply_patch(0x8835a9a4, "bl", encode_thumb_branch(0x8835a9a4, syms["v2000_hook_focus_dispatch"], True),
                "Global Screenshot hook (KEYLONG_GREEN -> BMP)")

    # MainMenu Extension (9 -> 13 items: +Cal. Hebreo 189, +Zmanim 196, +Lector 205, +Juegos 206)
    apply_patch(0x8839fcde, "movs", bytes.fromhex("0d27"), "MainMenu GetStaticItemData count 9->13")
    apply_patch(0x8839fdd8, "movs", bytes.fromhex("0d25"), "MainMenu GetStaticMenuList count 9->13")
    off_tbl = 0x8839fe40 - USER_BASE
    assert bytes(img[off_tbl : off_tbl + 4]) == struct.pack("<I", 0x8841565C), "Unexpected MainMenu table pool word"
    img[off_tbl : off_tbl + 4] = struct.pack("<I", syms["g_v2000_mainmenu_table"])
    print(f"  DATA  0x8839fe40 ( 4B) [MainMenu static table -> g_v2000_mainmenu_table[13]]: 0x8841565c -> 0x{syms['g_v2000_mainmenu_table']:08x}")
    apply_patch(0x88bc90a6, "bl", encode_thumb_branch(0x88bc90a6, syms["v2000_hook_mainmenu_get_item"], True),
                "MainMenu Matrix GetStaticItemData -> V2000 wrapper")

    # 4. Base on friend's FOX_S30 mmi_res_240X320.bin + inject MainMenu slots 189/196/205/206
    print("\n== mmi_res_240X320.bin (FOX_S30 Base + MainMenu Icons 189/196/205/206) ==")
    if str(ROOT) not in sys.path:
        sys.path.insert(0, str(ROOT))
    import nokia_theme_res  # antes faltaba aca: la build completa moria con NameError
    res = bytearray(extract_pac_entry(FOX_PAC, "mmi_res_240X320.bin"))
    nokia_theme_res.apply_fox_new_app_icons_to_res(res)
    OUT_MMI_RES.write_bytes(bytes(res))
    res_sha = hashlib.sha256(res).hexdigest()
    print(f"Wrote {OUT_MMI_RES} ({len(res)} bytes, SHA256={res_sha})")

    OUT_USER_IMG.write_bytes(bytes(img))
    user_sha = hashlib.sha256(img).hexdigest()
    print(f"Wrote {OUT_USER_IMG} ({len(img)} bytes, SHA256={user_sha})")

    repack_pac(FOX_PAC, bytes(img), bytes(res), OUT_PAC)
    DELIVERY_PAC.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(OUT_PAC, DELIVERY_PAC)
    pac_sha = hashlib.sha256(OUT_PAC.read_bytes()).hexdigest()
    print(f"Wrote {OUT_PAC} ({OUT_PAC.stat().st_size} bytes, SHA256={pac_sha})")
    print(f"Copied ready-to-flash ROM -> {DELIVERY_PAC}")


def main():
    ap = argparse.ArgumentParser(description="Build ROM UNIWA V2000 SMS V2 (Stock V05)")
    ap.add_argument("--orderlist-va", type=lambda x: int(x, 0), default=None,
                    help="VA verificada del 'mov.w rX,#0x22222222' de MMISMS_CreateOrderList en V05")
    ap.add_argument("--sin-fix-orderlist", action="store_true",
                    help="NO aplicar el fix anti-bootloop (riesgo alto con 1500 SMS)")
    ap.add_argument("--solo-payload", action="store_true",
                    help="Compilar y pasar los gates del payload C sin tocar la ROM stock")
    a = ap.parse_args()
    if a.solo_payload:
        build_payload_only()
        return
    build(a.orderlist_va, a.sin_fix_orderlist)


if __name__ == "__main__":
    main()
