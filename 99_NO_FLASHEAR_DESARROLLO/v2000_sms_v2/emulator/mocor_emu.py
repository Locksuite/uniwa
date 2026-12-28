"""Semi-native MOCOR 20A (UNIWA V2000 / UMS9117) Unicorn Emulator.

Executes real Stock V05 Thumb-2 code from out/EXEC_USER_IMAGE.bin wherever feasible
(GUI_FillRect + UILAYER, GUISTR_Width, IGUICTRL_GetCtrlHandle, EDIT_GetString,
IM_GetType/IM_GetMethod, Tm2Second/Second2Tm/GetCurTimeSec, NV_ReadSmsItem,
GetBoxCount/GetOrderByBox/GetAddrByOrder, MMI_RegWinIdNameArr/MMI_GetWinIdName)
while guarding heap (redzones + UAF), stack boundaries, StatusBar (y < 18),
forbidden APIs, infinite loops, and unmapped/ROM writes with symbolic fault traces.
"""

from __future__ import annotations

import datetime
import json
import os
import struct
from pathlib import Path
from typing import Any

from PIL import Image, ImageDraw, ImageFont
from unicorn import (
    UC_ARCH_ARM,
    UC_ERR_OK,
    UC_HOOK_BLOCK,
    UC_HOOK_CODE,
    UC_HOOK_MEM_INVALID,
    UC_HOOK_MEM_READ,
    UC_HOOK_MEM_WRITE,
    UC_MEM_FETCH_PROT,
    UC_MEM_FETCH_UNMAPPED,
    UC_MEM_READ_UNMAPPED,
    UC_MEM_WRITE_PROT,
    UC_MEM_WRITE_UNMAPPED,
    UC_MODE_ARM,
    UC_PROT_EXEC,
    UC_PROT_READ,
    UC_PROT_WRITE,
    Uc,
    UcError,
)
from unicorn.arm_const import (
    UC_ARM_REG_CPSR,
    UC_ARM_REG_LR,
    UC_ARM_REG_PC,
    UC_ARM_REG_R0,
    UC_ARM_REG_R1,
    UC_ARM_REG_R2,
    UC_ARM_REG_R3,
    UC_ARM_REG_SP,
    UC_CPU_ARM_CORTEX_A7,
)

from .symbols import (
    MocorAssertionError,
    MocorFault,
    MocorForbiddenApiError,
    MocorHeapError,
    MocorInfiniteLoopError,
    MocorMemoryFault,
    MocorStackOverflowError,
    MocorStatusBarError,
    SymbolTable,
    format_fault_report,
)

ROOT = Path(__file__).resolve().parents[1]
STOCK_DIR = ROOT.parent / "scratch" / "fw_b28b"
OUT_DIR = ROOT / "out"
DEFAULT_USER_IMG = OUT_DIR / "EXEC_USER_IMAGE.bin"
DEFAULT_ELF_PATH = OUT_DIR / "sms_v2.elf"

USER_BASE = 0x88000000
USER_MAP_SIZE = 0x00FF0000  # 0x88000000 .. 0x88FEFFFF (ROM XIP)
STUB_PAGE = 0x88FF0000
STUB_SIZE = 0x2000          # 0x88FF0000 .. 0x88FF1FFF
STOP_LR = 0x88FF0000
IM_GUID_STUB = 0x88FF0100
IM_VTABLE = 0x88FF0200

MMI_RAM_BASE = 0x81700000
MMI_RAM_SIZE = 0x00500000   # 0x81700000 .. 0x81BFFFFF
TIMER_PARAM_RAM = 0x81BF0000

LCD_W = 240
LCD_H = 320
STATUSBAR_H = 18
LCD_FB_BASE = 0x82000000
LCD_FB_SIZE = 0x26000       # Covers 240*320*2 = 153,600 B (0x25800) with guard pages around
LCD_FB_BYTES = LCD_W * LCD_H * 2
STATUSBAR_BYTES = STATUSBAR_H * LCD_W * 2

HEAP_BASE = 0x82200000
HEAP_SIZE = 0x00800000      # 0x82200000 .. 0x829FFFFF
REDZONE_SIZE = 16
REDZONE_HEAD_PATTERN = b"\xA5\x5A\x5A\xA5" * 4
REDZONE_TAIL_PATTERN = b"\x5A\xA5\xA5\x5A" * 4

STACK_BASE = 0x82FD8000     # Unmapped guard pages immediately below & above
STACK_TOP = 0x82FE0000      # 32 KB stack
STACK_GUARD_PAD = 0x100

WIN_NAME_GUARD_BASE = 0x83000000
WIN_NAME_GUARD_SIZE = 0x3000
STOCK_WIN_NAME_MOD7_VA = 0x8840B44C
STOCK_WIN_NAME_MOD7_BYTES = 10000  # 200 entries * 50 B (0x8840b44c..0x8840db5c)
WIN_NAME_TABLE_MOD7 = WIN_NAME_GUARD_BASE + WIN_NAME_GUARD_SIZE - STOCK_WIN_NAME_MOD7_BYTES  # 0x830008F0

WIN_LIST = 0x003E0001
WIN_OPT = 0x003E0002
WIN_THREAD = 0x003E0003
WIN_COMPOSE = 0x003E0004
WIN_SETTINGS = 0x003E0005
WIN_DIALOG = 0x003E0006

WIN_NAMES = {
    WIN_LIST: "WIN_SMSV2_LIST",
    WIN_OPT: "WIN_SMSV2_OPTIONS",
    WIN_THREAD: "WIN_SMSV2_THREAD",
    WIN_COMPOSE: "WIN_SMSV2_COMPOSE",
    WIN_SETTINGS: "WIN_SMSV2_SETTINGS",
    WIN_DIALOG: "WIN_SMSV2_DIALOG",
}


def load_registered_apps(root: Path = ROOT) -> list[dict[str, Any]]:
    """Load enabled Phase 4 apps from apps_registry.json and register their WIN_IDs."""
    reg_path = root / "apps_registry.json"
    apps: list[dict[str, Any]] = []
    if reg_path.is_file():
        data = json.loads(reg_path.read_text(encoding="utf-8"))
        for app in data.get("apps", []):
            if app.get("enabled", True):
                apps.append(app)
                wid_s = app.get("win_id")
                wname = app.get("win_name")
                if wid_s and wname:
                    WIN_NAMES[int(wid_s, 16)] = wname
    return apps


def _sync_catalog_win_names() -> None:
    cat_path = ROOT.parent.parent / ".agents" / "skills" / "mocor-v2000" / "references" / "mocor_abi_catalog.json"
    if cat_path.is_file():
        try:
            cat = json.loads(cat_path.read_text(encoding="utf-8"))
            for wid_s, wname in cat.get("window_id_registry", {}).get("allocated", {}).items():
                if str(wname).startswith("WIN_"):
                    WIN_NAMES.setdefault(int(wid_s, 16), wname)
        except Exception:
            pass


_sync_catalog_win_names()
load_registered_apps()

KEY_NAME_TO_MSG = {
    "up": 0xFA01,
    "down": 0xFA02,
    "left": 0xFA03,
    "right": 0xFA04,
    "green": 0xFA05,
    "call": 0xFA05,
    "1": 0xFA08,
    "2": 0xFA09,
    "3": 0xFA0A,
    "4": 0xFA0B,
    "5": 0xFA0C,
    "6": 0xFA0D,
    "7": 0xFA0E,
    "8": 0xFA0F,
    "9": 0xFA10,
    "star": 0xFA11,
    "*": 0xFA11,
    "0": 0xFA12,
    "hash": 0xFA13,
    "#": 0xFA13,
    "ok": 0xFA16,
    "lsk": 0xFA16,
    "cancel": 0xFA17,
    "rsk": 0xFA17,
    "back": 0xFA17,
    "red": 0xFA18,
    "web": 0xFA1B,
    "center": 0xFA1B,
    "enter": 0xFA1B,
    "long_0": 0xFC12,
    "long_cancel": 0xFC17,
    "long_star": 0xFC11,
    "long_hash": 0xFC13,
    "rep_up": 0xFE01,
    "rep_down": 0xFE02,
    "rep_cancel": 0xFE17,
}

# MOCOR epoch 1980-01-01 00:00:00 UTC (verified in Tm2Second 0x880c38e6: movw r4, #0x7bc = 1980)
MOCOR_EPOCH = datetime.datetime(1980, 1, 1, tzinfo=datetime.timezone.utc)

# Multitap table matching Nokia Spanish keypad
MULTITAP_MAP = {
    0xFA08: ".,?!1",
    0xFA09: "abc2",
    0xFA0A: "def3",
    0xFA0B: "ghi4",
    0xFA0C: "jkl5",
    0xFA0D: "mno6",
    0xFA0E: "pqrs7",
    0xFA0F: "tuv8",
    0xFA10: "wxyz9",
    0xFA12: " 0",
}

# Precomputed RGB565 -> RGB888 3-byte LUT for fast framebuffer conversion
_RGB565_BYTES_LUT: list[bytes] = [
    bytes((
        ((c >> 11) & 0x1F) * 255 // 31,
        ((c >> 5) & 0x3F) * 255 // 63,
        (c & 0x1F) * 255 // 31,
    ))
    for c in range(65536)
]


def rgb565_to_rgb888(c: int) -> tuple[int, int, int]:
    c &= 0xFFFF
    return (
        ((c >> 11) & 0x1F) * 255 // 31,
        ((c >> 5) & 0x3F) * 255 // 63,
        (c & 0x1F) * 255 // 31,
    )


def rgb888_to_rgb565(r: int, g: int, b: int) -> int:
    return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | ((b & 0xF8) >> 3)


def ascii_to_bcd_bytes(num_str: str) -> tuple[int, int, bytes]:
    """Return (bcd_len, ton, packed_bcd_digits) matching Stock GetAddrByOrder (0x88388ffc).

    Note: 0x88b42a66 computes (ton >> 4): 1 = international ('+'), 2 = national, 5 = alpha.
    sms_v2_bcd_to_ascii checks (ton & 0x70) == 0x10 for '+'. So 0x11 and 0x21 satisfy both.
    """
    s = num_str.strip()
    ton = 0x11 if s.startswith("+") else 0x21
    digits = "".join(ch for ch in s if ch.isdigit())
    nibbles = [int(ch) for ch in digits]
    if len(nibbles) & 1:
        nibbles.append(0x0F)
    packed = bytes(((nibbles[i] & 0x0F) | ((nibbles[i + 1] & 0x0F) << 4)) for i in range(0, len(nibbles), 2))
    return (len(packed), ton, packed)


