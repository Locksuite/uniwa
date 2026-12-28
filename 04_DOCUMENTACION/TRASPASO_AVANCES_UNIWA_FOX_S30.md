# Traspaso Técnico — Firmware Unificado UNIWA V2000 + FOX Series 30+

> **Documento histórico**, del 3/12/2026. Los `.pac` y hashes de abajo son de versiones anteriores. Lo vigente es la ROM V3: `ARCHIVO_MAESTRO_V2000.md`, sección 26.

**Fecha:** 2026-12-03  
**Carpeta de trabajo:** `v2000_fox_s30/`  
**Base utilizada:**
- Base ABI endurecida de Sección 12 (`V2000_TRASPASO_NOKIA_SMS_V2 (1).zip` / `99_NO_FLASHEAR_DESARROLLO/v2000_sms_v2/`).
- Firmware Stock V05 IPS: `CT16S_LS01_240X320_B28B_V2000_IPS_V05_10222025.pac` (Stock y respaldos en `scratch/fw_b28b/` y backup originales **no fueron modificados**).

---

## 1. Estado actual y artefactos generados (`v2000_fox_s30/out/`)

El firmware ya compila limpio sin advertencias (`-Wall -Wextra -Werror`), reempaqueta sin errores y pasa toda la suite automatizada ARM/Unicorn (`TEST 0` a `TEST 5`) además de la inspección visual de los 14 renders PNG generados.

| Artefacto | Tamaño | Detalles / Verificación | SHA-256 |
| :--- | :---: | :--- | :--- |
| `out/CT16S_V2000_B28B_FOX_S30.pac` | `45,737,378 B` | `wCRC1=0x772f`, `wCRC2=0xc565`; 25 particiones restantes idénticas al Stock V05 | `9dac2ddbb78476d1b024e512bd1d70b24212e8c34307b7cf7b49d77d246f1632` |
| `out/EXEC_USER_IMAGE.bin` | `13,827,072 B` | Payload C `.text = 48,120 B` (`0x0000bbf8` / máx. `262,144 B`), `.data = 0 B`, `.bss = 0 B` | `55c06b2a748ef9a87f359d0d323c90ec9c2e345c68dd0b3eafbd8ff66b1b14e0` |
| `out/mmi_res_240X320.bin` | `11,598,348 B` | Tamaño exacto invariante respecto al Stock V05 | `fa0c8b404a5d808b4dde6dafacafb6bf5473590708a8f3bee10d720ed55ec349` |
| `out/sms_v2.elf` / `sms_v2_payload.bin` | `62,268 B` / `48,120 B` | `_Static_assert(sizeof(SmsV2Runtime) < 64000u)` válido (`max_alloc = 800 B` en boot) | — |

**Uso de capacidad dentro de `mmi_res_240X320.bin`:**
- `mod[1] sec[0]` (en log de build impreso como `mod[0] sec[0]`, índice 1-based `1` en `tres0001`): `280,200 / 547,452 B` (`267,252 B` libres tras compactar las animaciones `SGIF` a GIF89a 16 colores).
- `mod[6] sec[0]`: `5,444 / 5,916 B`.
- `mod[24] sec[0]` (Calendario): `10,756 / 10,920 B` (**`164 B` libres — margen ajustado, no engordar sin verificar**).
- `mod[42]` (4 fondos de pantalla): `66,224 / 96,168 B` (`29,944 B` libres).
- Boot Logo (`@0xB08234`, tabla `@0x120`): `6,120 / 11,694 B`.

---

## 2. Correcciones visuales y de recursos (`nokia_theme_res.py` y `build_v2000_sms_v2.py`)

Partiendo del análisis binario de Stock (`EXEC_USER_IMAGE.bin` y `mmi_res_240X320.bin`) y de las pruebas en teléfono real (videos + audio del tester), se corrigieron todos los defectos visuales detectados:

1. **Menú Principal `mod[1] slot[217]` (anillo de foco transparente):**
   - MOCOR dibuja `slot[217]` **encima** del ícono enfocado (`make_mainmenu_select_ring` tenía relleno sólido opaco que tapaba todo el ícono debajo). Se rehizo con `fill=None` y centro `alpha == 0`.
