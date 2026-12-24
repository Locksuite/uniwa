# Unisoc UMS9117 (`MOCOR_20A_MP_W20.46.4`) Firmware Reference

Applies to Unisoc UMS9117 (`MOCOR_20A_MP_W20.46.4`) 240x320 firmware `.pac` images. Verify offsets in your target `.pac` with `pac_tool.py info`.

## 1. PAC Container & Partitions

- Header size: `2124` bytes (`0x84C`).
  - `2116..2120`: magic `0xFFFAFFFA`
  - `2120..2122`: `wCRC1` = Spreadtrum CRC-16 (poly `0xA001`, init `0`) over `pac[0:2120]`
  - `2122..2124`: `wCRC2` = Spreadtrum CRC-16 over `pac[2124:]`
- Key partitions (typical layout; verify offsets in your PAC):
  - `UserImg` (`EXEC_USER_IMAGE.bin`): PAC offset `966872` .. `17739992` (`0xFFF000` bytes).
    - Starts with `512`-byte (`0x200`) unsigned `DHTB` header (`44 48 54 42 01 00 ...`, payload size `0xFFEE00`).
    - Loaded at virtual address **`0x88000000`** (`VA = 0x88000000 + (pac_off - 966872)`).
  - `MMIRes` (`mmi_res_240X320.bin`): PAC offset `17739992` .. `33231304`.
  - `KernelImg` (`EXEC_KERNEL_IMAGE.bin`): PAC offset `39031240` .. `51634536`.

## 2. Free Zero Caves in `EXEC_USER_IMAGE.bin`

Verify with `pac_tool.py` before placing code (check which caves are all `0x00` bytes in your exact `.pac`):
- `0x88EC0100 .. 0x88EE4000`
- `0x88D9FD05 .. 0x88DAE000`
- `0x88EF9E62 .. 0x88F00400`
- `0x88F24157 .. 0x88F29000`
- `0x88FB47EA .. 0x88FB8000`

## 3. Verified Thumb API Addresses (`UserImg`)

All addresses have Thumb bit (`+1`) included for C function pointers, EXCEPT `SCI_ALLOCA`/`SCI_FREE` which are ARM veneers (even address):
- Memory:
  - `SCI_ALLOCA(size, file, line)` = **`0x880A1D3C`** (ARM-mode veneer `ldr pc,[pc,#-4]` -> NO Thumb bit; `0x880A1D3D` crashes with undefined-instruction)
  - `SCI_FREE(ptr, file, line)` = **`0x880A1D4C`** (ARM-mode veneer, NO Thumb bit)
- Windows & Messages:
  - `MMK_CreateWin(const MMI_WIN_TAB_ITEM_T *tab, void *add_data)` = `0x88364011`
  - `MMK_CloseWin(win_id)` = `0x8836674F`
  - `MMK_GetWinAddDataPtr(win_id)` = `0x883652D9`
  - `MMK_SendMsg(win_id, msg_id, param)` = `0x88365EE9`
- Backlight, Window Display & Localization:
  - `MMIDEFAULT_TurnOnBackLight()` = `0x885F449D` (`mmi_default.c`)
  - `MMIDEFAULT_AllowTurnOffBackLight(uint32 allow)` = `0x885F44EF` (`mmi_default.c`)
  - `GUIWIN_SetStbState(win_id)` = `0x88B4A671`, `GUIWIN_SetSoftkeyDisplay(win_id, 2, 1)` = `0x88B4A611`, `GUIWIN_SetTitleDisplay(win_id, 1)` = `0x88B4A60D` (ALL require `r0 = MMI_WIN_ID_T win_id`, never `0/1`!)
  - `MMI_GetLabelTextByLang(uint32 label_id, MMI_STRING_T *out)` = `0x88B50CE9`
    - Pass `label_id = 0x40000019` to detect current UI language (`0x0590..0x05FF` = Hebrew).
