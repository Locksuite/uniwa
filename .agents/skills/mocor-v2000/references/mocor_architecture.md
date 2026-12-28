# MOCOR 20A Architecture Reference (Stock V05 B28B)

Verified rules for C development in `99_NO_FLASHEAR_DESARROLLO/v2000_sms_v2/`.

## 1. Memory Map & Binary Layout
- `EXEC_USER_IMAGE.bin` base: **`0x88000000`** (`EXEC_KERNEL_IMAGE.bin` base: `0x80a05e00`).
- Custom C payload injection: **`0x88D24000`**, max **`256 KB` (`262,144 B`)** (`custom.ld`), DHTB payload length patched at `+0x30`.
- Calling convention:
  - **Thumb functions**: always call with LSB `| 1` (`0x8835c025u`).
  - **ARM32 veneers** (`0x8809xxxx`, `sdk_DecodeSmsTpdu` `0x8835131c`): call **even** address (`0x8809e1fcu`).
- RAM anchors:
  - `0x81AD05A0`: `MMISMS_RAM_NV17` (800 B: `[0..749]` 1500 nibbles, `[752..755]` `g_rt` zeroed on cold boot, `[756..799]` `SmsV2PersistNv` 44 B).
  - `0x81ACE798`: `g_mmisms_order` (heads in section 5).

## 2. MMK Window & Control Lifecycle (Critical Bug Fixes)
- **Window IDs**: NEVER use `0x00070F13..16` (`MMI_GetWinIdName` @ `0x885FA9B6` / `0x8843A602` does an OOB table read). Use module `0x003E`: `0x003E0001..0x003E0007` (SMS V2; `7` is the dictation window) or `0x003E0100..0x003E0FFF` (future apps).
- **Default return from WinProc**: NEVER call a "default win handler" (`0x8835a992` is `MMK_DispatchWinMsg` -> infinite recursion -> stack overflow reboot). Always `return 0u;` for unhandled messages!
- **Control handles (`MMK_CreateControl`)**:
  1. `MMK_CreateControl` returns **`IGUICTRL_T *`**, NOT `MMI_HANDLE_T`.
  2. Immediately convert it: `uint32 h = sdk_IGUICTRL_GetCtrlHandle(ctrl_ptr);` (`0x88b4d25du`).
  3. Pass ONLY `h` (`MMI_HANDLE_T`) to `EDIT_*`, `MMK_SetActiveCtrl`, `MMK_SetCtrlDisableActive`, and `GUIAPICTRL_SetBothRect`.
- **Editbox (`CTRLTEXTEDIT`)**:
  - `GUIEDIT_INIT_DATA_T` is **`28` bytes** (`0x1c`), with `type = GUIEDIT_TYPE_TEXT` (**`1u`**, remapped from GUID `0x3E8` to `0x40B`). `type = 0` is invalid!
  - Always set white font ink after creation: `uint32 f = 14; uint16 c = 0xFFFF; sdk_EDIT_SetFont(h, &f, &c);`.
  - `sdk_EDIT_SetString(h, 0, 0)` is a NO-OP in Stock V05. Always clear with `sdk_EDIT_ClearAllStr(h)` (`0x880aa2cdu`).
  - Input mode check: `void *p = sdk_MMK_GetCtrlPtr(h);` -> read `im_ctrl_handle` at **`+0x88`** -> call `sdk_IM_GetType(im_h)` (`0x88064d1bu`).
  - Toggle active/inactive cleanly: `sdk_MMK_SetCtrlDisableActive(h, 1u)` disables focus (`0xF033`); `0u` re-enables before `sdk_MMK_SetActiveCtrl(h, 1u)`.

## 3. Text & LCD Drawing (`GUISTR`)
- `GUISTR_STYLE_T` is `0x2c` (44 B): `+0x00` `uint32 font` (px height `10..200`), **`+0x04` `uint16 font_color` (RGB565, NOT RGB888!)**, `+0x08` `uint32 align` (`0=left, 1=right, 2=center`).
- `GUISTR_STATE_V05 = 0x00000019u`.
- Use `GUI_LCD_DEV_INFO dev = {0, 0};` — never call `MMK_GetWinLcdDev` or `MMK_GetWinNodeByH`.
- Draw with `sdk_GUI_FillRect` + `sdk_GUISTR_DrawTextInRect`, flush with `sdk_StoreUpdateRect(dev, rect)` (`y >= 18` ONLY so StatusBar `0..17` stays intact).