# Shimmed kernel veneers & Stock UI/RTOS hooks.
# NOTE: GUI_FillRect (0x880b0310), GUISTR_Width (0x885e9a80), IGUICTRL_GetCtrlHandle (0x88b4d25c),
# EDIT_GetString (0x880aa19e), IM_GetType (0x88064d1a), IM_GetMethod (0x88064d2c),
# Tm2Second (0x880c36a2), Second2Tm (0x880c37c6), GetCurTimeSec (0x880b2b88),
# NV_ReadSmsItem (0x88aae34a), GetBoxCount (0x88b3cdc0), GetOrderByBox (0x88b3be1a),
# GetAddrByOrder (0x88388ffc), MMI_RegWinIdNameArr (0x885fa99a), and MMI_GetWinIdName (0x885fa9b6)
# all run NATIVELY as real ARM/Thumb-2 code from EXEC_USER_IMAGE.bin!
SDK_HOOKS: dict[int, str] = {
    # RTOS / Kernel veneers
    0x8809E1FC: "SCI_ALLOCA",
    0x8809E3DC: "SCI_ALLOCA_EX",
    0x8809E42C: "SCI_ALLOC",
    0x8809E444: "SCI_FREE",
    0x8809E484: "SCI_MEMCPY",
    0x8809E48C: "SCI_MEMCPY",
    0x8809E45C: "SCI_MEMCLR",
    0x8809E49C: "SCI_MEMCLR_EX",
    0x8809E494: "strlen",
    0x8809E424: "memcmp",
    0x8809E4AC: "sprintf",
    0x8809E464: "TraceLow",
    0x8809E434: "SCI_Trace",
    0x8809DF54: "SCI_TraceErr",
    0x8809E404: "SCI_Assert",
    0x8809E1C4: "TM_GetSysTime",
    0x8809E204: "TM_GetSysDate",
    0x8809E1B4: "EFS_NvRead",
    0x8809DE04: "EFS_NvWrite",
    0x8809DF3C: "MNSMS_ReadSms",
    0x8809DF94: "MNSMS_GetSmsNum",
    0x8809DFB4: "MNSMS_UpdateSmsStatus",
    0x8809DA8C: "LCD_MemSet16",
    # NV & Font leaves (Stock GUISTR_Width / GUI_FillRect call these leaves)
    0x885FAC34: "MMINV_Read",
    0x885FAD18: "MMINV_Write",
    0x8833E90E: "MMISET_GetCurrentLanguageType",
    0x8801BDA6: "GetStringWidth",
    0x8801C164: "GetFontHeight",
    # Text drawing & LCD flush
    0x885EB3DA: "GUISTR_DrawTextInRect",
    0x88AD21CC: "StoreUpdateRect",
    # MMK window & control manager (UI framework)
    0x88B2745C: "MMK_CreateWin",
    0x885FA242: "MMK_CloseWin",
    0x88B280E6: "MMK_IsOpenWin",
    0x88B28654: "MMK_GetFocusWin",
    0x88B28682: "MMK_IsFocusWin",
    0x8835C024: "MMK_SetActiveCtrl",
    0x8835C12C: "MMK_SetAtvCtrl",
    0x8835C422: "MMK_SetCtrlDisableActive",
    0x8835BEC0: "MMK_GetCtrlHandle",
    0x8835BE9A: "MMK_GetCtrlPtr",
    0x88B287E2: "MMK_GetWinAddData",
    0x88B28724: "MMK_GetWinAddDataPtr",
    0x88B287CA: "MMK_SetWinAddData",
    0x8835A552: "MMK_SendMsg",
    0x8835A610: "MMK_PostMsg",
    0x8835BC04: "MMK_CreateControl",
    0x88B29C5C: "MMK_StartWinTimer",
    0x88B29C9A: "MMK_StopTimer",
    0x88B27502: "MMK_ConvIdToHandle",
    0x887E5BAA: "GUIAPICTRL_SetRect",
    0x887E5C40: "GUIAPICTRL_SetBothRect",
    # EDIT mutators (EDIT_GetString runs natively!)
    0x880AA1DA: "EDIT_SetString",
    0x880AA2CC: "EDIT_ClearAllStr",
    0x880AA552: "EDIT_SetDividingLine",
    0x880AA572: "EDIT_SetHandleRedKey",
    0x880AA620: "EDIT_SetSoftkey",
    0x880AA6C4: "EDIT_SetStyle",
    0x88AF75AE: "EDIT_SetDispImIcon",
    0x88AF7602: "EDIT_SetFont",
    # MMISMS / Phonebook / SIM / Stock windows
    0x885E7DCE: "SMS_IsInit",
    0x885E8A6E: "SMS_IsOrderReady",
    0x88AF7C52: "PB_GetNameByNumber",
    0x88B3B80C: "GetPBName_Stock",
    0x880B84E8: "SMS_ReadByOrder",
    0x885E9018: "SMS_GetReadContent",
    0x885C74AE: "SMS_ExtractReadBody",
    0x885E8732: "GetCurOrderId",
    0x885C8994: "ShowNewMsgPrompt",
    0x88B64DF6: "WriteMsgWithData_Stock",
    0x8836F6D6: "EnterStockSmsInitResume",
    0x88B3D424: "MMISMS_RefreshOrder1",
    0x88B3D4AC: "MMISMS_RefreshOrder2",
    0x88B4116C: "ClearDestList",
    0x88B41178: "AppendDestAddr",
    0x880B8EC0: "SendSmsWithData",
    0x88360E4A: "IsSimOk",
    0x88360E86: "GetSimAvailNum",
    0x88B04240: "GetAnsOrigSim",
    0x88B0435A: "GetPrefSim",
    0x88B5BFE8: "GetPBName",
    0x88AF7B52: "OpenPBPicker",
    0x88AF7D2A: "PB_GetSelectCount",
    0x88AF7B88: "PB_GetSelectNumber",
    0x88B656A4: "MMIPB_ExtractToDest",
    0x88389410: "MMISMS_SaveNumToPB",
    0x88349F16: "MakeCall",
    0x885E9040: "UpdateSmsIcon",
    0x88B3C388: "UpdateUnreadUI",
    0x88B7241C: "EnterTemplatesWin",
    0x8838DD9C: "EnterSimMsgWin",
    0x88384F46: "EnterVoicemailWin",
    0x88B55F20: "EnterCellBcastWin",
    0x88B73010: "EnterStockSetWin",
    0x88B72CE6: "EnterClassicSms",
    # Framebuffer, GUIWIN, Backlight, Lang, Dispatch & SFS Internal (ROM V3+)
    0x8809E414: "SCI_GetTickCount",
    0x8835A3A0: "MMK_DispatchMsgToHandle",
    0x883345E8: "GUILCD_GetPixelFormat",
    0x880AD228: "GUILCD_GetLayerInfo",
    0x8837814C: "GUISTR_STYLE_Init",
    0x885EB746: "GUISTR_LineBreak",
    0x88AA9F8C: "MMIDEFAULT_TurnOnBackLight",
    0x88AAAA5E: "MMIDEFAULT_AllowTurnOffBackLight",
    0x885FAB84: "MMI_GetLabelTextByLang",
    0x885B3620: "GUIWIN_SetTitleDisplay",
    0x885B3652: "GUIWIN_SetSoftkeyDisplay",
    0x885B36AE: "GUIWIN_SetStbState",
    0x88351C12: "SFS_CreateFileInternal",
    0x88351DC4: "SFS_CreateDirectory",
    0x88351EA6: "SFS_DeleteFileInternal",
    0x8835262C: "SFS_CloseFile",
    0x8835265E: "SFS_ReadFileInternal",
    0x883526B6: "SFS_WriteFileInternal",
    0x8835274A: "SFS_SetFilePointerInternal",
    0x88352816: "SFS_GetFileSizeInternal",
    0x88352850: "SFS_FindFirstFile",
    0x88352B50: "SFS_FindNextFile",
    0x88352B8E: "SFS_FindClose",
    # Forbidden / crash-prone Stock V05 APIs
    0x8835A992: "FORBIDDEN_MMK_DispatchToFocusWin_Recursion",
    0x88B337BA: "FORBIDDEN_MMIPUB_AlertWinMsg_as_DefaultWin",
    0x88064D20: "FORBIDDEN_MidFunc_IM_GetType_Crash",
    0x885FA0B2: "FORBIDDEN_MMK_GetFirstAppletHandle_as_Timer",
    0x883893BE: "FORBIDDEN_Bogus_1Byte_ClearUnreadFlag",
    0x887E5C26: "FORBIDDEN_GUIAPICTRL_GetVisible_as_SetBothRect",
    0x88351CF2: "FORBIDDEN_SFS_CreateFile",
    0x88B294B0: "FORBIDDEN_MMK_GetWinNodeByH",
    0x88B31C02: "FORBIDDEN_MMK_GetWinLcdDev",
    0x885EB618: "FORBIDDEN_GUISTR_DrawTextByOffset",
    0x8833416A: "FORBIDDEN_MMITHEME_UpdateRect",
    0x88B3C686: "FORBIDDEN_StockCrasher_88B3C686",
    # Stock functions called internally by our hooks
    0x88B40F36: "Stock_SendCnf",
    0x885C6EA8: "Stock_SmsInd",
    0x885C72D2: "Stock_StatusRep",
    0x88AF2CD2: "SimBusy",
    0x885B6B52: "SimLock1",
    0x88B599E4: "SimLock2",
    0x88B56768: "SimDone2",
    0x88B5827C: "SimLock3",
}

# Native Stock functions observed without intercepting (counting & ABI pre-checks)
NATIVE_ENTRY_MONITORS: dict[int, str] = {
    0x880B0310: "GUI_FillRect",
    0x885E9A80: "GUISTR_Width",
    0x88B4D25C: "IGUICTRL_GetCtrlHandle",
    0x880AA19E: "EDIT_GetString",
    0x88064D1A: "IM_GetType",
    0x88064D2C: "IM_GetMethod",
    0x880C36A2: "Tm2Second",
    0x880C37C6: "Second2Tm",
    0x880B2B88: "GetCurTimeSec",
    0x88AAE34A: "NV_ReadSmsItem",
    0x88B3CDC0: "GetBoxCount",
    0x88B3BE1A: "GetOrderByBox",
    0x88388FFC: "GetAddrByOrder",
    0x885FA99A: "MMI_RegWinIdNameArr",
    0x885FA9B6: "MMI_GetWinIdName",
}


class CtrlState(dict):
    """Control dict that keeps Stock CTRLBASEEDIT_OBJ_T memory synchronized in Unicorn RAM."""

    def __init__(self, emu: "MocorEmu", *args: Any, **kwargs: Any) -> None:
        super().__init__(*args, **kwargs)
        self._emu = emu

    def __setitem__(self, key: str, value: Any) -> None:
        super().__setitem__(key, value)
        if key == "text":
            self._sync_text_to_ram(value or "")

    def _sync_text_to_ram(self, text: str) -> None:
        obj_ptr = self.get("obj_ptr", 0)
        wbuf = self.get("wbuf_ptr", 0)
        str_max = self.get("str_max", 256)
        if not obj_ptr or not wbuf:
            return
        clipped = text[:str_max]
        wb = clipped.encode("utf-16-le") + b"\x00\x00"
        self._emu.uc.mem_write(wbuf, wb)
        self._emu.w_u16(obj_ptr + 0x94, len(clipped))


