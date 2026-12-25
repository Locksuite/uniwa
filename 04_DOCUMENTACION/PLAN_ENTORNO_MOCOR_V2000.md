# Plan Maestro del Entorno `mocor-v2000` (UNIWA V2000 / MOCOR 20A)

> **Propósito de este documento**: Servir como plano vivo y manual completo para transformar el desarrollo sobre la ROM del **UNIWA V2000 (Unisoc UMS9117 / MOCOR 20A)** en un entorno predecible, rápido y seguro —casi tan cómodo como Android— donde incluso modelos medianos o rápidos puedan rediseñar, corregir o crear apps sin romper el sistema ni repetir ingeniería inversa.
>
> **Cómo usarlo entre sesiones**:
> - Para avanzar al siguiente bloque: `"Lee C:\V2000\04_DOCUMENTACION\PLAN_ENTORNO_MOCOR_V2000.md y sigue con la Fase <N>"`.
> - Para sumar conocimiento descubierto en otra tarea: `"Mira el proyecto mocor-v2000 en C:\V2000\.agents\skills\mocor-v2000 y agregale lo que aprendiste de MOCOR"`.

---

## 1. Visión: Por qué Entorno + Skill vence al Fine-Tuning

Entrenar (fine-tuning) un modelo para MOCOR es caro, queda obsoleto al salir modelos nuevos y no evita que la IA alucine direcciones hexadecimales dependientes de compilación. En Android, los modelos medianos rinden tan bien por **cuatro razones que sí podemos replicar aquí**:

1. **Conocimiento estructurado y bajo demanda (`Skill mocor-v2000`)**: en lugar de leer 600+ líneas de historia en cada consulta, la IA carga solo un `SKILL.md` corto, el catálogo máquina `mocor_abi_catalog.json` y la guía puntual del subsistema que va a tocar.
2. **Compilador estricto que atrapa errores en C (Mini-SDK tipado)**: envolver handles, IDs de ventana y punteros en tipos opacos impide que GCC compile bugs silenciosos como mezclar `IGUICTRL_T *` con `MMI_HANDLE_T`.
3. **Capa visual declarativa (`theme_nokia.json`) + `nokia_ui.h`**: separar estética (`mmi_res_240X320.bin`, colores, íconos, widgets) del ensamblador y offsets binarios.
4. **Validación estática (`check_v2000.py`) + Emulador MMI semi-nativo interactivo**: detectar recursiones infinitas, punteros nulos, stack overflows y fallos de contraste en PC en 2 segundos, con ventana gráfica en vivo y trazas de fallo exactas para la IA.

---

## 2. Enciclopedia Técnica Verificada de MOCOR 20A / UNIWA V2000 (Stock V05 B28B)

Todo lo listado en esta sección fue verificado por desensamblado Capstone / Unicorn / hex en `EXEC_USER_IMAGE.bin` y `mmi_res_240X320.bin` de Stock V05 (`CT16S_LS01_240X320_B28B_V2000_IPS_V05_10222025.pac`).

### 2.1 Hardware, Mapa de Memoria e Invariantes de Build
- **Equipo / SoC**: UNIWA V2000, Unisoc UMS9117 / T117 (ARM Cortex-A7 Thumb-2, 48 MiB RAM, 128 MiB NAND, VoLTE 4G, BT 5.0, sin Wi-Fi). Pantalla `240×320` RGB565.
- **Direcciones base**:
  - `EXEC_USER_IMAGE.bin`: `USER_BASE = 0x88000000` (longitud DHTB en `+0x30` igual a `len(img) - 0x200`).
  - `EXEC_KERNEL_IMAGE.bin`: `0x80a05e00`.
  - Inyección de código C custom (`custom.ld`): **`PAYLOAD_BASE = 0x88D24000`**, límite **`256 KB` (`262,144 B`)**.