2. **Viñetas numéricas Stock `1..20` (`mod[1] slots[225..244]`):**
   - En `EXEC_USER_IMAGE.bin` (`0x8840b3e4`), `0x400000e2..0x400000f5` (`slots[225..244]`) son los números de lista `1..20`. Reemplazarlos por checkboxes/radios contaminaba **Ajustes**, **Registros**, **Multimedia** y **Herramientas** con `(●)`/`[✓]`.
   - Se eliminó ese loop y quedaron **100% byte-idénticos al Stock V05**. Los checkboxes/radios reales están únicamente en `slots[156..161]`.
3. **Paleta de tema `mod[0] sec[6]` (`@0x3411d8`, stride `8 B`, mapeo `cid -> col[slot]` en `0x8813020c`):**
   - Corregidos `col[19..22, 25..27, 32..36, 42..46, 48]`:
     - `col[32..36]` ya no valen `0x0040` (negro) -> elimina pestañas/textos negros invisibles en **Registro de llamadas** y **Calendario** (`cid=31 @ 0x883751e4` lee `col[32]`).
     - `col[43]` ya no vale `0xFDC4` (naranja Stock `#F8B820`) -> elimina el borde naranja en `[Q Buscar]` de Contactos (`cid=42`).
     - `col[48]` vale `C_MUTED` (`0xB5FA`) en vez de `0x0000` (negro llamado por `cid=47 @ 0x88365244` / `0x885d1990`).
4. **Calendario `mod[24]` (`slots[4, 10, 11, 12..15]`):**
   - Pasado a tema oscuro + foco azul IPS respetando el formato real de Stock: `sabm` RGBA `01010000` (`[10, 12..15]`) y `ABMR` (`[4, 11]`).
5. **Barras `ABMP`, popups y sprites finos (`nokia_theme_res.py`):**
   - Corregido `encode_sabm_solid_1xh` a Big-Endian `>H` en las palabras de máscara `ABMP` (`0xFFFF`, `0` píxeles transparentes en barras `slot[30]`, `slot[33]`, `slot[345]`).
   - Limpiados `mod[1][35, 36, 41]` sin restos naranja Stock; `make_popwin_card_wh` limpio.
   - Restaurados thumbs `4x9`, separador `:` `20x53` y `sflag=8` en `slot[385]`.
6. **Calibración IPS en parches de código `N3/N4/N5` (`build_v2000_sms_v2.py`):**
   - Foco de lista (`0x8806F18C`): `0x141F` (`#1080F8`).
   - Divisor de lista (`0x8806F1A4`): `0x428D` (`#40526C`).
   - Fondo oscuro de Lista / Label / Edit (`0x8806F1CA`, `0x88052CF4`, `0x88302092`): `0x0883` (`#0C1018` obsidiana IPS).

---

## 3. Branding UNIWA + FOX (cero referencias Nokia)

- Eliminados todos los textos `"NOKIA"` y `"Born for love"` de recursos gráficos y UI.
- **Boot Logo (`@0xB08234`):** bitmap RLE16 (`BMP 0x1003`) de `240x320` con emblema geométrico **FOX** en azul/cian + tipografía **UNIWA** / **FOX** sobre fondo oscuro.
- **Animaciones `SGIF` (`mod[1] slots[389..391]`):** 3 animaciones GIF89a de 16 colores en `240x320` envueltas en contenedor `SGIF` con cabecera `>HHHH = (1, 320, 240, 0)` y metadata `w=320, h=240` igual que los slots Stock V05.

---

## 4. Mejoras en SMS V2 (`include/` y `src/`, ABI Sección 12 intacta)

Se preservó íntegra toda la ABI endurecida de Sección 12 (`IGUICTRL_GetCtrlHandle`, `GUIEDIT_INIT_DATA_T == 28 B` con `type=1`, `WIN_SMSV2_* = 0x003E0001..0x003E0006`, `return 0u;` no recursivo en default, `EDIT_ClearAllStr`, `SetActiveCtrl` / `SetCtrlDisableActive`, barra de estado nativa `y=0..17` y runtime `< 64 KB`). Sobre esa base se sumaron:

- **`include/v2000_sdk.h` y `include/sms_v2.h`:**
  - Agregados `sdk_MMISMS_SaveNumToPB` (`0x88389411u`, recibe `MMISMS_STATE_T *st` con `flag & 0xE00 == 0` y `const char *ascii_num`) y `sdk_UpdateSmsIcon(uint32 flag)` (`0x885e9041u`).
  - Agregados `preview[28]`, `cmp_sent_or_discarded`, `pb_pick_mode` y prototipos nuevos sin superar el límite de `64,000 B`.