class MocorEmu:
    """Semi-native MOCOR 20A ARM Cortex-A7 / Thumb-2 Unicorn emulator."""

    STACK_BASE = STACK_BASE
    STACK_TOP = STACK_TOP

    def __init__(
        self,
        user_img_path: Path | None = None,
        elf_path: Path | None = None,
        auto_deliver_sent: bool = False,
    ) -> None:
        self.user_img_path = Path(user_img_path or DEFAULT_USER_IMG)
        self.elf_path = Path(elf_path or DEFAULT_ELF_PATH)
        self.img_bytes = self.user_img_path.read_bytes()
        self.symbols = SymbolTable(self.elf_path)
        self.syms = self.symbols.elf_syms
        self.auto_deliver_sent = auto_deliver_sent

        self.uc = Uc(UC_ARCH_ARM, UC_MODE_ARM)
        self.uc.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_A7)

        # Map isolated memory regions (unmapped gaps act as hardware guard pages)
        self.uc.mem_map(USER_BASE, USER_MAP_SIZE, UC_PROT_READ | UC_PROT_EXEC)
        self.uc.mem_write(USER_BASE, self.img_bytes[:USER_MAP_SIZE])

        self.uc.mem_map(STUB_PAGE, STUB_SIZE, UC_PROT_READ | UC_PROT_EXEC)
        # IM_GUID_STUB: movw r0, #0x3fb ; bx lr (returns IM control GUID 0x3FB to 0x8806470a)
        self.uc.mem_write(IM_GUID_STUB, bytes.fromhex("40f2fb307047"))
        self.uc.mem_write(IM_VTABLE + 0x18, struct.pack("<I", IM_GUID_STUB | 1))

        self.uc.mem_map(MMI_RAM_BASE, MMI_RAM_SIZE, UC_PROT_READ | UC_PROT_WRITE)
        self.uc.mem_map(LCD_FB_BASE, LCD_FB_SIZE, UC_PROT_READ | UC_PROT_WRITE)
        self.uc.mem_map(HEAP_BASE, HEAP_SIZE, UC_PROT_READ | UC_PROT_WRITE)
        self.uc.mem_map(STACK_BASE, STACK_TOP - STACK_BASE, UC_PROT_READ | UC_PROT_WRITE)
        self.uc.mem_map(WIN_NAME_GUARD_BASE, WIN_NAME_GUARD_SIZE, UC_PROT_READ)

        # Copy Stock MMISMS win_id_name table (200 * 50 B) flush against 0x83003000 unmapped guard
        mod7_off = STOCK_WIN_NAME_MOD7_VA - USER_BASE
        self.uc.mem_write(WIN_NAME_TABLE_MOD7, self.img_bytes[mod7_off : mod7_off + STOCK_WIN_NAME_MOD7_BYTES])

        # Runtime state
        self.heap_ptr = HEAP_BASE
        self.max_alloc = 0
        self.alloc_ex_calls: list[tuple[int, int]] = []  # (tamano, pool) de SCI_MallocEx
        self.live_allocs: dict[int, int] = {}
        self.freed_allocs: dict[int, tuple[int, int]] = {}  # ptr -> (size, hook_id)
        self.peak_stack_bytes = 0
        self._min_sp = STACK_TOP

        self.nv_efs: dict[int, bytes] = {}
        self.nv_mmi: dict[int, bytes] = {}
        self.rtc_sec = 1733164800  # 2024-12-02 18:40 UTC -> 15:40 UTC-3
        self.sms_init_ready = True
        self.sim_ok = {0: True, 1: True}
        self.pb_contacts: dict[str, str] = {}

        self.open_wins: dict[int, dict[str, Any]] = {}
        self._closing_add_data: dict[int, int] = {}
        self.focus_win = 0
        self.win_stack: list[int] = []
        self.msg_queue: list[tuple[Any, ...]] = []
        self.ctrls: dict[int, CtrlState] = {}
        self.ctrls_by_ptr: dict[int, int] = {}
        self.im_objs: dict[int, int] = {}
        self.next_ctrl_h = 0x01010001

        self.boxes: dict[int, list[int]] = {1: [], 2: [], 3: [], 4: []}
        self.cur_order_node = 0
        self.sent_sms: list[dict[str, Any]] = []
        self.calls_made: list[dict[str, Any]] = []
        self.unread_sync_calls = 0
        self.lcd_flush_count = 0
        self.new_msg_prompt_calls = 0
        self.stock_sms_init_resumes = 0
        self.pending_read_node: int | None = None
        self.node_full_texts: dict[int, str] = {}
        self.node_raw_nums: dict[int, tuple[str, int]] = {}
        self._next_rec_id = 100

        # Timer state (virtual ms)
        self.virtual_ms = 0
        self.timers: dict[int, dict[str, Any]] = {}
        self._next_timer_id = 1
        self._last_tap_key: int | None = None
        self._last_tap_ms = -10000
        self._last_tap_idx = 0

        # Fault & diagnostics tracking
        self.native_calls: dict[str, int] = {name: 0 for name in NATIVE_ENTRY_MONITORS.values()}
        self._recent_pcs = [0] * 16
        self._recent_idx = 0
        self._pending_fault: MocorFault | None = None
        self._pending_win_id_checks: list[int] = []
        self._created_win_seq = 0
        self._statusbar_guard = False
        self._win_name_scratch = self.alloc(64)
        self.backlight_allow = 1
        self.ui_is_hebrew = False
        self._lang_str_ptr = self.alloc(16)
        self.uc.mem_write(self._lang_str_ptr, "OK\x00".encode("utf-16-le"))
        self.vfs_dirs: set[str] = {"D:\\", "E:\\"}
        self.vfs_files: dict[str, bytearray] = {}
        self.vfs_handles: dict[int, dict[str, Any]] = {}
        self.vfs_finds: dict[int, list[dict[str, Any]]] = {}
        self._vfs_next_h = 0x100
        self._vfs_next_find = 0x500
        self.dispatch_calls: list[tuple[int, int, int]] = []
        self.dispatch_passthrough = False

        self.fonts = self._load_fonts()
        self._init_stock_ram_globals()
        self._im_return_ok = False

        # Install Unicorn hooks (block-level tracing + exact address hooks for speed)
        self.uc.hook_add(UC_HOOK_BLOCK, self._on_block, begin=USER_BASE, end=STUB_PAGE + STUB_SIZE - 1)
        exact_addrs = set(SDK_HOOKS.keys()) | set(NATIVE_ENTRY_MONITORS.keys()) | {0x88064718}
        for addr in exact_addrs:
            self.uc.hook_add(UC_HOOK_CODE, self._on_code, begin=addr, end=addr)
        self.uc.hook_add(UC_HOOK_MEM_INVALID, self._on_mem_invalid)
        self.uc.hook_add(
            UC_HOOK_MEM_WRITE,
            self._on_statusbar_write,
            begin=LCD_FB_BASE,
            end=LCD_FB_BASE + STATUSBAR_BYTES - 1,
        )

        # Register module 7 win_id_name table natively via Stock MMI_RegWinIdNameArr!
        self.call_thumb(0x885FA99A, 7, WIN_NAME_TABLE_MOD7)
        self._statusbar_guard = True

    @property
    def recent_pcs(self) -> list[int]:
        idx = self._recent_idx
        return [pc for pc in (self._recent_pcs[idx:] + self._recent_pcs[:idx]) if pc]

    @property
    def canvas(self) -> Image.Image:
        """Return live 240x320 RGB image decoded directly from emulated RGB565 LCD framebuffer."""
        return self.get_framebuffer_image(include_overlay=True)

    def _init_stock_ram_globals(self) -> None:
        # 1. Clear LCD framebuffer to dark background (#12161C -> RGB565 0x10A3)
        bg_px = struct.pack("<H", 0x10A3)
        self.uc.mem_write(LCD_FB_BASE, bg_px * (LCD_W * LCD_H))

        # 2. Initialize Stock s_main_layer at 0x818BBCC8 for native GUI_FillRect / UILAYER_*
        main_layer = 0x818BBCC8
        self.uc.mem_write(main_layer, b"\x00" * 0x40)
        self.w_u32(main_layer + 0x18, LCD_FB_BASE)
        self.w_u32(main_layer + 0x1C, LCD_FB_BYTES)
        self.w_u16(main_layer + 0x24, LCD_W)
        self.w_u16(main_layer + 0x26, LCD_H)
        self.w_u32(main_layer + 0x28, 3)  # DATA_TYPE_RGB565
        self.w_u8(main_layer + 0x2E, 1)   # valid flag
        self.w_u8(main_layer + 0x30, 0)   # no lazy realloc

        # 3. Initialize Stock CTRLBASEEDIT type pointer at 0x817198E0 -> 0x81719900
        self.w_u32(0x817198E0, 0x81719900)
        self.uc.mem_write(0x81719900, b"\x00" * 0x40)

        # 4. Initialize Stock g_mmisms_order at 0x81ACE798
        self.uc.mem_write(0x81ACE798, b"\x00" * 0x1B0)

        # 5. Clear MMI_SetCurrentLang RAM cache & s_win_id_name_arr
        self.uc.mem_write(0x817DD82C, b"\x00" * (64 * 4))

    def _load_fonts(self) -> dict[int, ImageFont.ImageFont]:
        cache: dict[int, ImageFont.ImageFont] = {}
        font_path = r"C:\Windows\Fonts\segoeui.ttf"
        if not os.path.exists(font_path):
            font_path = r"C:\Windows\Fonts\arial.ttf"
        if not os.path.exists(font_path):
            font_path = "DejaVuSans.ttf"
        for sz in range(8, 36):
            try:
                cache[sz] = ImageFont.truetype(font_path, sz)
            except Exception:
                cache[sz] = ImageFont.load_default()
        return cache

    def _draw_native_statusbar(self, img: Image.Image) -> None:
        """Render simulated 18px Nokia StatusBar (y=0..17) with live SIM 1/2 & RTC time."""
        d = ImageDraw.Draw(img)
        d.rectangle([0, 0, LCD_W - 1, STATUSBAR_H - 1], fill=(14, 17, 22))
        any_sim = self.sim_ok.get(0, False) or self.sim_ok.get(1, False)
        bar_col = (0, 168, 255) if any_sim else (100, 110, 124)
        for i in range(4):
            h = 3 + i * 2
            d.rectangle([5 + i * 3, 13 - h, 6 + i * 3, 13], fill=bar_col)
        s1 = "S1" if self.sim_ok.get(0, False) else "--"
        s2 = "S2" if self.sim_ok.get(1, False) else "--"
        sim_txt = f"4G {s1}/{s2}" if any_sim else "Sin SIM"
        d.text((20, 2), sim_txt, fill=(160, 172, 186), font=self.fonts[10])

        dt = MOCOR_EPOCH + datetime.timedelta(seconds=self.rtc_sec)
        d.text((112, 2), dt.strftime("%H:%M"), fill=(238, 242, 246), font=self.fonts[11])
        d.rectangle([216, 4, 233, 13], outline=(160, 172, 186), fill=(14, 17, 22))
        d.rectangle([234, 7, 235, 10], fill=(160, 172, 186))
        d.rectangle([218, 6, 230, 11], fill=(34, 197, 94))

    def get_framebuffer_image(self, include_overlay: bool = True) -> Image.Image:
        raw = bytes(self.uc.mem_read(LCD_FB_BASE, LCD_FB_BYTES))
        pixels = struct.unpack("<76800H", raw)
        rgb_bytes = b"".join(_RGB565_BYTES_LUT[px] for px in pixels)
        img = Image.frombytes("RGB", (LCD_W, LCD_H), rgb_bytes)
        if include_overlay:
            d = ImageDraw.Draw(img)
            if self.focus_win in (WIN_THREAD, WIN_COMPOSE):
                for c in self.ctrls.values():
                    if c["win"] == self.focus_win and c["text"]:
                        if self.focus_win == WIN_THREAD:
                            d.rectangle([10, 253, 229, 287], fill=(28, 34, 43))
                            d.text((12, 261), c["text"][-22:], fill=(255, 255, 255), font=self.fonts[14])
                        else:
                            d.rectangle([10, 119, 229, 283], fill=(28, 34, 43))
                            d.text((12, 122), c["text"][:24], fill=(255, 255, 255), font=self.fonts[14])
            else:
                for c in self.ctrls.values():
                    if c["win"] == self.focus_win and not c["disabled"] and c["text"]:
                        rx0, ry0, rx1, ry1 = c["rect"]
                        d.rectangle([rx0, ry0, rx1, ry1], fill=(28, 34, 43))
                        d.text((rx0 + 2, ry0 + 2), c["text"][-24:], fill=(255, 255, 255), font=self.fonts[14])
            self._draw_native_statusbar(img)
        return img

    # ---- Memory helpers ----
    def r_u32(self, a: int) -> int:
        return struct.unpack("<I", self.uc.mem_read(a, 4))[0]

    def r_u16(self, a: int) -> int:
        return struct.unpack("<H", self.uc.mem_read(a, 2))[0]

    def r_u8(self, a: int) -> int:
        return self.uc.mem_read(a, 1)[0]

    def w_u32(self, a: int, v: int) -> None:
        self.uc.mem_write(a, struct.pack("<I", v & 0xFFFFFFFF))

    def w_u16(self, a: int, v: int) -> None:
        self.uc.mem_write(a, struct.pack("<H", v & 0xFFFF))

    def w_u8(self, a: int, v: int) -> None:
        self.uc.mem_write(a, bytes([v & 0xFF]))

    def r_cstr(self, a: int, maxl: int = 256) -> str:
        if a == 0:
            return ""
        buf = bytearray()
        pos = a
        remaining = maxl
        while remaining > 0:
            chunk_sz = min(32, remaining)
            try:
                chunk = bytes(self.uc.mem_read(pos, chunk_sz))
            except UcError:
                # Fall back to single-byte reads up to page/guard boundary
                for i in range(remaining):
                    try:
                        b = self.uc.mem_read(pos + i, 1)[0]
                    except UcError:
                        break
                    if b == 0:
                        return buf.decode("latin1", "replace")
                    buf.append(b)
                return buf.decode("latin1", "replace")
            idx = chunk.find(0)
            if idx >= 0:
                buf.extend(chunk[:idx])
                return buf.decode("latin1", "replace")
            buf.extend(chunk)
            pos += chunk_sz
            remaining -= chunk_sz
        return buf.decode("latin1", "replace")

    def r_wstr(self, a: int, wlen: int) -> str:
        if a == 0 or wlen == 0:
            return ""
        b = bytes(self.uc.mem_read(a, wlen * 2))
        return b.decode("utf-16-le", "replace")

    def w_cstr(self, a: int, s: str) -> None:
        self.uc.mem_write(a, s.encode("latin1", "replace") + b"\x00")

    # ---- Guarded Heap (Redzones + UAF) ----
    def alloc(self, size: int, limit: int = 160000) -> int:
        if size > limit:
            raise MocorHeapError(
                "HEAP_BLOAT",
                f"SCI_ALLOCA too huge ({size} B)",
                report=format_fault_report(self, "HEAP_BLOAT", f"Requested {size} B > {limit} B"),
            )
        if size > self.max_alloc:
            self.max_alloc = size
        aligned = max(16, (size + 15) & ~15)
        total = REDZONE_SIZE + aligned + REDZONE_SIZE
        if self.heap_ptr + total > HEAP_BASE + HEAP_SIZE:
            raise MocorHeapError(
                "HEAP_OOM",
                "Out of emulator heap",
                report=format_fault_report(self, "HEAP_OOM", f"Heap exhausted requesting {size} B"),
            )
        base = self.heap_ptr
        self.heap_ptr += total
        user_ptr = base + REDZONE_SIZE
        self.uc.mem_write(base, REDZONE_HEAD_PATTERN)
        self.uc.mem_write(user_ptr, b"\x00" * aligned)
        self.uc.mem_write(user_ptr + aligned, REDZONE_TAIL_PATTERN)
        self.live_allocs[user_ptr] = aligned
        return user_ptr

    def free(self, ptr: int) -> None:
        if ptr == 0:
            return
        if ptr in self.freed_allocs:
            raise MocorHeapError(
                "DOUBLE_FREE",
                f"Double free at 0x{ptr:08x}",
                report=format_fault_report(self, "DOUBLE_FREE", f"Pointer 0x{ptr:08x} was already freed"),
            )
        if ptr not in self.live_allocs:
            raise MocorHeapError(
                "INVALID_FREE",
                f"Invalid free of unallocated ptr 0x{ptr:08x}",
                report=format_fault_report(self, "INVALID_FREE", f"Pointer 0x{ptr:08x} is not a live allocation"),
            )
        aligned = self.live_allocs.pop(ptr)
        head = bytes(self.uc.mem_read(ptr - REDZONE_SIZE, REDZONE_SIZE))
        tail = bytes(self.uc.mem_read(ptr + aligned, REDZONE_SIZE))
        if head != REDZONE_HEAD_PATTERN or tail != REDZONE_TAIL_PATTERN:
            raise MocorHeapError(
                "HEAP_CORRUPTION",
                f"Heap redzone corrupted around 0x{ptr:08x}",
                report=format_fault_report(self, "HEAP_CORRUPTION", f"Redzone mismatch at 0x{ptr:08x} (size={aligned})"),
            )
        self.uc.mem_write(ptr, b"\xDD" * aligned)
        hid = self.uc.hook_add(
            UC_HOOK_MEM_READ | UC_HOOK_MEM_WRITE,
            self._on_uaf_access,
            begin=ptr,
            end=ptr + aligned - 1,
        )
        self.freed_allocs[ptr] = (aligned, hid)

    def check_heap_integrity(self) -> None:
        for ptr, aligned in self.live_allocs.items():
            head = bytes(self.uc.mem_read(ptr - REDZONE_SIZE, REDZONE_SIZE))
            tail = bytes(self.uc.mem_read(ptr + aligned, REDZONE_SIZE))
            if head != REDZONE_HEAD_PATTERN or tail != REDZONE_TAIL_PATTERN:
                raise MocorHeapError(
                    "HEAP_CORRUPTION",
                    f"Heap redzone corrupted at 0x{ptr:08x}",
                    report=format_fault_report(
                        self, "HEAP_CORRUPTION", f"Redzone corrupted in live block 0x{ptr:08x} (size={aligned})"
                    ),
                )

    # ---- Fault handling inside Unicorn hooks ----
    def _abort_fault(
        self,
        exc_cls: type[MocorFault],
        fault_type: str,
        detail: str,
        pc: int | None = None,
        extra_lines: list[str] | None = None,
    ) -> None:
        if self._pending_fault is None:
            cur_pc = (self.uc.reg_read(UC_ARM_REG_PC) if pc is None else pc) & 0xFFFFFFFF
            lr = self.uc.reg_read(UC_ARM_REG_LR) & 0xFFFFFFFF
            sp = self.uc.reg_read(UC_ARM_REG_SP) & 0xFFFFFFFF
            rep = format_fault_report(self, fault_type, detail, pc=cur_pc, extra_lines=extra_lines)
            self._pending_fault = exc_cls(fault_type, detail, report=rep, pc=cur_pc, lr=lr, sp=sp)
        self.uc.emu_stop()

    def _on_mem_invalid(self, uc: Uc, access: int, address: int, size: int, value: int, user_data: Any) -> bool:
        pc = uc.reg_read(UC_ARM_REG_PC) & 0xFFFFFFFF
        sp = uc.reg_read(UC_ARM_REG_SP) & 0xFFFFFFFF
        acc_names = {
            UC_MEM_READ_UNMAPPED: "READ_UNMAPPED",
            UC_MEM_WRITE_UNMAPPED: "WRITE_UNMAPPED",
            UC_MEM_FETCH_UNMAPPED: "FETCH_UNMAPPED",
            UC_MEM_WRITE_PROT: "WRITE_PROT",
            UC_MEM_FETCH_PROT: "FETCH_PROT",
        }
        acc = acc_names.get(access, f"MEM_ERR_{access}")
        is_stack_guard = (
            (STACK_BASE - 0x4000 <= address < STACK_BASE)
            or (STACK_TOP <= address < STACK_TOP + 0x4000)
            or (abs(address - sp) <= 0x100 and sp < STACK_BASE)
        )
        if is_stack_guard:
            self._abort_fault(
                MocorStackOverflowError,
                "STACK_OVERFLOW",
                f"{acc} @ 0x{address:08x} ({size} B) hit stack guard page (SP=0x{sp:08x})",
                pc=pc,
            )
        else:
            self._abort_fault(
                MocorMemoryFault,
                acc,
                f"Invalid memory access {acc} @ 0x{address:08x} (size={size}, val=0x{value:x})",
                pc=pc,
            )
        return False

    def _on_statusbar_write(self, uc: Uc, access: int, address: int, size: int, value: int, user_data: Any) -> None:
        if not self._statusbar_guard:
            return
        off = address - LCD_FB_BASE
        y = off // (LCD_W * 2)
        x = (off % (LCD_W * 2)) // 2
        self._abort_fault(
            MocorStatusBarError,
            "STATUSBAR_CORRUPTION",
            f"Guest wrote directly to protected StatusBar at ({x},{y}) [0x{address:08x}]",
        )

    def _on_uaf_access(self, uc: Uc, access: int, address: int, size: int, value: int, user_data: Any) -> None:
        kind = "WRITE" if access == UC_HOOK_MEM_WRITE else "READ"
        self._abort_fault(
            MocorHeapError,
            "USE_AFTER_FREE",
            f"Use-after-free {kind} of {size} B at freed heap address 0x{address:08x}",
        )

    # ---- Execution ----
    def call_thumb(
        self,
        va: int,
        *args: int,
        until: int = STOP_LR,
        max_insns: int = 20_000_000,
        timeout_us: int = 30_000_000,
        sp_override: int | None = None,
    ) -> int:
        sp = STACK_TOP if sp_override is None else sp_override
        if len(args) > 4:
            extra = args[4:]
            sp -= len(extra) * 4
            sp &= ~7
            for i, v in enumerate(extra):
                self.w_u32(sp + i * 4, v & 0xFFFFFFFF)
        for i, rg in enumerate([UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3]):
            self.uc.reg_write(rg, (args[i] & 0xFFFFFFFF) if i < len(args) else 0)
        self.uc.reg_write(UC_ARM_REG_SP, sp)
        self.uc.reg_write(UC_ARM_REG_LR, STOP_LR)
        self.uc.reg_write(UC_ARM_REG_CPSR, self.uc.reg_read(UC_ARM_REG_CPSR) | 0x20)

        self._pending_fault = None
        uc_err: UcError | None = None
        try:
            self.uc.emu_start(va | 1, until, timeout=timeout_us, count=max_insns)
        except UcError as exc:
            uc_err = exc

        if self._pending_fault is not None:
            fault = self._pending_fault
            self._pending_fault = None
            raise fault

        if uc_err is not None and uc_err.errno != UC_ERR_OK:
            cur_pc = self.uc.reg_read(UC_ARM_REG_PC) & 0xFFFFFFFF
            raise MocorMemoryFault(
                "UNICORN_ERROR",
                f"Unicorn stopped with {uc_err}",
                report=format_fault_report(self, "UNICORN_ERROR", str(uc_err), pc=cur_pc),
                pc=cur_pc,
                lr=self.uc.reg_read(UC_ARM_REG_LR) & 0xFFFFFFFF,
                sp=self.uc.reg_read(UC_ARM_REG_SP) & 0xFFFFFFFF,
            )

        end_pc = self.uc.reg_read(UC_ARM_REG_PC) & 0xFFFFFFFF
        if (end_pc & ~1) != (until & ~1):
            raise MocorInfiniteLoopError(
                "INFINITE_LOOP",
                f"Execution did not reach 0x{until:08x} within {max_insns} insns (stopped at 0x{end_pc:08x})",
                report=format_fault_report(
                    self,
                    "INFINITE_LOOP",
                    f"Instruction budget ({max_insns}) or timeout exceeded; stopped at 0x{end_pc:08x} instead of 0x{until:08x}",
                    pc=end_pc,
                ),
                pc=end_pc,
                lr=self.uc.reg_read(UC_ARM_REG_LR) & 0xFFFFFFFF,
                sp=self.uc.reg_read(UC_ARM_REG_SP) & 0xFFFFFFFF,
            )

        res = self.uc.reg_read(UC_ARM_REG_R0)

        # Drain deferred native WinID OOB checks safely outside Uc callbacks
        while self._pending_win_id_checks:
            wid = self._pending_win_id_checks.pop(0)
            self.check_win_id_native(wid)

        return res

    def check_win_id_native(self, win_id: int) -> None:
        """Run Stock MMI_GetWinIdName (0x885fa9b6) natively in Unicorn to prove no OOB read."""
        self.call_thumb(0x885FA9B6, win_id & 0xFFFFFFFF, self._win_name_scratch)

    def _ret(self, val: int | None = None) -> None:
        if val is not None:
            self.uc.reg_write(UC_ARM_REG_R0, val & 0xFFFFFFFF)
        lr = self.uc.reg_read(UC_ARM_REG_LR) & 0xFFFFFFFF
        self.uc.reg_write(UC_ARM_REG_PC, lr)
        if (lr & ~1) == STOP_LR:
            self.uc.emu_stop()

    def _on_block(self, uc: Uc, address: int, size: int, user_data: Any) -> None:
        even = address & ~1
        if even != 0x88064D20:
            self._im_return_ok = False
        self._recent_pcs[self._recent_idx] = even
        self._recent_idx = (self._recent_idx + 1) & 15

        sp = uc.reg_read(UC_ARM_REG_SP) & 0xFFFFFFFF
        if sp < self._min_sp:
            self._min_sp = sp
            depth = STACK_TOP - sp
            if depth > self.peak_stack_bytes:
                self.peak_stack_bytes = depth
            if sp < STACK_BASE + STACK_GUARD_PAD or sp > STACK_TOP:
                self._abort_fault(
                    MocorStackOverflowError,
                    "STACK_OVERFLOW",
                    f"SP=0x{sp:08x} breached stack guard [0x{STACK_BASE + STACK_GUARD_PAD:08x}..0x{STACK_TOP:08x}]",
                    pc=even,
                )

    def _on_code(self, uc: Uc, address: int, size: int, user_data: Any) -> None:
        even = address & ~1
        if even == 0x88064718:
            self._im_return_ok = True
            return

        sp = uc.reg_read(UC_ARM_REG_SP) & 0xFFFFFFFF
        if sp < self._min_sp:
            self._min_sp = sp
            depth = STACK_TOP - sp
            if depth > self.peak_stack_bytes:
                self.peak_stack_bytes = depth
            if sp < STACK_BASE + STACK_GUARD_PAD or sp > STACK_TOP:
                self._abort_fault(
                    MocorStackOverflowError,
                    "STACK_OVERFLOW",
                    f"SP=0x{sp:08x} breached stack guard [0x{STACK_BASE + STACK_GUARD_PAD:08x}..0x{STACK_TOP:08x}]",
                    pc=even,
                )
                return

        # Pre-check / count native Stock functions that execute without shimming
        mon_name = NATIVE_ENTRY_MONITORS.get(even)
        if mon_name is not None:
            self.native_calls[mon_name] += 1
            if mon_name == "GUISTR_Width":
                r0 = uc.reg_read(UC_ARM_REG_R0)
                fpx = self.r_u32(r0) if r0 else 0
                if not (8 <= fpx <= 200):
                    self._abort_fault(
                        MocorAssertionError,
                        "ABI_VIOLATION",
                        f"Invalid font {fpx} in GUISTR_Width (expected 8..200)",
                        pc=even,
                    )
                    return
            elif mon_name == "IGUICTRL_GetCtrlHandle":
                r0 = uc.reg_read(UC_ARM_REG_R0)
                if r0 != 0 and r0 not in self.ctrls_by_ptr:
                    self._abort_fault(
                        MocorAssertionError,
                        "ABI_VIOLATION",
                        f"IGUICTRL_GetCtrlHandle passed invalid ptr 0x{r0:08x}",
                        pc=even,
                    )
                    return
            return

        name = SDK_HOOKS.get(even)
        if not name:
            return
        if even == 0x88064D20 and self._im_return_ok:
            # Legitimate return from 0x880646fc (pop {r4, pc} @ 0x88064718) inside native IM_GetType;
            # any direct call into mid-function 0x88064d20 from elsewhere is forbidden!
            self._im_return_ok = False
            return
        if name.startswith("FORBIDDEN_"):
            self._abort_fault(
                MocorForbiddenApiError,
                "FORBIDDEN_API",
                f"Code called forbidden/buggy Stock API: {name} @ 0x{even:08x}",
                pc=even,
            )
            return

        try:
            self._dispatch_sdk_hook(uc, name, even)
        except MocorFault as fault:
            if self._pending_fault is None:
                self._pending_fault = fault
            uc.emu_stop()
        except UcError as exc:
            self._abort_fault(MocorMemoryFault, "READ_UNMAPPED", f"{type(exc).__name__}: {exc}", pc=even)
        except AssertionError as exc:
            self._abort_fault(MocorAssertionError, "ABI_ASSERTION", str(exc), pc=even)
        except Exception as exc:
            self._abort_fault(MocorFault, "EMU_HOOK_ERROR", f"{type(exc).__name__}: {exc}", pc=even)

    def _dispatch_sdk_hook(self, uc: Uc, name: str, even: int) -> None:
        r0 = uc.reg_read(UC_ARM_REG_R0)
        r1 = uc.reg_read(UC_ARM_REG_R1)
        r2 = uc.reg_read(UC_ARM_REG_R2)
        r3 = uc.reg_read(UC_ARM_REG_R3)
        sp = uc.reg_read(UC_ARM_REG_SP)

        if name in ("SCI_ALLOCA", "SCI_ALLOC"):
            tag = self.r_cstr(r1, 16) if r1 else ""
            lim = 524288 if tag == "epub" else 160000
            return self._ret(self.alloc(r0, limit=lim))
        elif name == "SCI_ALLOCA_EX":
            # Kernel 0x810E339C (SCI_MallocEx): r1 = pool; otro valor => SCI_Assert "Allocate type error!"
            if r1 not in (0x22222222, 0x33333333, 0x44444444):
                self._abort_fault(MocorAssertionError, "SCI_ASSERT", f"SCI_MallocEx: Allocate type error! pool=0x{r1:08x}", pc=even)
                return
            self.alloc_ex_calls.append((r0, r1))
            return self._ret(self.alloc(r0, limit=262144 if r1 == 0x44444444 else 65536))
        elif name == "SCI_FREE":
            self.free(r0)
            return self._ret(0)
        elif name == "SCI_MEMCPY":
            if r2 > 0 and r0 and r1:
                uc.mem_write(r0, bytes(uc.mem_read(r1, r2)))
            return self._ret(r0)
        elif name in ("SCI_MEMCLR", "SCI_MEMCLR_EX"):
            if r1 > 0 and r0:
                uc.mem_write(r0, b"\x00" * r1)
            return self._ret(0)
        elif name == "strlen":
            return self._ret(len(self.r_cstr(r0)))
        elif name == "memcmp":
            b1, b2 = bytes(uc.mem_read(r0, r2)), bytes(uc.mem_read(r1, r2))
            return self._ret(0 if b1 == b2 else (0xFFFFFFFF if b1 < b2 else 1))
        elif name in ("TraceLow", "SCI_Trace", "SCI_TraceErr"):
            return self._ret(0)
        elif name == "SCI_Assert":
            exp = self.r_cstr(r0, 128)
            fn = self.r_cstr(r1, 128)
            self._abort_fault(
                MocorAssertionError,
                "SCI_ASSERT",
                f"Stock SCI_Assert triggered: '{exp}' at {fn}:{r2}",
                pc=even,
            )
            return
        elif name == "sprintf":
            fmt = self.r_cstr(r1)
            vi, out, i = 0, "", 0
            while i < len(fmt):
                if fmt[i] == "%" and i + 1 < len(fmt):
                    if fmt[i + 1] == "%":
                        out += "%"
                        i += 2
                        continue
                    j = i + 1
                    pad = ""
                    while j < len(fmt) and fmt[j] in "0123456789":
                        pad += fmt[j]
                        j += 1
                    spec = fmt[j] if j < len(fmt) else ""
                    v = (r2 if vi == 0 else (r3 if vi == 1 else self.r_u32(sp + (vi - 2) * 4)))
                    vi += 1
                    if spec == "s":
                        out += self.r_cstr(v)
                    elif spec in ("u", "d"):
                        sv = v if spec == "u" else struct.unpack("<i", struct.pack("<I", v))[0]
                        out += f"{sv:0{int(pad)}d}" if (pad.startswith("0") and len(pad) > 1) else str(sv)
                    elif spec == "x":
                        out += f"{v:0{int(pad)}x}" if (pad.startswith("0") and len(pad) > 1) else f"{v:x}"
                    elif spec == "X":
                        out += f"{v:0{int(pad)}X}" if (pad.startswith("0") and len(pad) > 1) else f"{v:X}"
                    else:
                        out += fmt[i : j + 1]
                    i = j + 1
                else:
                    out += fmt[i]
                    i += 1
            self.w_cstr(r0, out)
            return self._ret(len(out))
        elif name == "TM_GetSysDate":
            # Stock 0x8809e204 -> sp+0x18..0x1f: day@0, mon@1, year_u16@2, wday@4
            dt = MOCOR_EPOCH + datetime.timedelta(seconds=self.rtc_sec)
            self.w_u8(r0 + 0, dt.day)
            self.w_u8(r0 + 1, dt.month)
            self.w_u16(r0 + 2, dt.year)
            self.w_u8(r0 + 4, (dt.weekday() + 1) % 7)
            return self._ret(0)
        elif name == "TM_GetSysTime":
            # Stock 0x8809e1c4 -> sp+0x10..0x13: sec@0, min@1, hour@2
            dt = MOCOR_EPOCH + datetime.timedelta(seconds=self.rtc_sec)
            self.w_u8(r0 + 0, dt.second)
            self.w_u8(r0 + 1, dt.minute)
            self.w_u8(r0 + 2, dt.hour)
            return self._ret(0)
        elif name == "EFS_NvRead":
            data = self.nv_efs.get(r0 & 0xFFFF)
            if data is None:
                return self._ret(1)
            uc.mem_write(r2, data[:r1].ljust(r1, b"\x00"))
            return self._ret(0)
        elif name == "EFS_NvWrite":
            self.nv_efs[r0 & 0xFFFF] = bytes(uc.mem_read(r2, r1))
            return self._ret(0)
        elif name == "MMINV_Read":
            data = self.nv_mmi.get(r0)
            if data is None:
                return self._ret(1)
            uc.mem_write(r1, data)
            return self._ret(0)
        elif name == "MMINV_Write":
            sz = 800 if r0 == 0x70011 else (200 if r0 == 0x70008 else 256)
            self.nv_mmi[r0] = bytes(uc.mem_read(r1, sz))
            return self._ret(0)
        elif name == "MMISET_GetCurrentLanguageType":
            return self._ret(12)  # Spanish
        elif name == "GetStringWidth":
            fpx = r0 & 0xFFFF
            wstr = self.r_wstr(r1, r2 & 0xFFFF)
            char_sp = r3 & 0xFFFF
            fobj = self.fonts.get(fpx, self.fonts[13])
            if not wstr:
                return self._ret(0)
            bbox = ImageDraw.Draw(Image.new("L", (1, 1))).textbbox((0, 0), wstr, font=fobj)
            w = max(0, bbox[2] - bbox[0]) + max(0, len(wstr) - 1) * char_sp
            return self._ret(w)
        elif name == "GetFontHeight":
            return self._ret(max(8, r0 & 0xFFFF))
        elif name == "LCD_MemSet16":
            dst, col565, blen = r0, r1 & 0xFFFF, r2
            if blen > 0:
                if self._statusbar_guard and dst < LCD_FB_BASE + STATUSBAR_BYTES:
                    y0 = max(0, (dst - LCD_FB_BASE) // (LCD_W * 2))
                    self._abort_fault(
                        MocorStatusBarError,
                        "STATUSBAR_CORRUPTION",
                        f"LCD_MemSet16 attempted write into native StatusBar at y={y0} (dst=0x{dst:08x}, len={blen})",
                        pc=even,
                    )
                    return
                if dst < LCD_FB_BASE or dst + blen > LCD_FB_BASE + LCD_FB_BYTES:
                    self._abort_fault(
                        MocorMemoryFault,
                        "LCD_OOB_WRITE",
                        f"LCD_MemSet16 out of framebuffer bounds: dst=0x{dst:08x}, len={blen}",
                        pc=even,
                    )
                    return
                uc.mem_write(dst, struct.pack("<H", col565) * (blen // 2))
            return self._ret(0)
        elif name == "SMS_IsInit":
            return self._ret(1 if self.sms_init_ready else 0)
        elif name == "SMS_IsOrderReady":
            return self._ret(1 if self.sms_init_ready else 0)
        elif name == "EnterStockSmsInitResume":
            self.stock_sms_init_resumes += 1
            return self._ret(0)
        elif name == "PB_GetNameByNumber":
            bcd_len = self.r_u8(r0)
            assert 1 <= bcd_len <= 20, f"Invalid BCD len {bcd_len} passed to PB_GetNameByNumber"
            raw_digits = bytes(uc.mem_read(r0 + 2, bcd_len))
            ds = ""
            for b in raw_digits:
                lo, hi = b & 0x0F, (b >> 4) & 0x0F
                if lo <= 9:
                    ds += str(lo)
                if hi <= 9:
                    ds += str(hi)
            found_name = self.pb_contacts.get(ds[-10:])
            if not found_name:
                return self._ret(0)
            wmax = r2
            w_bytes = found_name[:wmax].encode("utf-16-le")
            buf_w = self.r_u32(r1)
            if buf_w:
                uc.mem_write(buf_w, w_bytes + b"\x00\x00")
            self.w_u16(r1 + 4, len(found_name[:wmax]))
            return self._ret(1)
        elif name == "GetPBName_Stock":
            info = self.node_raw_nums.get(r0)
            if not info:
                return self._ret(0)
            digits = "".join(ch for ch in info[0] if ch.isdigit())[-10:]
            found_name = self.pb_contacts.get(digits)
            if not found_name:
                return self._ret(0)
            buf_w = self.r_u32(r1)
            if buf_w:
                uc.mem_write(buf_w, found_name[:r2].encode("utf-16-le") + b"\x00\x00")
            self.w_u16(r1 + 4, len(found_name[:r2]))
            return self._ret(0)
        elif name == "GetPBName":
            num_str = self.r_cstr(r0, 42)
            digits = "".join(ch for ch in num_str if ch.isdigit())[-10:]
            found_name = self.pb_contacts.get(digits)
            if not found_name:
                return self._ret(0)
            buf_w = self.r_u32(r1)
            if buf_w:
                uc.mem_write(buf_w, found_name[:r2].encode("utf-16-le") + b"\x00\x00")
            self.w_u16(r1 + 4, len(found_name[:r2]))
            return self._ret(1)
        elif name == "SMS_ReadByOrder":
            st_addr, cb_va, win_id = r0, r1, r3
            self.pending_read_node = st_addr
            if cb_va and win_id:
                pblk = self.alloc(0x20)
                self.w_u8(pblk + 0, 1)
                self.w_u32(pblk + 0x10, win_id)
                self.msg_queue.append(("__CB__", cb_va, pblk))
            return self._ret(1)
        elif name == "SMS_GetReadContent":
            return self._ret(0)
        elif name == "SMS_ExtractReadBody":
            txt = self.node_full_texts.get(self.pending_read_node or 0, "")
            wb = txt.encode("utf-16-le")
            if r1 and wb:
                uc.mem_write(r1, wb + b"\x00\x00")
            if r2:
                self.w_u16(r2, len(txt))
            return self._ret(0)
        elif name == "GetCurOrderId":
            return self._ret(self.cur_order_node)
        elif name == "ShowNewMsgPrompt":
            self.new_msg_prompt_calls += 1
            return self._ret(0)
        elif name in ("WriteMsgWithData_Stock", "MMISMS_RefreshOrder1", "MMISMS_RefreshOrder2"):
            return self._ret(0)
        elif name == "MNSMS_GetSmsNum":
            if r1 == 1:
                if r2:
                    self.w_u16(r2, 1500)
                if r3:
                    self.w_u16(r3, sum(len(self.boxes[b]) for b in (1, 2, 3, 4)))
            else:
                if r2:
                    self.w_u16(r2, 20 if self.sim_ok.get(r0, False) else 0)
                if r3:
                    self.w_u16(r3, 2 if self.sim_ok.get(r0, False) else 0)
            return self._ret(0)
        elif name in ("MNSMS_UpdateSmsStatus", "MNSMS_ReadSms"):
            return self._ret(0)
        elif name == "IsSimOk":
            return self._ret(1 if self.sim_ok.get(r0, False) else 0)
        elif name == "GetSimAvailNum":
            ok = [s for s in (0, 1) if self.sim_ok.get(s, False)]
            if r0 and ok:
                self.w_u16(r0, ok[0])
            return self._ret(len(ok))
        elif name in ("GetAnsOrigSim", "GetPrefSim", "ClearDestList"):
            return self._ret(0)
        elif name == "AppendDestAddr":
            self._last_dest_ascii = self.r_cstr(r0, 42)
            return self._ret(1)
        elif name == "SendSmsWithData":
            text = self.r_wstr(r3, self.r_u32(sp + 0))
            self.sent_sms.append({"sim": r0, "is_resend": r1, "text": text})
            if self.auto_deliver_sent:
                dest = getattr(self, "_last_dest_ascii", "") or "+5491155551234"
                self.msg_queue.append(("__DELIVER_MO__", r0, dest, text))
            return self._ret(1)
        elif name == "MakeCall":
            self.calls_made.append({"sim": r0, "num": self.r_cstr(r1, r2)})
            return self._ret(1)
        elif name in ("OpenPBPicker", "MMIPB_ExtractToDest", "PB_GetSelectCount", "PB_GetSelectNumber"):
            return self._ret(1 if name == "MMIPB_ExtractToDest" else 0)
        elif name == "MMISMS_SaveNumToPB":
            return self._ret(1)
        elif name in ("UpdateSmsIcon", "UpdateUnreadUI"):
            self.unread_sync_calls += 1
            return self._ret(0)
        elif name == "StoreUpdateRect":
            self.lcd_flush_count += 1
            return self._ret(0)
        elif name == "GUISTR_DrawTextInRect":
            x0, y0, x1, y1 = struct.unpack("<hhhh", uc.mem_read(r1, 8))
            cx0, cy0, cx1, cy1 = struct.unpack("<hhhh", uc.mem_read(r2, 8))
            w_p, w_l = self.r_u32(r3), self.r_u16(r3 + 4)
            txt = self.r_wstr(w_p, w_l)
            sty_ptr = self.r_u32(sp + 0)
            state = self.r_u32(sp + 4)
            assert state in (0x01, 0x09, 0x11, 0x19), f"Unexpected GUISTR state 0x{state:x}"
            fpx = self.r_u32(sty_ptr + 0)
            col565 = self.r_u16(sty_ptr + 4)
            align = self.r_u32(sty_ptr + 8)
            assert 8 <= fpx <= 200, f"Invalid font size {fpx} in GUISTR_STYLE_T+0x00 (fields swapped?)"

            bx0, by0, bx1, by1 = max(0, cx0), max(0, cy0), min(LCD_W - 1, cx1), min(LCD_H - 1, cy1)
            if txt and bx1 >= bx0 and by1 >= by0:
                if self._statusbar_guard and by0 < STATUSBAR_H:
                    self._abort_fault(
                        MocorStatusBarError,
                        "STATUSBAR_CORRUPTION",
                        f"GUISTR_DrawTextInRect drew into StatusBar at y={by0}: {txt!r}",
                        pc=even,
                    )
                    return
                fg_r, fg_g, fg_b = rgb565_to_rgb888(col565)
                fobj = self.fonts.get(fpx, self.fonts[13])
                bw, bh = bx1 - bx0 + 1, by1 - by0 + 1
                mask = Image.new("L", (bw, bh), 0)
                md = ImageDraw.Draw(mask)
                tw = md.textbbox((0, 0), txt, font=fobj)[2]
                tx = x0
                if align in (1, 7):
                    tx = x1 - tw
                elif align in (2, 8):
                    tx = (x0 + x1 - tw) // 2
                md.text((tx - bx0, y0 - by0), txt, font=fobj, fill=255)
                alpha_bytes = mask.tobytes()

                # Blend text mask directly into RGB565 LCD_FB_BASE RAM
                for row in range(bh):
                    fb_addr = LCD_FB_BASE + ((by0 + row) * LCD_W + bx0) * 2
                    row_raw = bytearray(uc.mem_read(fb_addr, bw * 2))
                    a_off = row * bw
                    dirty = False
                    for col in range(bw):
                        a = alpha_bytes[a_off + col]
                        if a == 0:
                            continue
                        dirty = True
                        if a >= 250:
                            px565 = col565
                        else:
                            bg565 = struct.unpack_from("<H", row_raw, col * 2)[0]
                            br, bg, bb = rgb565_to_rgb888(bg565)
                            ia = 255 - a
                            nr = (fg_r * a + br * ia) // 255
                            ng = (fg_g * a + bg * ia) // 255
                            nb = (fg_b * a + bb * ia) // 255
                            px565 = rgb888_to_rgb565(nr, ng, nb)
                        struct.pack_into("<H", row_raw, col * 2, px565)
                    if dirty:
                        uc.mem_write(fb_addr, bytes(row_raw))
            return self._ret(0)
        elif name == "MMK_CreateWin":
            proc, wid, off = 0, 0, 0
            while off < 64:
                tag = self.r_u32(r0 + off)
                if tag == 0xF030:
                    break
                val = self.r_u32(r0 + off + 4)
                if tag == 0xF001:
                    proc = val
                elif tag == 0xF002:
                    wid = val
                off += 8
            mod = (wid >> 16) & 0xFFFF
            assert mod == 0x003E, f"Unsafe WIN_ID 0x{wid:08x} (mod 0x{mod:04x}) causes OOB read in MMI_GetWinIdName!"
            self.msg_queue = [
                it for it in self.msg_queue if not (it[0] == "__CLOSE_WIN__" and it[1] == wid)
            ]
            self._pending_win_id_checks.append(wid)
            self._created_win_seq += 1
            self.open_wins[wid] = {"proc": proc, "add": r1, "atv_handle": 0}
            self.focus_win = wid
            if wid in self.win_stack:
                self.win_stack.remove(wid)
            self.win_stack.append(wid)
            return self._ret(wid)
        elif name == "MMK_CloseWin":
            info = self.open_wins.pop(r0, None)
            if r0 in self.win_stack:
                self.win_stack.remove(r0)
            for tid, tinfo in list(self.timers.items()):
                if tinfo["win_id"] == r0:
                    tinfo["active"] = False
            self.focus_win = self.win_stack[-1] if self.win_stack else 0
            if info and info.get("proc"):
                self.msg_queue.append(("__CLOSE_WIN__", r0, info["proc"], info.get("add", 0)))
            return self._ret(1)
        elif name == "MMK_IsOpenWin":
            return self._ret(1 if r0 in self.open_wins else 0)
        elif name == "MMK_GetFocusWin":
            return self._ret(self.focus_win)
        elif name == "MMK_IsFocusWin":
            return self._ret(1 if self.focus_win == r0 else 0)
        elif name == "MMK_ConvIdToHandle":
            return self._ret(r0 if r0 in self.open_wins else 0)
        elif name in ("MMK_GetWinAddData", "MMK_GetWinAddDataPtr"):
            if r0 in self._closing_add_data:
                return self._ret(self._closing_add_data[r0])
            return self._ret(self.open_wins.get(r0, {}).get("add", 0))
        elif name == "MMK_SetWinAddData":
            if r0 in self._closing_add_data:
                self._closing_add_data[r0] = r1
            elif r0 in self.open_wins:
                self.open_wins[r0]["add"] = r1
            return self._ret(0)
        elif name in ("MMK_SendMsg", "MMK_PostMsg"):
            if r0 in self.ctrls:
                c = self.ctrls[r0]
                if r1 == 0xF035:
                    pass
                elif 0xFA08 <= r1 <= 0xFA12:
                    ch = "0" if r1 == 0xFA12 else str(r1 - 0xFA08 + 1)
                    c["text"] += ch
                    self.msg_queue.append((c["win"], 0xE030, 0))
                elif r1 == 0xFA11:
                    c["text"] += "*"
                    self.msg_queue.append((c["win"], 0xE030, 0))
            else:
                self.msg_queue.append((r0, r1, r2))
            return self._ret(1)
        elif name == "MMK_CreateControl":
            cid = self.r_u32(r0 + 0)
            guid = self.r_u32(r0 + 4)
            pwin = self.r_u32(r0 + 8)
            init_p = self.r_u32(r0 + 16)
            assert guid == 0x3E8, f"Expected SPRD_GUI_TEXTEDIT_ID 0x3E8, got 0x{guid:x}"
            assert init_p != 0, "MMK_CreateControl missing init_data_ptr"
            str_max = self.r_u16(init_p + 2)
            vx0, vy0, vx1, vy1 = struct.unpack("<hhhh", uc.mem_read(init_p + 4, 8))
            ed_type = self.r_u32(init_p + 20)
            assert ed_type == 1, f"GUIEDIT_INIT_DATA_T.type MUST be 1 (GUIEDIT_TYPE_TEXT), got {ed_type}"
            assert vx1 > vx0 and vy1 > vy0 and str_max >= 16, (
                f"Malformed GUIEDIT_INIT_DATA_T: rect=({vx0},{vy0},{vx1},{vy1}), max={str_max}"
            )

            h = self.next_ctrl_h
            self.next_ctrl_h += 1

            obj_ptr = self.alloc(0x220)
            wbuf_ptr = self.alloc((str_max + 2) * 2)
            im_obj_ptr = self.alloc(0xC0)
            im_h = im_obj_ptr  # Real MOCOR im_ctrl_handle sits in RAM >= 0x80000000
            im_cfg_ptr = self.alloc(16)
            self.w_u8(im_cfg_ptr + 4, 0x10)  # Abc
            self.w_u8(im_cfg_ptr + 5, 0x01)

            # Populate real IM object for native IM_GetType / IM_GetMethod
            self.w_u32(im_obj_ptr + 0x00, IM_VTABLE)
            self.w_u32(im_obj_ptr + 0x14, im_h)
            self.w_u32(im_obj_ptr + 0xB0, im_cfg_ptr)
            self.im_objs[im_h] = im_obj_ptr

            # Populate real CTRLBASEEDIT_OBJ_T fields for native IGUICTRL_GetCtrlHandle & EDIT_GetString
            self.w_u32(obj_ptr + 0x0C, 0x81719900)  # Matches *(0x817198e0)
            self.w_u32(obj_ptr + 0x14, h)           # IGUICTRL_T.handle @ +0x14
            self.w_u32(obj_ptr + 0x88, im_h)        # im_ctrl_handle @ +0x88
            self.w_u32(obj_ptr + 0x90, wbuf_ptr)    # wstr_ptr @ +0x90
            self.w_u16(obj_ptr + 0x94, 0)           # wstr_len @ +0x94
            self.w_u16(obj_ptr + 0x96, str_max)     # max_len @ +0x96
            self.w_u32(obj_ptr + 0xC8, 1)           # edit type flag

            self.ctrls[h] = CtrlState(
                self,
                {
                    "id": cid,
                    "win": pwin,
                    "text": "",
                    "mode": 1,
                    "obj_ptr": obj_ptr,
                    "wbuf_ptr": wbuf_ptr,
                    "str_max": str_max,
                    "im_handle": im_h,
                    "im_ptr": im_cfg_ptr,
                    "disabled": False,
                    "rect": (vx0, vy0, vx1, vy1),
                },
            )
            self.ctrls_by_ptr[obj_ptr] = h
            if pwin in self.open_wins:
                self.open_wins[pwin]["atv_handle"] = h
            return self._ret(obj_ptr)
        elif name == "MMK_GetCtrlPtr":
            if r0 in self.im_objs:
                return self._ret(self.im_objs[r0])
            assert r0 in self.ctrls, f"MMK_GetCtrlPtr passed non-handle 0x{r0:08x} (forgot IGUICTRL_GetCtrlHandle?)"
            return self._ret(self.ctrls[r0]["obj_ptr"])
        elif name == "MMK_GetCtrlHandle":
            for h, c in self.ctrls.items():
                if c["win"] == r0 and c["id"] == r1:
                    return self._ret(h)
            return self._ret(0)
        elif name == "MMK_SetActiveCtrl":
            assert r0 in self.ctrls, f"MMK_SetActiveCtrl passed invalid handle 0x{r0:08x}"
            c = self.ctrls[r0]
            c["disabled"] = False
            if c["win"] in self.open_wins:
                self.open_wins[c["win"]]["atv_handle"] = r0
            return self._ret(1)
        elif name == "MMK_SetAtvCtrl":
            assert r1 != 0, "MMK_SetAtvCtrl(win, 0) is a Stock no-op!"
            for h, c in self.ctrls.items():
                if c["win"] == r0 and c["id"] == r1 and r0 in self.open_wins:
                    c["disabled"] = False
                    self.open_wins[r0]["atv_handle"] = h
            return self._ret(0)
        elif name == "MMK_SetCtrlDisableActive":
            assert r0 in self.ctrls, f"MMK_SetCtrlDisableActive passed invalid handle 0x{r0:08x}"
            c = self.ctrls[r0]
            c["disabled"] = bool(r1)
            if r1 and c["win"] in self.open_wins and self.open_wins[c["win"]].get("atv_handle") == r0:
                self.open_wins[c["win"]]["atv_handle"] = 0
            return self._ret(1)
        elif name == "MMK_StartWinTimer":
            assert r3 != 0 and self.r_u32(sp + 0) != 0, "MMK_StartWinTimer requires non-NULL file/line args"
            tid = self._next_timer_id
            self._next_timer_id = 1 if self._next_timer_id >= 250 else self._next_timer_id + 1
            param_addr = TIMER_PARAM_RAM + tid
            self.w_u8(param_addr, tid)
            self.timers[tid] = {
                "win_id": r0,
                "period_ms": max(1, r1),
                "remaining_ms": max(1, r1),
                "periodic": bool(r2),
                "active": True,
                "param_addr": param_addr,
            }
            return self._ret(tid)
        elif name == "MMK_StopTimer":
            if r0 in self.timers:
                self.timers[r0]["active"] = False
            return self._ret(0)
        elif name == "EDIT_SetString":
            assert r0 in self.ctrls, f"EDIT_SetString passed invalid ctrl_handle 0x{r0:08x}"
            if r2 > 0:
                self.ctrls[r0]["text"] = self.r_wstr(r1, r2)
            return self._ret(0)
        elif name == "EDIT_ClearAllStr":
            assert r0 in self.ctrls, f"EDIT_ClearAllStr passed invalid ctrl_handle 0x{r0:08x}"
            self.ctrls[r0]["text"] = ""
            return self._ret(1)
        elif name == "EDIT_SetFont":
            assert r0 in self.ctrls, f"EDIT_SetFont passed invalid ctrl_handle 0x{r0:08x}"
            f_val = self.r_u32(r1)
            c_val = self.r_u16(r2)
            assert 8 <= f_val <= 40, f"Bad font {f_val} in EDIT_SetFont"
            assert c_val == 0xFFFF, f"CTRLTEXTEDIT ink must be white (0xFFFF), got 0x{c_val:04x}"
            return self._ret(0)
        elif name == "GUIAPICTRL_SetBothRect":
            assert r0 in self.ctrls, f"GUIAPICTRL_SetBothRect passed invalid ctrl_handle 0x{r0:08x}"
            return self._ret(1)
        elif name in (
            "GUIAPICTRL_SetRect",
            "EDIT_SetDividingLine",
            "EDIT_SetStyle",
            "EDIT_SetDispImIcon",
            "EDIT_SetSoftkey",
        ):
            assert r0 in self.ctrls, f"{name} passed invalid ctrl_handle 0x{r0:08x}"
            return self._ret(0)
        elif name == "EDIT_SetHandleRedKey":
            assert r1 in self.ctrls, f"EDIT_SetHandleRedKey passed invalid ctrl_handle 0x{r1:08x}"
            return self._ret(0)
        elif name.startswith("Enter"):
            return self._ret(0)
        elif name == "Stock_SmsInd":
            return self._ret(1)
        elif name in ("Stock_SendCnf", "Stock_StatusRep", "SimLock1", "SimLock2", "SimDone2", "SimLock3", "SimBusy"):
            return self._ret(0)
        elif name == "MMK_DispatchMsgToHandle":
            self.dispatch_calls.append((r0, r1, r2))
            if self.dispatch_passthrough and r0 in self.open_wins:
                self.msg_queue.append(("__WIN__", r0, r1, r2))
            return self._ret(1)
        elif name == "GUILCD_GetPixelFormat":
            return self._ret(1)  # RGB565
        elif name == "GUILCD_GetLayerInfo":
            # (dev, *stride, *w, *h, **fb) -> stride=r1, w=r2, h=r3, fb=[sp+0]
            if r1:
                self.w_u32(r1, LCD_W)
            if r2:
                self.w_u32(r2, LCD_W)
            if r3:
                self.w_u32(r3, LCD_H)
            fb_out = self.r_u32(sp + 0)
            if fb_out:
                self.w_u32(fb_out, LCD_FB_BASE)
            return self._ret(1)
        elif name == "GUISTR_STYLE_Init":
            # (GUISTR_STYLE_T *st, uint32 align, uint32 font, uint16 color565)
            self.w_u32(r0 + 0, r2)
            self.w_u16(r0 + 4, r3 & 0xFFFF)
            self.w_u32(r0 + 8, r1)
            return self._ret(0)
        elif name == "GUISTR_LineBreak":
            # (st, wstr, len, state, max_px, *out_chars, *out_px, word_wrap)
            fpx = self.r_u32(r0 + 0) if r0 else 16
            max_px = self.r_u32(sp + 0)
            out_chars = self.r_u32(sp + 4)
            out_px = self.r_u32(sp + 8)
            avg_w = max(5, fpx // 2)
            fit = min(r2 & 0xFFFF, max(1, max_px // avg_w)) if r2 else 0
            if out_chars:
                self.w_u16(out_chars, fit)
            if out_px:
                self.w_u16(out_px, min(max_px, fit * avg_w))
            return self._ret(1 if fit else 0)
        elif name == "MMIDEFAULT_TurnOnBackLight":
            return self._ret(0)
        elif name == "MMIDEFAULT_AllowTurnOffBackLight":
            self.backlight_allow = 1 if r0 else 0
            return self._ret(0)
        elif name == "MMI_GetLabelTextByLang":
            # label_id=0x40000019 -> check Hebrew first char
            if self.ui_is_hebrew:
                s_bytes = "\u05D0\u0000".encode("utf-16-le")
                slen = 1
            else:
                s_bytes = "OK\x00".encode("utf-16-le")
                slen = 2
            self.uc.mem_write(self._lang_str_ptr, s_bytes)
            if r1:
                self.w_u32(r1 + 0, self._lang_str_ptr)
                self.w_u16(r1 + 4, slen)
                self.w_u16(r1 + 6, 0)
            return self._ret(1)
        elif name == "SCI_GetTickCount":
            return self._ret(self.virtual_ms & 0xFFFFFFFF)
        elif name in ("GUIWIN_SetTitleDisplay", "GUIWIN_SetSoftkeyDisplay", "GUIWIN_SetStbState"):
            return self._ret(0)
        elif name == "SFS_CreateDirectory":
            p = self._vfs_norm(self.r_wstr_z(r0))
            if p and (p.startswith("D:\\") or p.startswith("E:\\")):
                self.vfs_dirs.add(p.rstrip("\\"))
                return self._ret(0)
            return self._ret(1)
        elif name == "SFS_DeleteFileInternal":
            p = self._vfs_norm(self.r_wstr_z(r0))
            k = self._vfs_key(p)
            if k is not None:
                del self.vfs_files[k]
                return self._ret(0)
            return self._ret(1)
        elif name == "SFS_CreateFileInternal":
            # mode 0x31 = READ|OPEN_EXISTING, 0x22 = WRITE|CREATE_ALWAYS
            p = self._vfs_norm(self.r_wstr_z(r0))
            mode = r1
            if not p or not (p.startswith("D:\\") or p.startswith("E:\\")):
                return self._ret(0)
            parent = p.rsplit("\\", 1)[0]
            if parent.rstrip("\\") not in self.vfs_dirs and parent not in ("D:", "E:"):
                if parent.upper() not in {d.upper() for d in self.vfs_dirs}:
                    return self._ret(0)
            k = self._vfs_key(p)
            if mode == 0x31:
                if k is None:
                    return self._ret(0)
                p = k
            elif mode == 0x22:
                if k is not None:
                    p = k
                self.vfs_files[p] = bytearray()
            else:
                if k is not None:
                    p = k
                else:
                    self.vfs_files[p] = bytearray()
            fh = self._vfs_next_h
            self._vfs_next_h += 1
            self.vfs_handles[fh] = {"path": p, "pos": 0, "mode": mode}
            return self._ret(fh)
        elif name == "SFS_CloseFile":
            self.vfs_handles.pop(r0, None)
            return self._ret(0)
        elif name == "SFS_GetFileSizeInternal":
            info = self.vfs_handles.get(r0)
            if not info:
                return self._ret(1)
            sz = len(self.vfs_files.get(info["path"], b""))
            if r1:
                self.w_u32(r1, sz)
            return self._ret(0)
        elif name == "SFS_SetFilePointerInternal":
            # AAPCS 64-bit: r0=h, r2=off_lo, r3=off_hi, [sp+0]=origin
            info = self.vfs_handles.get(r0)
            if not info:
                return self._ret(1)
            raw_off = (r3 << 32) | r2
            if raw_off >= (1 << 63):
                raw_off -= (1 << 64)
            origin = self.r_u32(sp + 0)
            sz = len(self.vfs_files.get(info["path"], b""))
            if origin == 0:
                new_pos = raw_off
            elif origin == 1:
                new_pos = info["pos"] + raw_off
            else:
                new_pos = sz + raw_off
            info["pos"] = max(0, min(sz, int(new_pos)))
            return self._ret(0)
        elif name == "SFS_ReadFileInternal":
            # (h, buf, to_read, *read_out, ovl)
            info = self.vfs_handles.get(r0)
            if not info:
                return self._ret(1)
            data = self.vfs_files.get(info["path"], bytearray())
            pos = info["pos"]
            chunk = bytes(data[pos : pos + r2])
            if chunk:
                uc.mem_write(r1, chunk)
                info["pos"] = pos + len(chunk)
            if r3:
                self.w_u32(r3, len(chunk))
            return self._ret(0)
        elif name == "SFS_WriteFileInternal":
            # (h, buf, to_write, *written_out, ovl)
            info = self.vfs_handles.get(r0)
            if not info:
                return self._ret(1)
            data = self.vfs_files.setdefault(info["path"], bytearray())
            chunk = bytes(uc.mem_read(r1, r2)) if r2 else b""
            pos = info["pos"]
            end = pos + len(chunk)
            if end > len(data):
                data.extend(b"\x00" * (end - len(data)))
            data[pos:end] = chunk
            info["pos"] = end
            if r3:
                self.w_u32(r3, len(chunk))
            return self._ret(0)
        elif name == "SFS_FindFirstFile":
            pat = self._vfs_norm(self.r_wstr_z(r0))
            entries = self._vfs_match(pat)
            if not entries:
                return self._ret(0)
            fh = self._vfs_next_find
            self._vfs_next_find += 1
            self._vfs_fill_find(r1, entries[0])
            self.vfs_finds[fh] = entries[1:]
            return self._ret(fh)
        elif name == "SFS_FindNextFile":
            entries = self.vfs_finds.get(r0)
            if not entries:
                return self._ret(1)
            self._vfs_fill_find(r1, entries.pop(0))
            return self._ret(0)
        elif name == "SFS_FindClose":
            self.vfs_finds.pop(r0, None)
            return self._ret(0)

    def r_wstr_z(self, addr: int, max_chars: int = 260) -> str:
        if not addr:
            return ""
        raw = bytes(self.uc.mem_read(addr, max_chars * 2))
        out = []
        for i in range(0, len(raw) - 1, 2):
            cu = raw[i] | (raw[i + 1] << 8)
            if cu == 0:
                break
            out.append(chr(cu))
        return "".join(out)

    def _vfs_norm(self, path: str) -> str:
        p = path.replace("/", "\\").strip()
        if len(p) >= 2 and p[1] == ":":
            p = p[0].upper() + p[1:]
        return p

    def _vfs_key(self, path: str) -> str | None:
        pu = self._vfs_norm(path).upper()
        for k in self.vfs_files:
            if k.upper() == pu:
                return k
        return None

    def vfs_put(self, path: str, data: bytes) -> None:
        p = self._vfs_norm(path)
        parts = p.split("\\")
        for i in range(1, len(parts)):
            d = "\\".join(parts[:i])
            if d:
                self.vfs_dirs.add(d)
        self.vfs_files[p] = bytearray(data)

    def _vfs_match(self, pattern: str) -> list[dict[str, Any]]:
        import fnmatch
        if "\\" not in pattern:
            return []
        folder, mask = pattern.rsplit("\\", 1)
        folder_u = folder.rstrip("\\").upper()
        mask_l = mask.lower()
        found: list[dict[str, Any]] = []
        seen: set[str] = set()
        for d in sorted(self.vfs_dirs):
            du = d.rstrip("\\")
            if "\\" not in du:
                continue
            par, name = du.rsplit("\\", 1)
            if par.rstrip("\\").upper() == folder_u and fnmatch.fnmatch(name.lower(), mask_l):
                if name.lower() not in seen:
                    seen.add(name.lower())
                    found.append({"name": name, "is_dir": True, "size": 0})
        for fp, data in sorted(self.vfs_files.items()):
            if "\\" not in fp:
                continue
            par, name = fp.rsplit("\\", 1)
            if par.rstrip("\\").upper() == folder_u and fnmatch.fnmatch(name.lower(), mask_l):
                if name.lower() not in seen:
                    seen.add(name.lower())
                    found.append({"name": name, "is_dir": False, "size": len(data)})
        return found

    def _vfs_fill_find(self, fd_addr: int, entry: dict[str, Any]) -> None:
        self.uc.mem_write(fd_addr, b"\x00" * 0x22C)
        self.w_u16(fd_addr + 0x14, 0x10 if entry["is_dir"] else 0x20)
        self.w_u32(fd_addr + 0x18, entry["size"])
        enc = (entry["name"][:255] + "\x00").encode("utf-16-le")
        self.uc.mem_write(fd_addr + 0x1C, enc)

    def drain_queue(self) -> None:
        guard = 0
        while self.msg_queue and guard < 24:
            guard += 1
            item = self.msg_queue.pop(0)
            if item[0] == "__CB__":
                self.call_thumb(item[1], item[2])
            elif item[0] == "__CLOSE_WIN__":
                _, cw, cproc, cadd = item
                self._closing_add_data[cw] = cadd
                try:
                    self.call_thumb(cproc, cw, 0xF022, 0)
                finally:
                    self._closing_add_data.pop(cw, None)
            elif item[0] == "__DELIVER_MO__":
                _, sim, dest, text = item
                rec_id = self._next_rec_id
                self._next_rec_id += 1
                self.make_sms_node(rec_id, dest, text, True, False, sim, self.rtc_sec, storage=1, failed=False)
                if "sms_v2_on_send_cnf" in self.syms:
                    prev_seq = self._created_win_seq
                    self.call_thumb(self.syms["sms_v2_on_send_cnf"], sim, 1)
                    if self._created_win_seq != prev_seq and self.focus_win in self.open_wins:
                        self.msg_queue.append((self.focus_win, 0xF021, 0))
            else:
                tw, tm, tp = item
                if tw in self.open_wins:
                    self.call_thumb(self.open_wins[tw]["proc"], tw, tm, tp)

    def send_win_msg(self, win_id: int, msg_id: int, param: int = 0) -> int:
        w = self.open_wins.get(win_id)
        if not w or not w["proc"]:
            return 0
        self.focus_win = win_id
        ret = self.call_thumb(w["proc"], win_id, msg_id, param)
        self.drain_queue()
        return ret

    def dispatch_key(self, win_id: int, msg_id: int, param: int = 0) -> int:
        """Model real Stock V05 MMK_DispatchMsg: active control sees keys BEFORE win_proc."""
        w = self.open_wins.get(win_id)
        if not w or not w["proc"]:
            return 0
        self.focus_win = win_id
        ah = w.get("atv_handle", 0)
        c = self.ctrls.get(ah) if ah else None
        if c and not c["disabled"]:
            if 0xFA08 <= msg_id <= 0xFA12:
                if c["mode"] == 4:  # 123 mode
                    ch = "0" if msg_id == 0xFA12 else str(msg_id - 0xFA08 + 1)
                    c["text"] += ch
                    self._last_tap_key = None
                else:
                    opts = MULTITAP_MAP.get(msg_id, "0" if msg_id == 0xFA12 else chr(ord("a") + (msg_id - 0xFA08)))
                    if msg_id == self._last_tap_key and (self.virtual_ms - self._last_tap_ms) <= 900 and c["text"]:
                        self._last_tap_idx = (self._last_tap_idx + 1) % len(opts)
                        ch = opts[self._last_tap_idx]
                        if c["mode"] == 3:
                            ch = ch.upper()
                        c["text"] = c["text"][:-1] + ch
                    else:
                        self._last_tap_key = msg_id
                        self._last_tap_idx = 0
                        ch = opts[0]
                        if c["mode"] == 3 or (c["mode"] == 1 and not c["text"]):
                            ch = ch.upper()
                        c["text"] += ch
                    self._last_tap_ms = self.virtual_ms
                return self.send_win_msg(win_id, 0xE030)  # MSG_EDIT_UPDATE
            elif msg_id == 0xFA13:  # HASH cycles IM inside CTRLTEXTEDIT and posts 0xE093
                self._last_tap_key = None
                c["mode"] = (c["mode"] + 1) % 5
                im_ptr = c["im_ptr"]
                if c["mode"] == 4:
                    self.w_u8(im_ptr + 4, 0x02)
                    self.w_u8(im_ptr + 5, 0x00)
                elif c["mode"] == 3:
                    self.w_u8(im_ptr + 4, 0x20)
                    self.w_u8(im_ptr + 5, 0x01)
                else:
                    self.w_u8(im_ptr + 4, 0x10)
                    self.w_u8(im_ptr + 5, 0x01)
                return self.send_win_msg(win_id, 0xE093)
            elif msg_id == 0xFA17:  # CANCEL
                self._last_tap_key = None
                if c["text"]:
                    c["text"] = c["text"][:-1]
                    return self.send_win_msg(win_id, 0xE030)
                return self.send_win_msg(win_id, 0xE002)  # MSG_NOTIFY_CANCEL
            elif msg_id == 0xFC17:  # KEYLONG_CANCEL
                self._last_tap_key = None
                if c["text"]:
                    c["text"] = ""
                    return self.send_win_msg(win_id, 0xE030)
        return self.send_win_msg(win_id, msg_id, param)

    def tick_timers(self, elapsed_ms: int) -> int:
        """Advance virtual time and dispatch expired MSG_TIMER (0xF020) events."""
        self.virtual_ms += max(0, elapsed_ms)
        fired = 0
        for tid, info in list(self.timers.items()):
            if not info["active"]:
                continue
            win_id = info["win_id"]
            if win_id not in self.open_wins:
                info["active"] = False
                continue
            info["remaining_ms"] -= elapsed_ms
            if info["remaining_ms"] <= 0:
                if info["periodic"]:
                    info["remaining_ms"] = info["period_ms"]
                else:
                    info["active"] = False
                if self.focus_win == win_id:
                    self.send_win_msg(win_id, 0xF020, info["param_addr"])
                    fired += 1
        return fired

    def _sync_g_mmisms_order(self) -> None:
        """Maintain real Stock g_mmisms_order (0x81ACE798) heads & counts for native GetBoxCount/GetOrderByBox."""
        base = 0x81ACE798
        b1 = self.boxes[1]
        unread_nodes = [st for st in b1 if ((self.r_u32(st + 0x0C) >> 3) & 0xF) in (1, 3)]
        read_nodes = [st for st in b1 if st not in unread_nodes]

        def link_list(nodes: list[int]) -> int:
            for idx, st in enumerate(nodes):
                nxt = nodes[idx + 1] if idx + 1 < len(nodes) else 0
                self.w_u32(st + 0x60, nxt)
            return nodes[0] if nodes else 0

        self.w_u16(base + 0x1A, len(unread_nodes))
        self.w_u16(base + 0x28, len(read_nodes))
        self.w_u16(base + 0x8A, len(b1))
        self.w_u32(base + 0xC4, link_list(unread_nodes))
        self.w_u32(base + 0xC8, link_list(read_nodes))
        self.w_u32(base + 0xCC, 0)

        # Unread per-SIM counters
        sim_unread = [0, 0]
        for st in unread_nodes:
            flg = self.r_u32(st + 0x0C)
            sim = (flg >> 12) & 7
            if sim in (0, 1):
                sim_unread[sim] += 1
        self.w_u16(base + 0x2A, sim_unread[0])
        self.w_u16(base + 0x2C, sim_unread[1])
        self.w_u16(base + 0x36, len(unread_nodes))

        # Boxes 2 (sent), 3 (failed/outbox), 4 (draft)
        for box, cnt_off, head_off in ((2, 0xA6, 0xD0), (3, 0xB4, 0xD4), (4, 0xC2, 0xD8)):
            lst = self.boxes[box]
            self.w_u16(base + cnt_off, len(lst))
            self.w_u32(base + head_off, link_list(lst))

    def make_sms_node(
        self,
        rec_id: int,
        raw_num: str,
        text: str,
        is_out: bool,
        unread: bool,
        sim: int,
        ts: int,
        storage: int = 1,
        failed: bool = False,
    ) -> int:
        if storage == 1:
            nv = bytearray(0xE8)
            nv[0] = 1
            enc_u16 = text[:140].encode("utf-16-be")
            tpdu = bytearray()
            if is_out:
                tpdu.append(0x01)
                tpdu.append(0x01)
                tpdu.extend([0x04, 0x91, 0x21, 0x43])
                tpdu.append(0x00)
                tpdu.append(0x08)
                tpdu.append(len(enc_u16))
                tpdu.extend(enc_u16)
            else:
                tpdu.append(0x00)
                tpdu.extend([0x04, 0x91, 0x21, 0x43])
                tpdu.append(0x00)
                tpdu.append(0x08)
                tpdu.extend([0x42, 0x21, 0x20, 0x81, 0x04, 0x00, 0xF4])
                tpdu.append(len(enc_u16))
                tpdu.extend(enc_u16)
            nv[0x10] = len(tpdu) & 0xFF
            nv[0x11] = (len(tpdu) >> 8) & 0xFF
            nv[0x12 : 0x12 + len(tpdu)] = tpdu[: min(len(tpdu), 0xB0)]
            self.nv_efs[0xC380 + rec_id] = bytes(nv)

        st = self.alloc(0x74)
        self.w_u32(st + 0x04, ts)
        self.w_u16(st + 0x08, rec_id)
        if is_out:
            mo_mt = 5 if failed else 6
            box = 3 if failed else 2
        else:
            mo_mt = 1 if unread else 2
            box = 1

        has_alpha = any(ch.isalpha() for ch in raw_num)
        msg_type_bits = (1 << 9) if has_alpha else 0
        # Bit [14:12] holds sim for native GetAddrByOrder (0x88389088); bit [20:18] holds sim when storage==1 (STATE_DUAL_SYS)
        sim_bits = ((sim & 7) << 12) | (((sim & 7) << 18) if storage == 1 else 0)
        flag = (storage & 3) | (mo_mt << 3) | msg_type_bits | sim_bits
        self.w_u32(st + 0x0C, flag)

        if has_alpha:
            self.w_cstr(st + 0x10, raw_num[:38])
        else:
            bcd_len, ton, packed = ascii_to_bcd_bytes(raw_num)
            self.w_u8(st + 0x10, bcd_len)
            self.w_u8(st + 0x11, ton)
            self.uc.mem_write(st + 0x12, packed[:20])

        self.w_u8(st + 0x3A, min(len(text), 14))
        self.uc.mem_write(st + 0x3C, text[:14].encode("utf-16-le"))

        self.node_raw_nums[st] = (raw_num, sim)
        self.node_full_texts[st] = text
        self.boxes[box].append(st)
        self._sync_g_mmisms_order()
        return st

    # ---- High-level workflows for CLI / GUI ----
    def boot_cold(self) -> None:
        buf = self.alloc(64)
        self.call_thumb(0x885E7D20, buf, 0, 1, until=0x885E7D24)

    def seed_demo_data(self) -> None:
        self.pb_contacts["1155551234"] = "Mama"
        self.pb_contacts["1144449876"] = "Carlos Trabajo"
        self.pb_contacts["1122223344"] = "Laura"

        self.make_sms_node(10, "+5491122223344", "Ayer nos vimos ahi", False, False, 1, self.rtc_sec - 86400, storage=1)
        self.make_sms_node(11, "+5491144449876", "No se pudo enviar este aviso", True, False, 0, self.rtc_sec - 6800, storage=1, failed=True)
        self.make_sms_node(12, "+5491155551234", "Hola hijo! Cuando llegas a cenar hoy?", False, True, 0, self.rtc_sec - 600, storage=1)
        self.make_sms_node(13, "+5491155551234", "Salgo en 15 min, llevo empanadas!", True, False, 0, self.rtc_sec - 400, storage=1)
        self.make_sms_node(14, "+5491155551234", "Genial, te esperamos en casa con tu hermana!", False, True, 0, self.rtc_sec - 120, storage=2)

        lk, lraw, lw = self.alloc(32), self.alloc(32), self.alloc(64)
        self.w_cstr(lk, "1122223344")
        self.w_cstr(lraw, "+5491122223344")
        self.uc.mem_write(lw, "Paso a las 18".encode("utf-16-le") + b"\x00\x00")
        self.call_thumb(self.syms["sms_v2_save_draft"], lk, lraw, lw, 13)

    def open_sms_app(self) -> None:
        self.call_thumb(0x8836F6D2)
        if WIN_LIST in self.open_wins:
            self.send_win_msg(WIN_LIST, 0xF021)

    def open_compose_app(self, dest: str = "", body: str = "") -> None:
        dest_p = self.alloc(32) if dest else 0
        if dest_p:
            self.w_cstr(dest_p, dest)
        wptr = 0
        wlen = len(body)
        if body:
            wptr = self.alloc((wlen + 1) * 2)
            self.uc.mem_write(wptr, body.encode("utf-16-le") + b"\x00\x00")
        self.call_thumb(self.syms["sms_v2_open_compose"], dest_p, wptr, wlen)
        if WIN_COMPOSE in self.open_wins:
            self.send_win_msg(WIN_COMPOSE, 0xF021)

    def open_settings_app(self) -> None:
        self.call_thumb(self.syms["sms_v2_open_settings"], 0)
        if WIN_SETTINGS in self.open_wins:
            self.send_win_msg(WIN_SETTINGS, 0xF021)

    def open_app(self, app_name: str) -> int:
        apps = load_registered_apps()
        match = next((a for a in apps if a.get("name") == app_name), None)
        if not match:
            raise ValueError(f"Unknown or disabled app in apps_registry.json: {app_name!r}")
        entry = match["entry_symbol"]
        if entry not in self.syms:
            raise KeyError(f"App entry symbol {entry!r} not found in ELF (rebuild firmware first)")
        prev_seq = self._created_win_seq
        self.call_thumb(self.syms[entry])
        wid = int(match["win_id"], 16)
        if wid in self.open_wins and self._created_win_seq != prev_seq:
            self.send_win_msg(wid, 0xF021)
        elif self.focus_win in self.open_wins and self._created_win_seq != prev_seq:
            wid = self.focus_win
            self.send_win_msg(wid, 0xF021)
        return wid

    def close_win(self, win_id: int) -> None:
        if win_id in self.open_wins:
            self.call_thumb(0x885FA242, win_id)
            self.drain_queue()

    def press_key(self, key: str | int) -> int:
        if isinstance(key, int):
            msg_id = key
        else:
            k = key.strip().lower()
            if k not in KEY_NAME_TO_MSG:
                raise ValueError(f"Unknown key name: {key!r}")
            msg_id = KEY_NAME_TO_MSG[k]
        prev_focus = self.focus_win
        prev_seq = self._created_win_seq
        ret = self.dispatch_key(self.focus_win, msg_id)
        if self._created_win_seq != prev_seq and self.focus_win in self.open_wins:
            self.send_win_msg(self.focus_win, 0xF021)  # MSG_OPEN_WINDOW
        elif self.focus_win != prev_focus and self.focus_win in self.open_wins:
            self.send_win_msg(self.focus_win, 0xF024)  # MSG_GET_FOCUS
        return ret

    def type_text(self, text: str) -> bool:
        w = self.open_wins.get(self.focus_win)
        if not w:
            return False
        ah = w.get("atv_handle", 0)
        c = self.ctrls.get(ah) if ah else None
        if not c:
            # Fallback to any control in focus_win if active handle wasn't set yet
            for ctrl in reversed(list(self.ctrls.values())):
                if ctrl["win"] == self.focus_win and not ctrl["disabled"]:
                    c = ctrl
                    break
        if not c:
            return False
        c["text"] = text
        self.send_win_msg(self.focus_win, 0xE030)
        return True

    def set_sim_state(self, sim0_ok: bool, sim1_ok: bool) -> None:
        self.sim_ok[0] = bool(sim0_ok)
        self.sim_ok[1] = bool(sim1_ok)
        if self.focus_win in self.open_wins:
            self.send_win_msg(self.focus_win, 0xF025)

    def inject_incoming_sms(self, sender: str, text: str, sim: int = 0, storage: int = 1) -> bool:
        rec_id = self._next_rec_id
        self._next_rec_id += 1
        self.rtc_sec += 3
        self.make_sms_node(rec_id, sender, text, False, True, sim, self.rtc_sec, storage=storage)
        before = self.new_msg_prompt_calls
        self.call_thumb(0x885C8B82, until=0x885C8B86)
        self.drain_queue()
        return self.new_msg_prompt_calls > before

    def trigger_alert_read(self) -> None:
        self.call_thumb(self.syms["sms_v2_hook_alert_read"])
        if self.focus_win in self.open_wins:
            self.send_win_msg(self.focus_win, 0xF021)