- **Anclas RAM / NV**:
  - `0x81AD05A0` (`MMISMS_RAM_NV17`, `800 B`): `[0..749]` 1,500 nibbles de carpeta ME; `[752..755]` puntero heap `g_rt` en **`0x81AD0890`** (puesto a `0` en arranque en frío); `[756..799]` `SmsV2PersistNv` (`44 B`) en **`0x81AD0894`**.
  - `0x81ACE798` (`g_mmisms_order`): `+0xC4` recién llegados, `+0xC8` sin leer, `+0xCC` leídos, `+0xD0` enviados, `+0xD4` fallidos, `+0xD8` borradores (corregido el 2026-12-25 contra el código original).
  - Items NV: `NV_SMS_LOCK_ITEM_ID = 0x00070008` (`200 B`), `NV_SMS_PARAM_ITEM_ID = 0x00070011` (`800 B`), registros SMS ME `NV_SMS_BASE_ME_ID = 0xC380 + id` (`0xE8` = `232 B`, con sello `'RT'` `0x5254` en `+0xC8..+0xCF`).
- **Invariantes obligatorios del payload C**:
  - **`.data == 0` y `.bss == 0`**: el bootloader NO inicializa RAM estática en `0x88D24000`. Todo estado vive en heap (`sdk_SCI_ALLOCA`, `sizeof(SmsV2Runtime) < 64,000 B`) o NV.
  - **Convención ARM/Thumb**: veneers ARM32 (`0x8809xxxx` y `0x8835131c`) se llaman con dirección **par**; funciones Thumb de `EXEC_USER_IMAGE` llevan **`| 1`** al llamarlas.
  - **Pila compacta**: mantener frames máximos `<= 512 B` (evitar arrays grandes en stack).
  - **Barra de estado nativa (`18 px`, `y = 0..17`)**: mantener intacta (`UI_HDR_Y0 >= 18`, flushes `sdk_StoreUpdateRect` con `y >= 18`, nunca `WIN_TAG_HIDE_STATUS`).

### 2.2 Subsistemas MOCOR Verificados (MMK, GUIEDIT, GUISTR, MMISMS)
- **`MMK` (Ventanas y Controles)**:
  - **IDs de ventana seguros**: el módulo `0x0007` (`0x00070F13..16`) provoca lectura fuera de rango en `MMI_GetWinIdName` (`0x885FA9B6` / `0x8843A602`). Usar el módulo libre **`0x003E`**: `0x003E0001..0x003E0007` (SMS V2 y dictado) y `0x003E0100..0x003E0FFF` (futuras apps).
  - **Retorno por defecto en WinProc**: usar siempre `return 0u;`. Nunca invocar handlers de despacho global como default.
  - **`MMK_CreateControl` -> Handle real**: devuelve `IGUICTRL_T *`, **NO** `MMI_HANDLE_T`. Convertir obligatoriamente con `sdk_IGUICTRL_GetCtrlHandle(ctrl_ptr)` (`0x88b4d25du`) antes de llamar `EDIT_*`, `sdk_MMK_SetActiveCtrl`, `sdk_MMK_SetCtrlDisableActive` o `sdk_GUIAPICTRL_SetBothRect`.
  - **Foco en controles**: `sdk_MMK_SetCtrlDisableActive(h, 1u)` desactiva foco (`0xF033`); `0u` reactiva antes de `sdk_MMK_SetActiveCtrl(h, 1u)`.
- **`CTRLTEXTEDIT` y IME**:
  - `GUIEDIT_INIT_DATA_T` mide **`28 bytes`** (`0x1c`), con `type = GUIEDIT_TYPE_TEXT = 1u` (remapea GUID `0x3E8` -> `0x40B`). `type = 0` es inválido.
  - Fijar tinta visible sobre fondo oscuro con `sdk_EDIT_SetFont(h, &font_u32, &color565_u16)` (`0xFFFF`).
  - Limpiar texto con `sdk_EDIT_ClearAllStr(h)` (`0x880aa2cdu`); `sdk_EDIT_SetString(h, 0, 0)` es no-op en Stock V05.
  - Modo de entrada actual: `sdk_MMK_GetCtrlPtr(h)` -> offset **`+0x88`** (`im_ctrl_handle`) -> `sdk_IM_GetType(im_h)` (`0x88064d1bu`).