## 4. Exact Key & Message IDs
- `MSG_TIMER = 0xF020`, `MSG_OPEN_WINDOW = 0xF021`, `MSG_CLOSE_WINDOW = 0xF022`, `MSG_FULL_PAINT = 0xF025`, `MSG_CTL_PAINT = 0xF035`.
- Edit notifications: `MSG_EDIT_UPDATE = 0xE030`, `MSG_EDIT_IMSYNC = 0xE093`, `MSG_NOTIFY_OK_ALT = 0xE000`.
- Keys: `KEY_RED = 0x18` (NOT `0x19`), `KEY_OK = 0x16`, `KEY_CANCEL = 0x17`, `KEY_WEB = 0x1B`, `KEY_STAR = 0x11`, `KEY_0 = 0x12`, `KEY_HASH = 0x13`.
- Bases: `KEYDOWN = 0xFA00`, `KEYUP = 0xFB00`, `KEYLONG = 0xFC00`, `KEYPRESSUP = 0xFD00`, `KEYREPEAT = 0xFE00`.

## 5. MMISMS Storage & NV1500
- `MMISMS_STATE_T` is `0x74` bytes (`116 B`): `preview_len` at `+0x3a`, `preview[14]` at `+0x3c`, `next_ptr` `+0x60`, `longsms_next` `+0x70`. Always validate linked pointers with `((uint32)p >> 28) == 8u`.
- Enumerate Stock orders safely with `sdk_GetBoxCount(box)` + `sdk_GetOrderByBox(box, idx)` (`box 1..4`). SIM SMS bodies load asynchronously via `sdk_SMS_ReadByOrder` -> `MSG_SMSV2_READ_DONE` (`0x0107`).
- Never call `SFS_CreateFile` during boot or `MSG_OPEN_WINDOW`.
- **Order list at `0x81ACE798`** (verified in Unicorn with real Stock code, `dictado/verificacion/lista_real.py`): heads `+0xC4` just arrived, `+0xC8` unread (count `+0x28`), `+0xCC` read, `+0xD0` sent, `+0xD4` failed, `+0xD8` drafts; pool at `0x81ACE93C`.
- **State = bits 3..6 of the flag at `+0xc`** (table `0x88b3c4b6`): `1` unread, `2` read, `3`/`4` unread/read delivery report, **`5` sent, `6` failed**, `7` draft. Our header had 5 and 6 swapped until V3. SIM is bits 12..14, folder bits 18..20.
- **Long SMS**: `+0` u16 reference, `+2` total, `+3` part (from 1), chained by `longsms_next`, 6 parts per chain. If a part is missing, moving the first one moves the rest: ask for every status change before the first move.
- **Change a state**: `UpdateSmsStatus`, then `0x88b3cd92` to move the node. **Delete**: status `0`, then `0x88b3c388` with the node. Editing only the flag corrupts the list. NV status: SMS `1` read / `2` unread, delivery report `8` / `9`.
- **Sending**: current operation at `0x81ad224c`. Stock retries up to 3 times (`op[1]`), only while `op+0x1504 == 3`. Report a failure only after the last one.
- **NV items used by V3**: `0xC9D0` dictation setup, `0xC9E4..0xC9F5` drafts.

## 6. Strict Typed Mini-SDK (`include/v2000_sdk_strict.h`)
- Always include `v2000_sdk_strict.h` (via `sms_v2.h`) and call the `msdk_*` inline wrappers rather than raw `uint32`/`void *` casts:
  - `MmiWinId` (`MMI_WIN_ID(x)` / `WIN_ID_SMSV2_*`) — window handles/IDs in safe `0x003Exxxx` range.
  - `IguiCtrlPtr` (`msdk_mmk_create_control`) vs `MmiCtrlHandle` (`msdk_iguictrl_get_handle(ptr)`). Mixing them fails at compile time under `-Werror`.
  - `Color565` (`S30_*_565` / `COLOR565_RGB(...)`) vs `Color888` (`S30_*_888` / `color888_to_565(...)`).
  - `msdk_gui_fill_rect` and `msdk_store_update_rect` automatically clip `y < 18` to protect the native 18px StatusBar.
  - `msdk_mmk_get_win_add_data`, `msdk_mmk_get_win_add_data_ptr`, `msdk_mmk_set_win_add_data` let new apps store heap state pointers per window without `.data`/`.bss`.