- LCD & Text (`GUILCD` / `GUISTR`):
  - `LCD_DEV_MAIN` = `0x88F0E68C` (`{0, 0}`)
  - `GUILCD_GetPixelFormat(dev)` = `0x88090C19` (**`fmt == 0 || fmt == 9` -> 32-bit `ARGB8888`**, otherwise 16-bit `RGB565`!)
  - `GUILCD_GetLayerInfo(dev, &stride, &w, &h, &fb)` = `0x88B4BD2D` (`stride` in pixels, e.g. `240`)
  - `GUILCD_InvalidateRect(dev, GUI_RECT_T rect)` = `0x882EC081` (**takes 8-byte `GUI_RECT_T` by value** in `r1, r2`, NEVER `&rect` pointer!)
  - `GUISTR_STYLE_Init(&style, align, font_px, color_rgb565)` = `0x8833C681`
  - `GUISTR_DrawTextToLCDInRect(dev, &disp_rect, &clip_rect, &mmi_str, &style, state, -1)` = `0x880B6E97`
  - `GUISTR_LineBreak(&style, wstr, wlen, state, max_px, &out_chars, &out_px, 8)` = `0x880B7203`
- File System (`SFS_*`):
  - `SFS_CreateFile(wpath, access, share, attr)` = `0x885D4403` (`access`: `0x31` = read existing, `0x22` = write/create)
  - `SFS_CloseFile(h)` = `0x885D45B5`
  - `SFS_DeleteFile(wpath, NULL)` = `0x885D4697`
  - `SFS_GetFileSize(h, &size)` = `0x885D4E1D`
  - `SFS_ReadFile(h, buf, len, &read, NULL)` = `0x885D4E4F`
  - `SFS_WriteFile(h, buf, len, &written, NULL)` = `0x885D4EA7`
  - `SFS_SetFilePointer(h, int64_offset, origin)` = `0x885D4F3B` (`origin=0` begin)
  - `SFS_FindFirstFile(wpattern, SFS_FIND_DATA_T *fd)` = `0x885D5041` (`fd` size `0x23C`; `+0x14` u16 attr `0x10`=dir; `+0x1C` UTF-16LE name)
  - `SFS_FindNextFile(h, fd)` = `0x885D5341` (`0` on success)
  - `SFS_FindClose(h)` = `0x885D537F`

## 4. Menu Tables, Dynamic Filter & Hook Chains

- **`GUIMENU_GROUP_T` Struct Layout (`28` bytes / `0x1C` per entry):**
  - `+0x00` (`uint32`): `item_ptr` (`MMI_MENU_ITEM_T *`, `40` bytes per item)
  - `+0x04` (`uint32`): `style` (`1` = standard, `5` = special)
  - `+0x08` (`uint32`): `title_text_id`
  - `+0x0C..+0x14` (`uint32[3]`): icons (`0x40000000`)
  - **`+0x18` (`uint32` / `uint16`): `item_count`** (NOTE: `+0x18` is AFTER `item_ptr`, NOT before it!)
- **Key Menu Groups (stock UMS9117 / MOCOR_20A):**
  - Group A (`0x88140478`): `item_ptr = 0x88F0C700`, `title = 0x40000DDB`, **`item_count` at `0x88140490`**.
  - Group B — **Main Menu / Apps** (`0x88140494`): `item_ptr = 0x88D87BF0`, `title = 0x40000DE2`, **`item_count` at `0x881404AC`**.
- **Menu Launch & Label Hooking Pattern:**
  - **Dynamic Menu Filter (if present):** Some builds wrap menu-group reads through a filter function that reads `*(uint16 *)(group_ptr + 0x18)` and filters/appends menu IDs from an internal table. Ensure your custom `menu_id` is not blocked by any filter table in your target `.pac` and that `item_count` covers your slot.
  - **Launch hook chain** (`r2 = menu_id`): Locate the menu dispatch hook pointer in your target `.pac` (by disassembling the menu dispatch path), point it to `YourMenuHook | 1`, and tail-call the previous handler if `menu_id` does not match.
  - **Label Text Hook Chain** (`MMI_GetLabelTextByLang` at `0x88B50CE8`, `r0 = label_id`, `r1 = MMI_STRING_T*`): Inspect `0x88B50CE8` in your target `.pac` to find the current label hook pointer, point it to `YourLabelHook | 1`, and tail-call the previous handler if `label_id` does not match.