- **`GUISTR` / LCD**:
  - `GUISTR_STYLE_T` mide **`44 bytes` (`0x2c`)**: `+0x00` `uint32 font`, `+0x04` `uint16 font_color` (**RGB565**, no RGB888), `+0x08` `uint32 align` (`0=izq, 1=der, 2=centro`), `GUISTR_STATE_V05 = 0x19`.
  - Usar siempre `GUI_LCD_DEV_INFO dev = {0, 0};` con `sdk_GUI_FillRect`, `sdk_GUISTR_DrawTextInRect` (`0x885eb3dbu`) y `sdk_StoreUpdateRect` (`0x88ad21cdu`).
- **Mensajes y teclas exactas**:
  - `MSG_TIMER = 0xF020`, `MSG_OPEN_WINDOW = 0xF021`, `MSG_CLOSE_WINDOW = 0xF022`, `MSG_FULL_PAINT = 0xF025`, `MSG_CTL_PAINT = 0xF035`, `MSG_EDIT_UPDATE = 0xE030`, `MSG_EDIT_IMSYNC = 0xE093`, `MSG_NOTIFY_OK_ALT = 0xE000`.
  - `KEY_RED = 0x18`, `KEY_OK = 0x16`, `KEY_CANCEL = 0x17`, `KEY_WEB = 0x1B`, `KEY_STAR = 0x11`, `KEY_0 = 0x12`, `KEY_HASH = 0x13`. Bases: `KEYDOWN=0xFA00`, `KEYUP=0xFB00`, `KEYLONG=0xFC00`, `KEYPRESSUP=0xFD00`, `KEYREPEAT=0xFE00`.
- **`MMISMS` (`1,500` SMS)**:
  - `MMISMS_STATE_T` (`0x74` B): `preview_len` en `+0x3a`, `preview[14]` en `+0x3c`, `next_ptr` `+0x60`, `longsms_next` `+0x70`. Validar punteros con `((uint32)p >> 28) == 8u`.
  - Recorrer órdenes vía `sdk_GetBoxCount(box)` + `sdk_GetOrderByBox(box, idx)` (`box 1..4`); carga de SMS en SIM asíncrona con `sdk_SMS_ReadByOrder` -> `MSG_SMSV2_READ_DONE` (`0x0107`).

### 2.3 Las 12 Direcciones Prohibidas de Stock V05 (Bloqueadas Automáticamente)
> Desde el 2026-12-25 son 16: se sumaron `0x8832FC56`, `0x88BA6497`, `0x8802988C` y `0x88029264`, que figuraban como funciones y son cadenas de texto. La lista vigente es la de `mocor_abi_catalog.json`.

| Dirección | Nombre real / Motivo del fallo | Reemplazo seguro |
| :--- | :--- | :--- |
| `0x8835a992` | `MMK_DispatchWinMsg`: recursión infinita si se llama desde WinProc | `return 0u;` |
| `0x88b337ba` | `MMIPUB_AlertWinMsg`: corrompe ventanas no PubWin | `return 0u;` |
| `0x88064d20` | Mitad de `IM_GetType` (+6 B): salta prólogo y rompe pila | `sdk_IM_GetType` (`0x88064d1b`) |
| `0x885fa0b2` | `MMK_GetFirstAppletHandle`: no crea timers | `sdk_MMK_StartWinTimer` (`0x88b29c5d`) |
| `0x883893be` | Helper SMSC 1-byte ajeno (falso `ClearUnreadFlag`) | Flag + `sdk_MNSMS_UpdateSmsStatus` |
| `0x887e5c26` | `GUIAPICTRL_GetVisible`: firma incompatible con `SetBothRect` | `sdk_GUIAPICTRL_SetBothRect` (`0x887e5c41`) |
| `0x88351cf2` | `SFS_CreateFile`: cuelgue/watchdog en arranque o `MSG_OPEN_WINDOW` | `MMINV_Read/Write` o heap |
| `0x88b294b0` | `MMK_GetWinNodeByH`: riesgo de `SCI_ASSERT` | No usar `EnableWinKeyFirst` |
| `0x88b31c02` | `MMK_GetWinLcdDev`: riesgo de `SCI_ASSERT` | `GUI_LCD_DEV_INFO dev = {0, 0}` |
| `0x885eb618` | `GUISTR_DrawTextByOffset`: ABI incompatible | `sdk_GUISTR_DrawTextInRect` (`0x885eb3db`) |
| `0x8833416a` | `MMITHEME_UpdateRect`: evitar vs StoreUpdateRect | `sdk_StoreUpdateRect` (`0x88ad21cd`) |
| `0x88b3c686` | Crasher nativo Stock en alerta "Leer" | Hook `0x885C88E2` -> V2 |