- **`src/sms_v2_ui_common.c`:** UTF-8 completo con `sms_v2_utf8_to_wstr` conectado a `sms_v2_draw_ascii`.
- **`src/sms_v2_main.c`:** cálculo RTC efectivo en `find_newest_unread`, apertura directa al tocar `"Leer"`, y escaneo fallback box-1 ME con RTC en `sms_v2_hook_sms_ind`.
- **`src/sms_v2_store.c`:**
  - Normalización argentina `15 -> 11` (`011 15`, `11 15`, `15...`, `+54 9 11`) en `sms_v2_normalize_number`.
  - `sms_v2_is_alnum_sender` (protege llamada con tecla Verde y guardado en agenda frente a remitentes alfanuméricos como bancos/empresas).
  - `sms_v2_format_contact_snippet` para formatear `"Nombre: Número"` (o solo número si no está en agenda).
  - Borrado consistente con `STATE_SET_MO_MT(flag, 0u)` y validación de `MO_MT`; previews TPDU de 26 caracteres aplanando `\r`/`\n`; búsqueda `wstr_contains_ci` con `fold_search_char` (insensible a tildes y diacríticos); `sdk_UpdateSmsIcon(0u)`; fallback `SIM_PREF_SAME_ORIG` sobre `rt->msgs` y endurecimiento en `on_send_cnf` / `on_status_report`.
- **`src/sms_v2_ui_list.c`:** letra `ñ` disponible en tecla `6` en búsqueda multi-tap (`search_keypad_wchar`), bloqueo alfanumérico en tecla Verde, diálogo español limpio (`¿Borrar conversaciones?`).
- **`src/sms_v2_ui_thread.c`:**
  - **Insertar contacto como texto** desde Opciones del Hilo (`sdk_OpenPBPicker` -> `sms_v2_pb_callback` -> `MSG_SMSV2_PB_PICKED`), recálculo `thread_recalc_total_h` antes de `scroll_to_focused_msg`, refresco de nombre de contacto + reactivación del editor en `MSG_GET_FOCUS`, `MSG_KEYREPEAT_CANCEL`, `MSG_KEYLONG_CANCEL` no destructivo sobre el borrador de respuesta, bloqueo alfanumérico en tecla Verde y reset `rt->pb_pick_mode = 0u` en `sms_v2_open_thread`.
- **`src/sms_v2_ui_compose.c`:**
  - Textos, plantillas, emoticonos, opciones y diálogos en español UTF-8 (`¿Dónde estás?`, `¡Muchas gracias!`, `Llámame cuando puedas.`, `Guiño`, `Corazón`).
  - Hex escapes separados (`"\xC2\xBF" "D..."`) para evitar error `-Werror` de secuencia hexadecimal larga en GCC 14.
  - **"Insertar contacto"** (`pb_pick_mode=1u` + `sms_v2_pb_callback` exportado) y **"Guardar contacto"** (envía `dummy` zeroed `MMISMS_STATE_T` a `sdk_MMISMS_SaveNumToPB`, con alerta en remitentes alfanuméricos).
  - Reset `rt->pb_pick_mode = 0u` en `sms_v2_open_compose`, llaves normalizadas en borradores, auto-borrador en `MSG_CLOSE_WINDOW` vía `cmp_sent_or_discarded`, `MSG_KEYLONG_CANCEL` no destructivo en cuerpo de mensaje (sí limpia `Para:`), `MSG_KEYREPEAT_CANCEL`, bloqueo alfanumérico en tecla Verde, y **Ajustes SMS** depurado a **5 filas reales** (`SIM de envío`, `Tamaño fuente`, `Caracteres`, `Auto-borrador`, `Ajustes red/SMSC`).

---

## 5. Toolchain, build portable y suite de verificación

- **`build_v2000_sms_v2.py`:**
  - Rutas portables derivadas de `Path(__file__).resolve().parent` (`scratch/arm-gcc/bin`, `scratch/fw_b28b`, PAC Stock V05 en raíz del workspace).
  - Usa `_short_win_path` (`kernel32.GetShortPathNameW`) en Windows para pasar rutas ASCII 8.3 a `arm-none-eabi-gcc.exe`; sin esto, `collect2.exe` falla con `cannot find 'ld'` cuando la carpeta contenedora tiene caracteres no ASCII (ej. hebreo).