## 7. Reusable Widget Library (`nokia_ui.h`) & New App Generator (`new_app_template/`)
- **Reusable widgets (`include/nokia_ui.h` / `src/nokia_ui.c`)**: completely decoupled from `sms_v2.h` / `SmsV2Runtime`. Exposes `nokia_draw_header`, `nokia_draw_header_ascii`, `nokia_draw_softkeys`, `nokia_draw_softkeys_ascii`, `nokia_draw_list_item`, `nokia_draw_card`, `nokia_draw_pill`, `nokia_draw_dialog_frame`, `nokia_draw_dialog`, `nokia_draw_progress`, `nokia_draw_scrollbar`, `nokia_edit_create`, `nokia_edit_set_active`, `nokia_edit_repaint`, `nokia_edit_clear`, `nokia_edit_get_text`.
- **Creating a new app**:
  ```powershell
  python new_app_template\create_app.py mi_app --title "Mi App"
  ```
  - Automatically reserves free IDs in `0x003E0100..0x003E0FFF` via `add_discovery.py window-id`, generates `apps/mi_app/mi_app.{h,c}` (zero `.data`/`.bss`, heap allocated on open and freed on `MSG_CLOSE_WINDOW`), and registers the app in `apps_registry.json`.
  - Enabled apps in `apps_registry.json` are compiled automatically by `build_v2000_sms_v2.py`, validated by `check_v2000.py`, and launchable in `sim_run.py` (`open_app:mi_app`) or `sim_gui.py --app mi_app`.

## 8. Verified Hardware & External Suite Rules (`SCTLR.A = 1`, LCD, SFS, Hook Chaining)
- **Strict alignment (`SCTLR.A = 1`)**: UMS9117 Kernel enables `SCTLR.A = 1` permanently. Always compile C payloads with **`-mno-unaligned-access`** and verify zero unaligned `LDR/STR/LDRH/STRH` immediates in ELF disassembly.
- **Direct framebuffer rendering (`GUILCD_GetPixelFormat`)**: Call `GUILCD_GetPixelFormat` (V05 `0x883345e9`, V09 `0x88090c19`) + `GUILCD_GetLayerInfo` (V05 `0x880ad229`, V09 `0x88b4bd2d`). If `fmt == 0 || fmt == 9`, framebuffer is **32-bit ARGB8888**; otherwise **16-bit RGB565**. Clip `y >= 18` before writing pixels and flush via `MMITHEME_StoreUpdateRect` / `GUILCD_InvalidateRect`.
- **SFS on `D:\` and `E:\` (`SFS_*Internal`)**: Use `SFS_CreateFileInternal` (`0x88351c13` V05 / `0x885d4403` V09; `0x31`=read existing, `0x22`=create/write) with `D:\` (internal) or `E:\` (microSD), never `C:\` and never at boot/`MSG_OPEN_WINDOW` on V05. Allocate `SFS_FIND_DATA_T` (`0x22C` B) on the heap, because `SFS_FindFirstFile` (`0x264` B) and `SFS_FindNextFile` (`0x254` B) use large internal stack frames.
- **Window chrome & Backlight**: `GUIWIN_SetTitleDisplay`, `GUIWIN_SetSoftkeyDisplay`, `GUIWIN_SetStbState` require `r0 = MMI_WIN_ID_T`. Call `MMIDEFAULT_AllowTurnOffBackLight(0)` when reading/playing and always restore `AllowTurnOffBackLight(1)` on `MSG_LOSE_FOCUS` and `MSG_CLOSE_WINDOW`. Always return `0u` on `KEY_RED` (`0x18`).
- **Dual-slot CRC persistence**: For SD/SFS saves (`?:\App\slot{a,b}.dat`), keep two alternating slots with `magic + seq + FNV-1a/CRC32` so power loss never corrupts user state.
- **Hook chaining & upstream traps (`referencia_mocor_native_suite`)**: Reference copy of `ASDFG0537701349/mocor-native-suite` resides in `99_NO_FLASHEAR_DESARROLLO/referencia_mocor_native_suite/`. Beware its header bugs before reusing: `MSG_FULL_PAINT` (`0xF025`) and `MSG_GET_FOCUS` (`0xF024`) are swapped, `KEY_0` (`0x12`), `KEY_HASH` (`0x13`), and `KEY_GREEN`/`LSK` (`0x05`) are mislabeled, `skill/resources/mocor_api.h` has wrong `MMK_SendMsg` (`0x88365EE9`) and swapped `SFS_CloseFile`/`GetFileSize`, and `zim_reader` requires `-DZSTD_LINUX_KERNEL` to avoid `g_debuglevel` in `.bss` plus refactoring `load_bookmarks` (`4,108 B` stack).