### 2.4 Estructura de `mmi_res_240X320.bin` e Inventario Protegido
- **Tamaño invariante**: exactamente **`11,598,348` B** (reempacar `sec[0]` dentro de su capacidad original sin desplazar módulos `tres0001` `@ 0x140`).
- **Paleta global**: `mod[0] sec[6]` `@ 0x3411D8`, `55` entradas, stride `8 B` (`uint32` bajo RGB565).
- **Boot logo**: `@ 0xB08234`, máximo `0x2DAE` (`11,694 B`), formato `BMP 0x1003` (RLE16, `doff=0x42`).
- **Sprites**: `ABMR` (`0x316`, usar `n2=0` y `pal_cnt >= 2`), `sabm+ABMR` (`0x31A`), `sabm+ABMP 1xH`. No oscurecer cabeceras de Calendario `mod[24]` `[10, 12..15]` (texto negro).
- **Parches preservados obligatorios**: `K1`–`K8`, `V1`–`V4` (**NO `V5/V6` en `0x88B093FE`**), `B1`–`B3`, `F1` (`0x8801BD34`), `L1`, `T1`, `T3`, `I1`–`I4`, `N1`–`N5` y los `23` sitios de hook de SMS V2/fuente en `build_v2000_sms_v2.py`.

---

## 3. Plan Maestro en 4 Fases