- **`verify_emulation_v2.py`:**
  - Rutas portables + fallback puro Python de tabla de símbolos ELF32 (`.symtab`/`.strtab`) si `arm-none-eabi-nm.exe` falla por reubicación de DLL en sandbox Windows (`WinError 623`).
  - Simula `MMISMS_SaveNumToPB` (`0x88389410`), `OpenPBPicker`, `MMIPB_ExtractToDest`, `UpdateSmsIcon` (exige `r0 == 0`), decodifica `sabm` RGBA y máscara `ABMP` Big-Endian, y verifica `slot[217]`, `slots[225..244]`, `COLOR_PATCHES`, `mod[24]`, Boot Logo `@0xB08234`, `SGIF` `slots[389..391]` y todos los flujos de `TEST 0`–`TEST 5`.
  - Resultado de la última ejecución tras la última edición: **código de salida `0`**, `lcd_flushes=120`, `max_alloc=800 B`, `0` llamadas a APIs prohibidas, `0` escrituras en barra de estado `y < 18`.
  - Vistas previas inspeccionadas en `v2000_fox_s30/out/`: `preview_uniwa_fox_theme.png` (y `preview_nokia_theme_live.png`), `preview_01_list.png`, `preview_01b_empty_nokia.png`, `preview_01c_search_multitap.png`, `preview_02_thread.png`, `preview_02b_thread_msgfocus.png`, `preview_03_compose.png`, `preview_04_options.png`, `preview_04b_templates.png`, `preview_04c_emoticons.png`, `preview_05_settings.png`, `preview_06_dialog_sim.png`, `preview_07_dialog_retry.png`, `preview_08_dialog_mem.png`.

**Comandos para recompilar y verificar:**
```powershell
cd v2000_fox_s30
python build_v2000_sms_v2.py
python verify_emulation_v2.py
```

---

## 6. Invariantes críticos que NO se deben romper

- **Parches preservados en `EXEC_USER_IMAGE.bin`:** `K1`–`K8`, VoLTE Argentina `V1`–`V4`, `B1`–`B3`, `F1`, `L1`, `T1`, `T3`, `I1`–`I4`, `N1`–`N5`. **NO aplicar** firewall PDP `V5`/`V6` en `0x88B093FE` (destruye VoLTE IMS).
- **APIs prohibidas en SMS V2:** no llamar `MMK_DispatchToFocusWin` (`0x8835a992`, recursión), `MMIPUB_AlertWinMsg` como default proc (`0x88b337ba`), `0x88064d20`, `MMK_GetFirstAppletHandle` como timer (`0x885fa0b2`), `0x883893be`, `GUIAPICTRL_GetVisible` como `SetBothRect` (`0x887e5c26`), `SFS_CreateFile` al arranque/open (`0x88351cf2`), `0x88b294b0`, `0x88b31c02`, `0x885eb618`, `0x8833416a`, `0x88b3c686`.
- **Contratos de memoria y recursos:** `.data == 0`, `.bss == 0`, `sizeof(SmsV2Runtime) < 64000 B`, tamaño exacto de `mmi_res_240X320.bin == 11,598,348 B`, conservar `slots[225..244]` intactos y mantener transparencia central en `slot[217]`.

---

## 7. Pendiente en hardware real y próximos pasos para continuar

Todo lo anterior está validado en compilación, auditoría binaria y emulación Unicorn, pero **el equipo físico todavía debe validar lo siguiente `[PENDIENTE EN HARDWARE REAL]`**:
1. **Flashear `out/CT16S_V2000_B28B_FOX_S30.pac`** con ResearchDownload / UpgradeDownload en un UNIWA V2000 real.
2. **Validación visual en pantalla IPS real:**
   - Arranque con Boot Logo `UNIWA + FOX` y animación `SGIF` (`slots[389..391]`).
   - Menú Principal (ícono visible dentro del foco `slot[217]`), Ajustes/Registros/Multimedia/Herramientas (números `1..20` intactos), Registro de llamadas (pestañas legibles), Calendario oscuro y barra de búsqueda de Contactos (sin borde naranja).
3. **Validación funcional de SMS V2 con teclado físico y SIM real:**
   - Entrar/salir repetidamente de Hilos, Nuevo mensaje, Borradores y Opciones sin reinicios (`KEY_RED`, `KEY_CANCEL` corto vs largo).
   - Probar **"Insertar contacto"** y **"Guardar contacto"** contra la agenda nativa real (`OpenPBPicker` / `MMIPB_ExtractToDest` / `MMISMS_SaveNumToPB`).
   - Probar envío y recepción en **SIM 1 / SIM 2**, almacenamiento **ME 1500**, registro **VoLTE + llamadas + SMS sobre IMS** con operadora argentina real.