### Fase 1 — Conocimiento Base, Skill Antigravity y Guardas Estáticas
**Objetivo**: Que ninguna IA vuelva a olvidar un contrato ABI de Stock V05 ni pueda compilar llamadas prohibidas, y tenga un flujo estandarizado para consultar o agregar hallazgos.
- **Entregables**:
  1. `C:\V2000\04_DOCUMENTACION\PLAN_ENTORNO_MOCOR_V2000.md` (este documento).
  2. `C:\V2000\AGENTS.md` (regla breve siempre activa en el workspace).
  3. Skill `C:\V2000\.agents\skills\mocor-v2000\`:
     - `SKILL.md` (árbol de decisión, reglas de oro y flujo de validación).
     - `references/mocor_abi_catalog.json` (catálogo máquina completo: APIs verificadas, 12 prohibidas, structs, mensajes/teclas, registro `WIN_ID`, slots `mmi_res`, parches protegidos).
     - `references/mocor_architecture.md`, `references/mmi_res_guide.md`, `references/ingest_knowledge.md`.
     - `scripts/check_v2000.py` (validador estático de catálogo, fuentes C, ELF `.data/.bss`/pila/literales, `mmi_res` y `NO V5/V6`).
     - `scripts/inspect_stock_api.py` (desensamblador Capstone cruzado con el catálogo).
     - `scripts/add_discovery.py` (herramienta CLI para sumar hallazgos sin corromper el JSON).
- **Criterio de aceptación**: `check_v2000.py`, `inspect_stock_api.py` y `add_discovery.py --dry-run` pasan con código `0`.

### Fase 2 — Mini-SDK Tipado Estricto y Tema Declarativo (`theme_nokia.json`)
**Objetivo**: Hacer que escribir código C y rediseñar temas sea tan seguro y declarativo como en Android, atrapando errores de tipos o contraste en 1 segundo.
- **Entregables**:
  1. **Tipos opacos en `include/v2000_sdk_strict.h` (o capa gradual en `v2000_sdk.h`)**: separar en tiempo de compilación `MmiWinId`, `MmiCtrlHandle`, `IguiCtrlPtr`, `Color565`, `Color888` para que mezclar punteros con handles o colores RGB888 con RGB565 falle en `arm-none-eabi-gcc -Werror`.
  2. **Tema declarativo `theme_nokia.json` + compilador de tema en `nokia_theme_res.py`**: extraer paleta, radios, colores de barras, íconos y fondos de pantalla a un JSON legible con nombres semánticos (ej. `"accent_primary": "#0075F6"`) consumido tanto por `nokia_theme_res.py` como por la generación de constantes `S30_*` en C (`sms_v2_theme_gen.h`).
  3. **Validador de contraste WCAG/RGB565 + Contact Sheet visual**: script que verifique contraste texto/fondo en todos los pares paleta/superficie de `mmi_res_240X320.bin` y genere una grilla única (`out/preview_theme_sheet.png`) con paleta, íconos 3×3, relojes, popups y listas para inspección rápida en 1 imagen.
  4. Actualizar `check_v2000.py` y `ARCHIVO_MAESTRO_V2000.md`.
- **Criterio de aceptación**: Build completo `-Werror`, `check_v2000.py`, `verify_emulation_v2.py` y chequeo automático de contraste pasan con código `0` sin regresiones visuales.

### Fase 3 — Emulador Semi-Nativo de MOCOR sobre Unicorn + Ventana Interactiva PC
**Objetivo**: Dejar de simular en Python las funciones de UI/ventanas más propensas a bugs y ejecutar código **real** de `EXEC_USER_IMAGE.bin` en Unicorn, con consola interactiva `240×320` en PC y reporte de fallos automático.
- **Entregables**:
  1. **Paquete `emulator/` (`mocor_emu.py`)** modularizado desde `verify_emulation_v2.py`:
     - Capa mínima de RTOS/hardware (`SCI_ALLOCA`/`FREE` con guardas de corrupción/use-after-free, `MMINV`, reloj RTC, buffer LCD `240×320` en memoria, dispatcher real de teclado y timers `0xF020`).
     - Ejecutar el máximo posible de lógica real de Stock (`GUISTR_Width`, `GUISTR_DrawTextInRect`, `MMK_*` / `GUIEDIT_*` según viabilidad de estado interno, `MMI_GetWinIdName` como prueba real anti-OOB) detectando cualquier acceso inválido, desbordamiento de pila (`sp`) o bucle infinito (límite de instrucciones por evento).
  2. **Interfaz interactiva en PC (`sim_gui.py`, Tkinter)**: ventana `240×320` (escalable ×2) con teclado mapeado (D-Pad flechas, Enter = Centro, F1/Q = LSK, F2/Esc = RSK, teclas `0..9`, `*`, `#`, `Backspace`), estado de SIM 1/2 y entrada rápida de SMS simulado entrante para probar en vivo antes de flashear.
  3. **Runner CLI para IA (`sim_run.py`)**: ejecuta macros de teclas/eventos headless, exporta secuencia de capturas PNG y genera stack-trace simbólico exacto si ocurre una excepción o violación ABI.
- **Criterio de aceptación**: Toda la suite `verify_emulation_v2.py` (`TEST 0..5`) corre sobre `mocor_emu`, `sim_run.py` ejecuta flujos completos List->Thread->Send->Compose sin fallos y `sim_gui.py` abre y responde teclas en Windows.

### Fase 4 — Librería Reutilizable de Widgets Nokia S30+ y Plantilla de Nuevas Apps
**Objetivo**: Que agregar una pantalla o app nativa completa (Calendario Hebreo, Notas, Calculadora, etc.) tome una fracción del esfuerzo actual sin duplicar código gráfico.
- **Entregables**:
  1. **Librería `nokia_ui.h` / `nokia_ui.c`** extraída limpiamente de `sms_v2_ui_common.c` (respetando límite total `< 256 KB` y `.data == 0`, `.bss == 0`):
     - `nokia_draw_header(...)`, `nokia_draw_softkeys(...)`, `nokia_draw_list_item(...)`, `nokia_draw_card(...)`, `nokia_draw_pill(...)`, `nokia_draw_dialog(...)`, `nokia_draw_progress(...)`, `nokia_edit_create(...)`.
  2. **Plantilla `new_app_template/` + generador**: crea esqueleto de app compatible con MOCOR (`WIN_ID` reservado en `0x003E0100+` vía `add_discovery.py window-id`, `.data/.bss == 0`, hook en `build_v2000_sms_v2.py`).
  3. Demo compilada y emulada en `mocor_emu` / `sim_run.py` sin alterar el flujo de Mensajes V2 ni incrementar el heap en reposo.
- **Criterio de aceptación**: SMS V2 + app plantilla compilan limpias con `-Werror`, pasan `check_v2000.py` y `verify_emulation_v2.py` con cero regresiones.

---

## 4. Protocolo de Crecimiento Continuo ("Agregá lo que aprendiste de MOCOR")

Cuando vos (o tu amigo) descubran cualquier dato nuevo de MOCOR (otra app Stock, Bluetooth, Agenda, Reloj Idle, otro struct o un crasher nuevo) y le digan a cualquier modelo:
> *"Mira el proyecto en `C:\V2000\.agents\skills\mocor-v2000` y agregale lo que aprendiste"*

El modelo deberá seguir exactamente los pasos de `C:\V2000\.agents\skills\mocor-v2000\references\ingest_knowledge.md`:
1. **Verificar en Stock (`EXEC_USER_IMAGE.bin`)** usando `inspect_stock_api.py 0x88XXXXXX` (nunca registrar suposiciones ni direcciones sin verificar si el modo es Thumb `| 1` o ARM32).
2. **Registrar en `mocor_abi_catalog.json`** mediante `add_discovery.py` (`api`, `forbidden`, `struct`, `window-id`, `res-slot` o `note`) para mantener consistencia, evitar colisiones y dejar entrada fechada en `discoveries_log`.
3. **Actualizar la guía correspondiente** (`references/mocor_architecture.md` o `references/mmi_res_guide.md`) con la regla práctica corta.
4. **Correr `check_v2000.py`** para garantizar que el catálogo y el repositorio siguen 100% válidos.

---

## 5. Estado Actual de Fases y Handoff

| Fase | Nombre | Estado | Notas |
| :--- | :--- | :--- | :--- |
| **Fase 1** | Skill `mocor-v2000` + Catálogo ABI + `check_v2000` / `inspect` / `add_discovery` | `COMPLETADA` | Verificada 2026-12-03 |
| **Fase 2** | Mini-SDK tipado estricto + `theme_nokia.json` + contraste | `COMPLETADA` | Verificada 2026-12-03 |
| **Fase 3** | Emulador semi-nativo `mocor_emu` + GUI Tkinter `sim_gui.py` | `COMPLETADA` | Verificada 2026-12-03 |
| **Fase 4** | Librería `nokia_ui.h` + plantilla de nuevas apps | `COMPLETADA` | Verificada 2026-12-03 |

### Verificación real de Fase 1 (2026-12-03)
- `check_v2000.py`: **PASS (`exit code 0`)** — `118 verified, 12 forbidden`, `10 C/H files checked`, ELF `.text=0xb2b4`, `.data=0`, `.bss=0`, `top stack=[(380, 'draw_thread_screen_ex.isra.0'), (256, 'sms_v2_stamp_record_rtc.part.0'), (256, 'sms_v2_get_effective_time')]`, payload `45,748 B <= 262,144 B`, `mmi_res_240X320.bin == 11,598,348 B`, `NO V5/V6 PDP firewall preserved at 0x88b093fe`.
- `inspect_stock_api.py 0x8835c025 --count 15`: **PASS (`exit code 0`)** — detectó `[VERIFIED] sdk_MMK_SetActiveCtrl`, desensambló Thumb-2 y resolvió `bl #0x88b27502 ; -> sdk_MMK_ConvIdToHandle`.
- `add_discovery.py api --addr 0x8835c024 ... --dry-run`: **PASS (`exit code 0`)** — validó detección de entrada existente sin mutar `mocor_abi_catalog.json`.

### Verificación real de Fase 2 (2026-12-03)
- `build_v2000_sms_v2.py`: **PASS (`exit code 0`)** — regeneró `include/sms_v2_theme_gen.h` desde `theme_nokia.json`, compiló `-O2 -Wall -Wextra -Werror` sin warnings, `.text = 0xae4c` (`44,620 B <= 262,144 B`), `.data = 0`, `.bss = 0`, `mmi_res_240X320.bin == 11,598,348 B`, PAC verificado (`wCRC1=0xd4d8`, `wCRC2=0x407f`).
- `verify_emulation_v2.py`: **PASS (`exit code 0`, `lcd_flushes=73`)** — `TEST 0..5` + auditoría WCAG/RGB565 + generación de `out/preview_theme_sheet.png`.
- `validate_theme.py`: **PASS (`exit code 0`)** — `62/62` pares (`27` tokens C UI + `35` pares reales `mmi_res`), `Min AA: 4.68:1`.
- `check_v2000.py`: **PASS (`exit code 0`)** — `118 verified, 12 forbidden`, `12 C/H files checked`, `5/5` pruebas negativas de tipos GCC `-Werror` rechazadas, `theme_nokia.json <-> sms_v2_theme_gen.h` en sync, `62/62` WCAG PASS, pila máx. `380 B <= 512 B`, `NO V5/V6` preservado y `out/preview_theme_sheet.png` inspeccionado visualmente.

### Verificación real de Fase 3 (2026-12-03)
- `build_v2000_sms_v2.py`: **PASS (`exit code 0`)** — `.text = 0xae4c` (`44,620 B <= 262,144 B`), `.data = 0`, `.bss = 0`, `mmi_res_240X320.bin == 11,598,348 B`, PAC verificado (`wCRC1=0xd4d8`, `wCRC2=0x407f`).
- `verify_emulation_v2.py`: **PASS (`exit code 0`, `lcd_flushes=2545`, `peak_stack=1392 B`)** — `TEST 0..5` sobre `emulator/mocor_emu.py` con ejecución nativa Stock verificada (`13/13` funciones > 0: `GUI_FillRect`, `GUISTR_Width`, `IGUICTRL_GetCtrlHandle`, `EDIT_GetString`, `IM_GetType`, `Tm2Second`, `Second2Tm`, `GetCurTimeSec`, `GetBoxCount`, `GetOrderByBox`, `GetAddrByOrder`, `MMI_GetWinIdName`, `NV_ReadSmsItem`), `GetCurTimeSec() == rtc_sec`, prueba real anti-OOB `MMI_GetWinIdName(0x00070F13) -> MocorMemoryFault` y `heap=OK`.
- `sim_run.py --scenario list_thread_send_compose --verify-detectors`: **PASS (`exit code 0`)** — `6/6` detectores de fallos (`oob_winid`, `forbidden_api`, `statusbar_write`, `stack_overflow`, `infinite_loop`, `uaf`) y escenario completo (`51` pasos, `9` PNGs en `out/sim_frames/`, `15` APIs Stock nativas, `peak_stack=1392 B`, `max_alloc=62,928 B`, `heap=OK`).
- `sim_gui.py --smoke-test`: **PASS (`exit code 0`)** — ventana Tkinter `240x320` escalada `2x` (`480x640`, `flushes=233`, `native_calls=397`) con teclado mapeado, estado SIM 1/2 e inyección de SMS entrante.
- `check_v2000.py`: **PASS (`exit code 0`)** — catálogo (`118` verificadas, `12` prohibidas), `12` archivos C/H, `5/5` pruebas negativas `-Werror`, `62/62` contraste WCAG/RGB565, ELF `.data=0, .bss=0`, `NO V5/V6` en `0x88b093fe` y suite completa de Fase 3 (`emulator/`, `sim_run.py`, `sim_gui.py`) verificada.

### Verificación real de Fase 4 (2026-12-03)
- **Entregables**: `include/nokia_ui.h` + `src/nokia_ui.c` desacoplados de `sms_v2.h`, migración de `sms_v2_ui_*.c`, wrappers `msdk_mmk_*_win_add_data` en `v2000_sdk_strict.h`, `new_app_template/` (`create_app.py`, `app_template.{h,c}.in`, `README.md`), `apps_registry.json` y app demo generada `apps/demo_s30/` (`WIN_DEMO_S30_MAIN = 0x003E0100`, `CTRL_DEMO_S30_EDIT = 0x003E0108`).
- `build_v2000_sms_v2.py`: **PASS (`exit code 0`)** — `.text = 0xc0b8` (`49,336 B <= 262,144 B`), `.data = 0`, `.bss = 0`, `mmi_res_240X320.bin == 11,598,348 B`, PAC verificado (`wCRC1=0xcc0d`, `wCRC2=0xe8df`).
- `verify_emulation_v2.py`: **PASS (`exit code 0`, `lcd_flushes=3139`, `peak_stack=1456 B`)** — `TEST 0..6` con `demo_s30` verificado (`preview_09_demo_app.png`, `preview_09b_demo_edit.png`, `preview_09c_demo_dialog.png`), `13/13` APIs nativas > 0, `0` fugas de heap al cerrar `MSG_CLOSE_WINDOW` y `0` incremento en `max_alloc` en reposo.
- `sim_run.py --scenario all --verify-detectors`: **PASS (`exit code 0`)** — `6/6` detectores + escenarios `smoke`, `demo_app` (`4` frames, `505` flushes, `peak_stack=944 B`) y `list_thread_send_compose` (`9` frames, `1222` flushes, `peak_stack=1456 B`, `max_alloc=62,928 B`).
- `sim_gui.py --smoke-test`: **PASS (`exit code 0`, `480x640`, `flushes=233`, `native_calls=397`)**.
- `validate_theme.py`: **PASS (`exit code 0`, `62/62` pares WCAG)**.
- `check_v2000.py`: **PASS (`exit code 0`)** — `16` archivos C/H (incluyendo `apps/demo_s30/*`), `8/8` pruebas negativas `-Werror`, `top stack=[(388, 'draw_thread_screen_ex.isra.0'), ...] <= 512 B`, `create_app.py --dry-run` y `apps_registry.json` verificados.

### Actualización de Catálogo tras Auditoría `mocor-native-suite` (2026-12-15)
- Tras auditar e ingestar `ASDFG0537701349/mocor-native-suite` (copia local en `99_NO_FLASHEAR_DESARROLLO/referencia_mocor_native_suite/`, reporte `herramientas_analisis/audit_mocor_native_suite_report.txt`), el catálogo `mocor_abi_catalog.json` creció de **`130` -> `152` APIs verificadas en Stock V05** (`GUILCD_*`, `GUISTR_*`, `MMIDEFAULT_*`, `GUIWIN_*`, `MMI_GetLabelTextByLang`, `SFS_*Internal`, `SFS_Find*`, `MMISMS_AutoSig*`), sumó **`2` structs** (`SFS_FIND_DATA_T`, `GUIMENU_GROUP_T`) y amplió `references/mocor_architecture.md` (Sección 8). `check_v2000.py` validado en **PASS (`exit code 0`)**.

### Actualización por la ROM V3 (2026-12-25)
- Catálogo: **177 APIs verificadas, 16 prohibidas y 8 structs**. Entraron las de micrófono, datos móviles y sockets, ejecutadas con el código original en Unicorn, y las de la lista de SMS.
- Pruebas nuevas, además de las de las 4 fases: simulador de Mensajes para PC (`host_sim/`), controles del ELF (`payload_gates.py`, `comprobar_arm.sh`), pruebas del dictado (`dictado/pruebas/`) y dos contra el código original del teléfono (`dictado/verificacion/`).
- El build acepta GCC o clang y exige el SHA-256 del Stock V05. La salida es `out/V2000_ROM_V3.pac`.
- Qué cambió y resultados: `ARCHIVO_MAESTRO_V2000.md`, sección 26.
