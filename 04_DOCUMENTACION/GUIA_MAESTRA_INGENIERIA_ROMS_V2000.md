# GUÍA MAESTRA DE INGENIERÍA DE ROMS — UNIWA V2000 (UMS9117 / MOCOR 20A)

> **Documento histórico**, del 11 y 15/12/2026. Compara las ROM de esa fecha; "nuestra ROM local" es la FOX_S30, no la V3. Desde entonces se encontró que V09 y las G3 llevan un módulo oculto que arma pedidos con el IMSI (Archivo Maestro, 26.1): sirven para estudiar, no como base. Lo vigente es la ROM V3: `ARCHIVO_MAESTRO_V2000.md`, sección 26.

> **Propósito**: Manual técnico exhaustivo derivado de la comparación binaria, desensamblado ARM/Thumb-2, extracción visual y emulación viva en Unicorn ARM Cortex-A7 de **12 firmwares `.pac`** del UNIWA V2000: 2 ROMs Stock del fabricante (**V05** y **V09**), 8 variantes comunitarias a través de 3 generaciones (**Gen 1**, **Gen 1 con parches**, **Gen 2**, **Gen 3**, en sabores *Full/Pública*, *Kosher/Sin SMS-Radio* y *Vaada*), y nuestras 2 ROMs locales ([CT16S_V2000_B28B_FOX_S30.pac](file:///c:/V2000/01_FLASHEAR_AQUI/CT16S_V2000_B28B_FOX_S30.pac) y [CT16S_V2000_B28B_FOX_S30_HEB_ZMANIM.pac](file:///c:/V2000/05_ROM_LISTA_PARA_FLASHEAR/CT16S_V2000_B28B_FOX_S30_HEB_ZMANIM.pac)).
>
> **Etiquetas de evidencia empleadas en todo este documento**:
> - `[VERIFICADO EN BINARIO]`: observado directamente mediante lectura de bytes, parsers estructurales o desensamblado Capstone sobre los binarios extraídos o código fuente/ELF local.
> - `[PROBADO EN EMULACIÓN]`: ejecutado sobre las instrucciones ARM/Thumb-2 reales en el emulador Unicorn (`ARM Cortex-A7` con shims Python verificados).
> - `[INFERIDO]`: deducción técnica razonada a partir de evidencias verificadas (siempre marcada explícitamente como tal).

---

## Tabla de Contenidos

1. [Inventario Forense de las 12 ROMs Analizadas](#1-inventario-forense-de-las-12-roms-analizadas)
2. [Cambios del Fabricante: Stock V05 -> Stock V09 y Traductor de APIs](#2-cambios-del-fabricante-stock-v05---stock-v09-y-traductor-de-apis)
3. [Evolución Comunitaria (Gen 1 -> Gen 2 -> Gen 3) e Interruptor Kosher/Vaada](#3-evolución-comunitaria-gen-1---gen-2---gen-3-e-interruptor-koshervaada)
4. [Arquitectura Maestra del Modder ("Cómo Modificar MOCOR 20A de Forma Fácil y Segura")](#4-arquitectura-maestra-del-modder-cómo-modificar-mocor-20a-de-forma-fácil-y-segura)
5. [Atlas Completo de Aplicaciones y Subsistemas del Modder](#5-atlas-completo-de-aplicaciones-y-subsistemas-del-modder)
6. [Post-Mortem Forense: Por Qué Fallaban / Se Apagaban Nuestras ROMs Locales vs el Modder](#6-post-mortem-forense-por-qué-fallaban--se-apagaban-nuestras-roms-locales-vs-el-modder)
7. [Recetario Práctico Paso a Paso ("Playbook" para Nuevos Mods)](#7-recetario-práctico-paso-a-paso-playbook-para-nuevos-mods)
8. [Pruebas Vivas de Assets Visuales y Emulación ARM Cortex-A7 (Unicorn)](#8-pruebas-vivas-de-assets-visuales-y-emulación-arm-cortex-a7-unicorn)
9. [Índice de Scripts Reproducibles, Logs y Previews](#9-índice-de-scripts-reproducibles-logs-y-previews)

---

## 1. Inventario Forense de las 12 ROMs Analizadas

Todos los paquetes `.pac` tienen estructura de `27` entradas (`nfiles=27`), cabecera PAC (`2124 B`) y descriptores de archivo (`2580 B`), validando ambos checksums del formato Unisoc (`wCRC1` sobre cabecera y `wCRC2` sobre la carga útil de particiones) `[VERIFICADO EN BINARIO]`. Véase el registro completo en [01_inventory.txt](file:///c:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/comparativa_roms_2026/logs/01_inventory.txt).

| Alias | Archivo Original | Base | Tamaño PAC (B) | wCRC1 / wCRC2 | `UserImg` (B) | `MMIRes` (B) | `NV` (B) | Notas clave |
|---|---|---|---|---|---:|---:|---:|---|
| `v05_stock` | `CT16S_LS01_240X320_B28B_V2000_IPS_V05_10222025.pac` | V05 | 45,686,882 | `0x3057` / `0x4715` | 13,776,576 | 11,598,348 | 717,624 | Stock fabricante (22-10-2025) |
| `v09_stock` | `CT16S_LS01_240X320_B28B_V2000_IPS_V09_05202026.pac` | V09 | 45,946,842 | `0x4d0d` / `0xd115` | 13,922,048 | 11,712,468 | 717,624 | Stock fabricante V09 (20-05-2026) |
| `g1_full` | `מלאה_92.pac` (Gen 1) | V09 | 52,170,332 | `0x5195` / `0xb0c9` | 16,773,120 | 15,084,878 | 717,632 | Pública con SMS + Radio + Java |
| `g1_zip1_fixes` | `92_מלאה_כל_התיקונים.pac` (`Uniwa_V2000_Firmware.zip`) | V09 | 52,170,332 | `0x5195` / `0xf330` | 16,773,120 | 15,084,878 | 717,632 | Parches MIME `.jad`/`.jar` + `boot.jar` |
| `g1_kosher` | `92_בלי_הודעות_ורדיו.pac` (Gen 1) | V09 | 52,170,332 | `0x5195` / `0x52ef` | 16,773,120 | 15,084,878 | 717,632 | Sin SMS ni radio FM |
| `g2_full` | `3_ציבורית_מלאה_בלי_בחירה.pac` (Gen 2) | V09 | 52,170,608 | `0x05fd` / `0x0d4e` | 16,773,120 | 15,084,878 | 717,632 | Actualiza `CM4CODE_AB` (`+276 B`) |
| `g2_kosher` | `4_ציבורית_בלי_סמס_ורדיו_כשרה_יותר.pac` (Gen 2) | V09 | 52,170,608 | `0x05fd` / `0xd4a6` | 16,773,120 | 15,084,878 | 717,632 | Sin SMS ni radio + `CM4CODE_AB` nuevo |
| `g2_vaada` | `5_ציבורית_ועדה.pac` (Gen 2) | V09 | 52,577,042 | `0xac00` / `0x546d` | 16,773,120 | 15,491,312 | 717,632 | **Idéntica SHA-256 `7f934a13...` a `g3_vaada`** |
| `g3_full` | `3_ציבורית_מלאה_בלי_בחירה.pac` (Gen 3) | V09 | 52,577,042 | `0xac00` / `0xe288` | 16,773,120 | 15,491,312 | 717,632 | **Versión más completa analizada a fondo** |
| `g3_kosher` | `4_ציבורית_בלי_סמס_ורדיו_כשרה_יותר.pac` (Gen 3) | V09 | 52,577,042 | `0xac00` / `0xa54b` | 16,773,120 | 15,491,312 | 717,632 | Versión estricta sobre base Gen 3 |
| `g3_vaada` | `5_ציבורית_ועדה.pac` (Gen 3) | V09 | 52,577,042 | `0xac00` / `0x546d` | 16,773,120 | 15,491,312 | 717,632 | Duplicado exacto de `g2_vaada` |
| `local_fox_s30` | [CT16S_V2000_B28B_FOX_S30.pac](file:///c:/V2000/01_FLASHEAR_AQUI/CT16S_V2000_B28B_FOX_S30.pac) | V05 | 45,737,378 | `0x772f` / `0xc565` | 13,827,072 | 11,598,348 | 717,624 | Nuestra ROM local base SMS V2 |
| `local_fox_zmanim` | [CT16S_V2000_B28B_FOX_S30_HEB_ZMANIM.pac](file:///c:/V2000/05_ROM_LISTA_PARA_FLASHEAR/CT16S_V2000_B28B_FOX_S30_HEB_ZMANIM.pac) | V05 | 45,774,338 | `0x998f` / `0xfd26` | 13,864,032 | 11,598,348 | 717,624 | Local + Menú Cal. Hebreo y Zmanim |

> **Hallazgo clave de inventario** `[VERIFICADO EN BINARIO]`: Las **8 ROMs comunitarias** están construidas parcheando **Stock V09** (sus particiones `FDL2`, `BOOT0`, `BOOT1` y `KernelImg` son byte-a-byte idénticas a `v09_stock`). De las 12 ROMs se extrajeron `37` blobs únicos de particiones sin repetición, y `g2_vaada` es un duplicado binario exacto (`SHA256 = 7f934a13e5eba7bd...`) de `g3_vaada`.

---

## 2. Cambios del Fabricante: Stock V05 -> Stock V09 y Traductor de APIs

Comparativa completa registrada en [02_v05_vs_v09.txt](file:///c:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/comparativa_roms_2026/logs/02_v05_vs_v09.txt), [02b_v05_vs_v09_details.txt](file:///c:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/comparativa_roms_2026/logs/02b_v05_vs_v09_details.txt) y [02_api_map_v05_v09.json](file:///c:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/comparativa_roms_2026/logs/02_api_map_v05_v09.json).

### 2.1 Diferencias partición por partición (V05 -> V09) `[VERIFICADO EN BINARIO]`

| Partición (`fid`) | V05 | V09 | Delta | Qué cambió realmente |
|---|---:|---:|---:|---|
| `FDL` | 22,880 B | 22,880 B | `0 B` | Idéntico bit a bit |
| `DeltaNV` | 56 B | 56 B | `0 B` | Idéntico bit a bit |
| `XML_CONFIG` | 16,086 B | 16,086 B | `0 B` | Idéntico bit a bit (`UMS9117.xml`) |
| DSPs GSM / LTE | — | — | `0 B` | Idénticos en V05 y V09 |
| `FDL2` | 66,096 B | 66,368 B | `+272 B` | `DHTB[0x30]`: `0x10030 -> 0x10140`. Soporte para chips NAND adicionales; tabla de particiones sin cambios (`USER_IMG = 16 MiB`, `MMI_RES = 24 MiB`) |
| `BOOT0` | 29,696 B | 29,984 B | `+288 B` | `DHTB[0x30]`: `0x7200 -> 0x7320` (misma actualización de tabla flash NAND) |
| `BOOT1` | 57,952 B | 58,224 B | `+272 B` | `DHTB[0x30]`: `0xe060 -> 0xe170` |
| `KernelImg` | 12,603,760 B | 12,603,296 B | `-464 B` | Fecha compilación `10-22-2025 15:38:13 -> 05-20-2026 12:02:19` (`V05 -> V09`). `mem_size` desplazado `+12 B` (`0x814ce994`); ambos marcan `0x03000000` (`48 MiB`) |
| `NV` | 717,624 B | 717,624 B | `0 B` | Solo cambian 4 B de timestamp inicial (`0x00..0x03`) + **1 byte en `0x021447` (`0x00 -> 0x07`)** dentro del ítem NV **`0x0195` (405)** longitud `112 B` en offset `+59` |
| `MMIRes` | 11,598,348 B | 11,712,468 B | `+114,120 B` | Se añaden módulos hasta **47** (`mod[47]` @ `0xb23f84`, `96 B`), `mod[1]` crece `+55,776 B`, tabla `lang` (`724 -> 748 B`) agrega `26:Norwegian` (31 idiomas), **MCC 722 (Argentina)** conserva 26 APNs desplazados a `0x349aa6..` |
| `UserImg` | 13,776,576 B | 13,922,048 B | `+145,472 B` | `DHTB[0x30]`: `0xd234c0 -> 0xd46d00`. Agrega `DTMF_TONE_Ext_Stop` y **`holosys_sprd.c` / `holoutil_sprd.c`, un módulo oculto que arma pedidos a internet con el identificador de la SIM** (sección 26.1 del Archivo Maestro), `1,849 -> 1,852` veneers ARM32 |

> [!IMPORTANT]
> **Regla crítica de emparejamiento al flashear**: **Nunca** mezclar `KernelImg` de V05 con `UserImg` de V09 (ni viceversa). Aunque los `1,772/1,849` veneers ARM32 (`0x8809xxxx -> 0x880a1xxx`) apuntan a kernel, las direcciones globales compartidas de RAM (`mem_size` +12 B, `MMISMS_ORDER_LIST` `0x81ACE798 -> 0x81acbb84`) se desplazan entre V05 y V09. Toda modificación que porte código entre V05 y V09 debe traducir direcciones usando `02_api_map_v05_v09.json`.

### 2.2 Tabla Maestra de Traducción de APIs V05 <-> V09 `[VERIFICADO EN BINARIO]`

De `mocor_abi_catalog.json` se mapearon **`117/130` APIs**, **`1,772/1,849` veneers ARM32**, y **`109/120` punteros más frecuentes del modder** (`02_v05_vs_v09.txt`). Además, en `05b_subsystems_details.txt` se decodificaron directamente las tablas de cadenas `.rodata` de Unisoc en V09 (`0x88402f52 + off` y `0x88403059 + off`) para obtener los nombres simbólicos exactos de **SFS**:

| Símbolo / Función | Stock V05 | Stock V09 | Método de verificación / Notas |
|---|---:|---:|---|
| `SCI_ALLOCA` | `0x8809e1fc` | `0x880a1b14` | Veneer ARM32 (`delta +14,616`) |
| `SCI_ALLOC` | `0x8809e42c` | `0x880a1d3c` | Veneer ARM32 (usado `x206` por el modder) |
| `SCI_FREE` | `0x8809e444` | `0x880a1d4c` | Veneer ARM32 (usado `x281` por el modder) |
| `SCI_MEMCPY` | `0x8809e48c` | `0x880a1d8c` | Veneer ARM32 |
| `SCI_MEMCLR` | `0x8809e45c` | `0x880a1d84` | Veneer ARM32 (`x28`) |
| `SCI_TraceLow` | `0x8809e464` | `0x880a1d5c` | Veneer ARM32 |
| `EFS_NvitemRead` | `0x8809e1b4` | `0x880a1abc` | Veneer ARM32 (usado `x81` en ítems `0xC3xx..0xC5xx`) |
| `EFS_NvitemWrite` | `0x8809de04` | `0x880a1ac4` | Veneer ARM32 (`x65`) |
| `TM_GetSysDate` | `0x8809e204` | `0x880a1b2c` | Veneer ARM32 (`SCI_DATE_T {mday, mon, year_u16, wday}`) |
| `TM_GetSysTime` | `0x8809e1c4` | `0x880a1b34` | Veneer ARM32 (`SCI_TIME_T {sec, min, hour}`) |
| `MMK_CreateWin` | `0x88b2745c` | `0x88364010` | Thumb (`+1` en puntero = `0x88364011`, usado `x99`) |
| `MMK_CloseWin` | `0x885fa242` | `0x8836674e` | Thumb (`x184`) |
| `MMK_IsOpenWin` | `0x88b280e6` | `0x88364c9a` | Thumb (`x103`) |
| `MMK_IsFocusWin` | `0x88b28682` | `0x88365236` | Thumb (`x22`) |
| `MMK_GetFocusWinHandle` | `0x88b28654` | `0x88365208` | Thumb (`x8`) |
| `MMK_GetWinAddDataPtr` | `0x88b28724` | `0x883652d8` | Thumb (`x107`) — **clave del patrón de estado del modder** |
| `MMK_SetAtvCtrl` | `0x8835c12c` | `0x880b9ebc` | Thumb (`x87`) |
| `MMK_GetCtrlHandleByWin` | `0x8835bec0` | `0x880b9c50` | Thumb (`x8`) |
| `MMK_SendMsg` | `0x8835a552` | `0x8835b432` | Thumb (`x39`) |
| `MMK_StopTimer` | `0x88b29c9a` | `0x88b4adf2` | Thumb (`x54`) |
| `GUISTR_DrawTextToLCDInRect` | `0x885eb3da` | `0x880b6e96` | Thumb (`x36`) |
| `GUISTR_GetStringWidth` | `0x885e9a80` | `0x880b553c` | Thumb (`x11`) |
| `GUI_GetStringWidth` | `0x8801bda6` | `0x88584108` | Thumb (`x12`) |
| `MMITHEME_StoreUpdateRect` | `0x88ad21cc` | `0x882ec080` | Thumb (`x37`) |
| `CTRLBASEEDIT_GetString` | `0x880aa19e` | `0x885d1e32` | Thumb (`x34`) |
| `CTRLBASEEDIT_SetString` | `0x880aa1da` | `0x885d1e6e` | Thumb (`x28`) |
| `CTRLBASEEDIT_ClearAllStr` | `0x880aa2cc` | `0x885d1f60` | Thumb (`x10`) |
| `MMINV_Read` / `MMINV_Write` | `0x885fac34` / `0x885fad18` | `0x88b50d98` / `0x88b50e7c` | Thumb |
| `MMIRES_GetText` | `0x885fab84` | `0x88b50ce8` | Thumb (`x106`) |
| `MMI_IsTFCardExist` | `0x88b366ee` | `0x88b5af3a` | Thumb (`x56`, verifica dispositivo `D:`/`E:`) |
| `GUILCD_GetInfo` | `0x880ad228` | `0x88b4bd2c` | Thumb (`x32`, devuelve `(w, h)` de LCD) |
| `LCD_GetMainLCDBuffer` | *(buscar en V05)* | `0x88578926` | Thumb (devuelve puntero al framebuffer RGB565 `240x320`) |
| `MMIPUB_OpenAlertWin` | `0x88b33a3c` | `0x88b47c5c` | Thumb (`x21`) |
| **`SFS_CreateFileInternal`** | `0x88351c12` | **`0x885d4402`** | Thumb (`x123`, firma `(wpath, mode, 0, 0)`, `0x31`=leer, `0x22`=crear+escribir) |
| **`SFS_CreateDirectory`** | `0x88351dc4` | **`0x885d45b4`** | Thumb (`x16`, verificado en `E:\Screenshots`) |
| **`SFS_DeleteFileInternal`** | `0x88351ea6` | **`0x885d4696`** | Thumb (`x45`, `.rodata 0x88402f52 + 0x99`) |
| **`SFS_CloseFile`** / `*Internal` | `0x8835262c` | **`0x885d4e1c`** | Thumb (`x141`, `.rodata 0x88403059 + 0xc`) |
| **`SFS_ReadFileInternal`** | `0x8835265e` | **`0x885d4e4e`** | Thumb (`x64`, `.rodata 0x88403059 + 0x22`; wrapper `SFS_ReadFile` en `0x885d4e9a`) |
| **`SFS_WriteFileInternal`** | `0x883526b6` | **`0x885d4ea6`** | Thumb (`x56`, `.rodata 0x88403059 + 0x37`; wrapper `SFS_WriteFile` en `0x885d4ef0`) |
| **`SFS_GetFileSizeInternal`** | `0x88352816` | **`0x885d5006`** | Thumb (`x30`, `.rodata 0x88403059 + 0xb1`) |
| **`SFS_FindClose`** | `0x88352b8e` | **`0x885d537e`** | Thumb (`x22`, `.rodata 0x8840315a + 0x11`) |

*(La lista completa de 117 APIs + 1,772 veneers está exportada en [02_api_map_v05_v09.json](file:///c:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/comparativa_roms_2026/logs/02_api_map_v05_v09.json)).*

---

## 3. Evolución Comunitaria (Gen 1 -> Gen 2 -> Gen 3) e Interruptor Kosher/Vaada

Registro completo en [03_evolution_variants.txt](file:///c:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/comparativa_roms_2026/logs/03_evolution_variants.txt).

### 3.1 Línea temporal de cambios entre generaciones `[VERIFICADO EN BINARIO]`

1. **Gen 1 (`מלאה_92.pac`) sobre Stock V09**:
   - Expande `UserImg` de `13,922,048 B` a **`16,773,120 B`** (`0xFFF000`, `DHTB[0x30] = 0xffee00`) y `MMIRes` a `15,084,878 B` (`+3,372,410 B`).
   - Agrega **Jelatine JVM** completo (`boot.jar` incrustado desde `0x88e68000+` con clases `javax/microedition/*` y `javax/bluetooth/*`).
   - Extiende la partición `NV` en `+8 B` al final (`0x0af330`): agrega el registro NV `0x124C`, longitud `1`, valor `0x00`.
2. **Gen 1 Con Parches (`92_מלאה_כל_התיקונים.pac` en `Uniwa_V2000_Firmware.zip`)**:
   - Aplica correcciones puntuales en `UserImg` en `0x88695520`/`0x88695530` (soporte MIME para `.jad`/`.jar`), `0x88e2cd00`, `0x88e50800` y actualiza clases dentro de `boot.jar`.
3. **Gen 2 (`3_...`, `4_...`, `5_...`)**:
   - **Actualiza el firmware del copiloto Bluetooth `CM4CODE_AB` (`PM_nemol_cm4_AB.bin`)** de `463,192 B` (`NemoL_CM4_W19.25.5`, 2020-08-25) a **`463,468 B`** (`MOCOR_TRUNK_17A_RLS1_W23.49.3`, 2023-12-06) `[VERIFICADO EN BINARIO]`.
   - La variante `5_ציבורית_ועדה.pac` (Vaada) expande `MMIRes` a **`15,491,312 B`** (`+3,778,844 B`) incorporando el sello de arranque certificado *"ועדת הרבנים מאושר לענייני תקשורת"*.
4. **Gen 3 (`3_...`, `4_...`, `5_...`)**:
   - Unifica toda la serie sobre `MMIRes = 15,491,312 B`, refina la suite completa de aplicaciones nuevas (SMS en hilo, Sidur/Tehilim/Chagim, Calendario Hebreo, Zmanim, Screenshot, Batería, Modo Noche, T9, Bloqueador, Horas/Gastos, Grabación selectiva) y unifica las restricciones por bitmask y compilación condicional.

### 3.2 Interruptor central Kosher/Vaada (`0x88e51248`) y override `C:\g8.dat` `[VERIFICADO EN BINARIO + PROBADO EN EMULACIÓN]`

El modder controló sus 3 distribuciones (*Full*, *Kosher*, *Vaada*) mediante una función de configuración central en `0x88e51248(uint32 *out_mask, uint32 *out_mode)` ubicada en el módulo `G8K1` (`0x88e51000`):

| Variante | Bitmask (`*r0`) | Modo (`*r1`) | Código ensamblado en `0x88e51248` | Zonas anuladas / modificadas en el binario |
|---|---:|---:|---|---|
| **`g3_full`** | `0x0000` | `1` | `movw r2, #0; str r2, [r0]; movs r2, #1; str r2, [r1]; movs r0, #1; bx lr` | Ninguna: SMS completo, Radio FM, Java, PBAP, T9, apps completas |
| **`g3_kosher`** | `0x2803` | `2` | `movw r2, #0x2803; str r2, [r0]; movs r2, #2; ...` | Borra en ceros módulos de Borradores SMS (`0x88e2d800`, `0x88e2e400`), hooks Java/Juegos (`0x88f41600`, `0x88f4f240`), PBAP (`0x88ea4050 -> movs r0, #8; bx lr`), y hooks SMS (`0x88f980da..`, `0x88f9aebc`, `0x88f9c3f8`) |
| **`g3_vaada`** | `0x6fff` | `3` | `movw r2, #0x6fff; str r2, [r0]; movs r2, #3; ...` | Mismas anulaciones que `g3_kosher` + hook en `0x88337622 -> 0x88f24400` que invoca `0x88e51020(0xe)` (restricción adicional tipo Vaada) |

Además, inmediatamente después en `0x88e51256..0x88e512c6` `[VERIFICADO EN BINARIO]`, existe un lector del archivo secreto **`C:\g8.dat`** (8 bytes) protegido por cabecera/cola mágica y checksum XOR:
- `buf[0] == 0xA5` y `buf[4] == 0x5A`
- `mask = u16(buf[2..3])`, `mode = buf[1]`
- Verificación: `buf[5] == (buf[1] ^ buf[2] ^ buf[3] ^ 0xA5)`
Esto permitía en desarrollo alternar dinámicamente la máscara de funciones desde FS o dejar compilada una constante fija (`movw r2, #...`) en la entrega pública.

---

## 4. Arquitectura Maestra del Modder ("Cómo Modificar MOCOR 20A de Forma Fácil y Segura")

Extraída de [04_tail_atlas.txt](file:///c:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/comparativa_roms_2026/logs/04_tail_atlas.txt), [04_inline_hooks.txt](file:///c:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/comparativa_roms_2026/logs/04_inline_hooks.txt), [04_ram_sfs_nv.txt](file:///c:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/comparativa_roms_2026/logs/04_ram_sfs_nv.txt), [04_mmi_res_deep.txt](file:///c:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/comparativa_roms_2026/logs/04_mmi_res_deep.txt), y verificada en `05_subsystems.txt` / `05b_subsystems_details.txt`.

### 4.1 Organización de la cola de `UserImg` (`0x88d46f00..0x88fff000`) `[VERIFICADO EN BINARIO]`

1. **Espacio físico libre hasta 16 MiB**: La tabla de particiones de `FDL2` asigna **`16 MiB`** a `USER_IMG` (`0x88000000..0x89000000`). Stock V09 solo ocupa hasta `0x88d46d00`. El modder extendió la imagen a **`16,773,120 B`** (`0xFFF000`, `DHTB[0x30] = 0xffee00`), disponiendo de **`2,851,072 B`** adicionales, de los cuales usó **`1,900,336 B`** divididos en **`226` bloques** alineados limpiamente (`04_tail_atlas.json`).
2. **Llamadas indirectas via Literal Pool + `BLX rN`**: El código inyectado en la cola de G3 hace **cero llamadas Thumb `BL` directas hacia Stock V09** (`BL` tiene rango `±16 MiB`, pero al compilar módulos desacoplados o punteros en tabla `.rodata`, usar `ldr r3, [pc, #off]; blx r3` mantiene el código independiente de la posición del hook y preserva el bit Thumb/ARM de cada API Stock, incluyendo los veneers ARM32 en `0x880a1xxx`).
3. **709 parches inline limpios en Stock V09** (`3,327 B` modificados en total):
   - `220` reemplazos `bl -> bl_to_tail` (interceptar llamadas puntuales conservando contexto).
   - `140` `b.w -> b_to_tail` (hooks de entrada/salida con trampolín `push {regs}; bl helper; pop {regs}; ldr pc, [pc, #0]` de regreso a la instrucción Stock siguiente).
   - `165` parches de 1–2 bytes de inmediatos/límites (p. ej. expandir CallLog de `100` a `255`).
   - `132` constantes/tamaños de buffer en pila (p. ej. `sub sp, #0x530 -> subw sp, #0xd70` en CallLog).
   - `45` punteros reemplazados (`PTR`) en tablas `WIN_TAB`, menús y callbacks (`v3_crld.c`, `mmisms`, etc.).

### 4.2 Gestión de Memoria Segura y el Hallazgo Estelar: Cargador Relocalizable `.data`/`.bss` (`0x7e000000`)

El modder utiliza **tres estrategias complementarias** para no romper nunca Stock `[VERIFICADO EN BINARIO]`:

1. **Estado dinámico por ventana (`SCI_ALLOC` + `MMK_CreateWin(win_tab, state)` + `MMK_GetWinAddDataPtr`)**:
   - Cada ventana custom al abrirse reserva su estructura en el heap RTOS con `SCI_ALLOC(size, tag, line)` (ej. Threaded SMS `0x88f8036c` reserva `0x3100 + 0x4bd8 + 0x614` bytes), **la pasa en `R1`** a `MMK_CreateWin(win_tab, state)`, la recupera en `WinProc` con `MMK_GetWinAddDataPtr(win_id)`, y **la libera en `MSG_CLOSE_WINDOW` (`0xF022`)** o inmediatamente si `MMK_CreateWin` devuelve `0` (haciendo fallback a Stock `0x88811aa4`).
   - En reposo: **`0 B` consumidos de heap Stock**.
2. **Cargador relocalizable de ELF en RAM falsa `0x7e000000` (descubierto en Sidur `0x88d50038..0x88d500b2` y usado en varios módulos)**:
   - Permite escribir aplicaciones en C **completamente normales con variables globales inicializadas (`.data`), arrays sin inicializar (`.bss`) y tablas de punteros a datos**, enlazando la sección `.data`/`.bss` en el linker script a una dirección virtual ficticia **`0x7e000000`**:
   - Al arrancar la app (`0x88d50038`):
     1. Calcula tamaño total `total_sz = __bss_end - 0x7e000000` (`0x9240 = 37,440 B`).
     2. Llama a `heap = SCI_ALLOC(total_sz, "tef", line)`. Si es `NULL`, retorna sin crashear.
     3. Copia `data_sz = __data_end - 0x7e000000` (`0x50c0 = 20,672 B`) desde Flash ROM (`0x88d67720`) a `heap`.
     4. Pone a cero `[heap + data_sz .. heap + total_sz)` (`.bss`).
     5. Recorre el rango de tabla de punteros `[0 .. 0x608]` (`0x7e000000..0x7e000608`): para toda palabra `val` tal que `0x7e000000 <= val < 0x7e009240`, suma `delta = heap - 0x7e000000` (`strlo`).
     6. Llama a `MMK_CreateWin(0x88d50020, heap)`. Al abrir múltiples o sucesivas sesiones, cada instancia tiene su propia copia aislada en heap y **el código en Flash mantiene `.data == 0` y `.bss == 0`**.
3. **Lectura controlada de variables globales Stock V09 (`492` referencias LDR/MOVWT a `163` direcciones RAM)** (`04_ram_sfs_nv.txt`):
   - A diferencia de inventar direcciones arbitrarias o secuestrar buffers NV de Stock, el modder lee estructuras nativas identificadas en V09 como `0x81acbb84` (`MMISMS_ORDER_LIST`, equivalente de `0x81ACE798` en V05), `0x81911d70` (estado de alarma/browser), `0x81716200` (`mmivcard.c`), `0x81918c4c` (`mmi_pubwin.c`/`mmk_timer.c`), `0x817dacf0` (`mmi_modu_main.c`) y `0x81917a44` (`mmi_filemgr.c`).

### 4.3 Registro Limpio de Window IDs y Control IDs `[VERIFICADO EN BINARIO]`

Mientras Stock V05/V09 satura el módulo **`0x003Exxxx`** (en V05 hay `72` valores únicos `0x003e0000..0x003e1b59`, incluyendo `0x003e1000`, `0x003e10b0`), el modder usa rangos separados o poco poblados y los combina con etiquetas estándar de `WIN_TAB`:
- Opcodes `WIN_TAB` verificados en `0x88f80030` y `0x88dafb00`:
  - `0x0000f001, winproc | 1` (`CREATE_WINDOW_WIN_FUNC`)
  - `0x0000f002, win_id` (`WIN_ID`)
  - `0x0000f021, title_text_id` / `0x0000f020, ...` (softkeys/título)
  - `0x0000f00a, height_or_style, ctrl_id` (`CREATE_EDIT_TEXT_CTRL`)
  - `0x0000f009, 0x00000001, ctrl_id` (ej. `0x00120145` en Battery %)
  - `0x0000f030` (`END_WIN`)
- Window IDs principales observados en G3 (`05b_subsystems_details.txt`):
  - **`0x00320001..0x00320022`**: SMS en hilo (Win0 lista/conversación, edit control `0x00320010`)
  - **`0x00300001`**: Sidur / Rezos
  - **`0x00370001`**: Personalización de Menú Principal
  - **`0x00120050`**: Porcentaje de Batería (`ctrl 0x00120145`)
  - **`0x003axxxx`, `0x0035xxxx`, `0x0031xxxx`, `0x003cxxxx`**: Resto de sub-ventanas custom; controles en **`0x000c0f01..0x000c0fb9`**.

### 4.4 Persistencia Dual: SFS (`D:\` y `E:\`) y 30+ Ítems NV Custom (`0xC361..0xC5AE`) `[VERIFICADO EN BINARIO]`

1. **Sistema de archivos SFS (`D:\` FATFS interno del teléfono, `E:\` tarjeta microSD)**:
   - El modder descubrió que **`C:\` no es para datos de usuario**, sino **`D:\`** (40+ rutas usadas en `04_ram_sfs_nv.txt`: `D:\smsx.dat`, `D:\smsx_dr.dat`, `D:\smsx_sch.dat`, `D:\smsx_dv.dat`, `D:\smsx_sec.dat`, `D:\smsx_un.dat`, `D:\smsx.cfg`, `D:\hours\hrs.dat`, `D:\expense\`, `D:\ccard\a.bin`, `D:\pbap_in.vcf`, `D:\tefilon.cfg`, etc.) y **`E:\`** (`E:\Screenshots\shot_%04d.bmp`, `E:\backup\*.bak`, `E:\vCard\`).
   - Verifica primero disponibilidad del volumen con `MMI_IsTFCardExist(dev)` (`0x88b5af3a` en V09).
   - Abre con `SFS_CreateFileInternal` (`0x885d4402`): **`r1 = 0x31`** para abrir existente en lectura (`SFS_MODE_OPEN_EXISTING | SFS_MODE_READ`), y **`r1 = 0x22`** para crear/sobrescribir en escritura (`SFS_MODE_CREATE_ALWAYS | SFS_MODE_WRITE`), pasando **exactamente 4 argumentos en `r0..r3` (`path_u16, mode, 0, 0`)**.
   - Valida cabecera mágica al leer de disco (ej. en `D:\smsx_sec.dat` @ `0x88ee7042`: exige `size > 15`, `u32[0] == 0x31425353` `"SSB1"`, `u32[1] <= 0x40`, `u32[2] <= 6`; si falla, limpia el buffer y reinicia el magic).

2. **Ítems NV Custom (`EFS_NvitemRead` / `EFS_NvitemWrite` y `MMINV_Read` / `MMINV_Write`)**:
   - En lugar de reutilizar/sobrescribir ítems NV de Stock como `NV17` o `NV8`, el modder usa rangos NV libres altos **`0xC361..0xC5AE`** (`50,017..50,606`), siempre **con cabecera mágica de 1–4 bytes** para distinguir NV virgen de NV ya inicializado `[VERIFICADO EN BINARIO]`:

| ID NV (Hex / Dec) | Tamaño | Firma / Magic verificada | Módulo / Función |
|---|---:|---|---|
| `0xC361` (50017) | var | — | Zmanim / Config preferencias (`MMINV_Read/Write`) |
| `0xC375` (50037) | 4 B | — | Estilos y orden del Menú Principal (`0x88fb8000`) |
| `0xC450` (50256) | 4 B | `u16 == 0x534e` | Marcador inteligente T9 / marcación (`0x88e59000`, `0x88f0d038`) |
| `0xC453` (50259) | 16 B | — | Bloqueo / Lista Blanca / PIN (`0x88fc1000`) |
| `0xC4A8` (50344) | 24 B | — | Utilidad CallLog / BT / Dialer (`0x88fd8000`) |
| `0xC4AA` (50346) | 208 B | — | Estado ampliado (`0x88d84af0`, `0x88fa5000`) |
| `0xC4B2` (50354) | 328 B | — | Ciudad/datos Zmanim (`0x88ef0000`) |
| `0xC4B3` (50355) | 64 B | — | Recordatorios Zmanim (`0x88ef0000`) |
| `0xC4B5` (50357) | 8 B | `b[0] == 0x42 ('B')` | Umbral limitador de carga de batería (`0x88d85118`) |
| `0xC4B6` (50358) | 4 B | — | Opciones de SMS secretos / notificaciones (`0x88f59000`) |
| `0xC4B7` (50359) | 4 B | `*ptr == 0x54395042` | Puntero/estado del limitador de carga (`0x88d850b4`) |
| `0xC4B9` (50361) | 1 B | — | Estado de activación de Modo Noche (`0x88f62000`) |
| `0xC4BB` (50363) | 8 B | — | Contadores / envío masivo SMS (`0x88f45000`) |
| `0xC4BF` (50367) | 1 B | — | Configuración UI (`0x88e47400`) |
| `0xC4D3`..`0xC4FE` | 1–8 B | `b[0] == 0x4e ('N')` (`0xC4FC`), `'B','T'` (`0xC4F1`) | Modo Noche (`0xC4FC`), BT `+XAPL` iPhone (`0xC4F1`), Audio/Volumen (`0xC4F8`), Red/Misc |
| `0xC548` / `0xC549` / `0xC54D` | 4 B | `b[0] == 0x48` (`0xC54D`) | Temas / colores UI (`0xC54D`), perfiles |
| `0xC556` / `0xC5AE` | 14 / 24 B | — | Alarma / Snooze personalizado (`0x88f40000`, `0x88f58000`, `0x88f7a400`) |
| **`0xC5A9`** (50601) | 4 B | `b[0..3] == {'S', 1, 0xA5, 0x5A}` | Activación y estado de Captura de Pantalla (`0x88e441b0`) |

### 4.5 Expansión de `mmi_res_240X320.bin` por *Append-and-Repoint* (`+3.78 MB`) `[VERIFICADO EN BINARIO]`

Mientras nuestras ROMs comprimían todo para mantener exactamente `11,598,348 B`, el modder aprovechó que **FDL2 asigna `24 MiB` (`0x1800000 B`)** a `MMI_RES` ([04_mmi_res_deep.txt](file:///c:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/comparativa_roms_2026/logs/04_mmi_res_deep.txt)):
1. Conserva los módulos Stock V09 (`0..0xb2b7d4`) en su sitio original (solo modificando colores, textos o punteros en cabecera de módulos).
2. **Anexa todos los nuevos recursos a partir de `0xb2b7d4` hasta `15,491,312 B` (`+3,778,844 B`)**:
   - En `0xb2b7d4` coloca el logo de arranque uncompressed **16-bpp `240x320`** (`153,666 B`, visible en [g3_boot_logo.png](file:///c:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/comparativa_roms_2026/previews/g3_boot_logo.png)), más el wallpaper oscuro teal `m1_s412` ([g3_mmires_m1_s412_240x320.png](file:///c:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/comparativa_roms_2026/previews/g3_mmires_m1_s412_240x320.png)), íconos `ABMR` en `0xe62d50+`, fuentes y traducciones.
3. **Repunta `doff = abs_off - mbase`**: Se verificaron **`1,015` punteros de cola** distribuidos dentro de `mod[1..25]` (incluyendo `24` slots en `sec[0]` y tablas `sec[1..N]`), logrando cero colisiones de offsets sin recomprimir todo el contenedor `tres0001`.

### 4.6 Fuente Nikud con PUA `0xE000..0xE271` en `spml_font.c` `[VERIFICADO EN BINARIO]`

En lugar de luchar contra el límite del motor de fuentes nativo para diacríticos Nikud/Cantilación hebreos, el modder implementó un hook elegante en **`0x88042652 -> 0x88d7553a`** (`spml_font.c`, más 4 llamadas relacionadas en `spml_image.c`/`spml_gc.c`/`spml_resolve_thai.c`/`spml_afhints.c`):
- `0x88d75546`: toma el código UTF-16 `r5`, suma `0xffff2000` (`uxtah r6, r1, r5`), y verifica **`r6 < 0x272` (`626` glifos)** — es decir, el bloque PUA **`0xE000..0xE271`** donde pre-compuso las combinaciones letra hebrea + Nikud.
- Si está en ese rango, llama al motor base tras ajustar parámetros, luego sobreescribe ancho (`[r4, #0xa]`), alto (`[r4, #0xc]`), avance (`[r4, #0xe]`) y puntero al glifo (`[r4, #0x14]`) desde la tabla de **`626` punteros en `0x88d78900`** (donde cada glifo en `0x88d77a00+` inicia con `w=20, h=20` y cabecera vectorial/bitmap SPML). Además, en `0x88dc0000` incluye la fuente personalizada con magic **`TFN1`** (`0x54464e31`).

---

## 5. Atlas Completo de Aplicaciones y Subsistemas del Modder

Mapa completo verificado en [04_tail_atlas.txt](file:///c:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/comparativa_roms_2026/logs/04_tail_atlas.txt), [05_subsystems.txt](file:///c:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/comparativa_roms_2026/logs/05_subsystems.txt) y [05b_subsystems_details.txt](file:///c:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/comparativa_roms_2026/logs/05b_subsystems_details.txt).

| Subsistema / App | Dirección Cola G3 | Hooks Stock V09 | Persistencia / Almacenamiento | Aspectos técnicos clave verificados |
|---|---|---|---|---|
| **SMS en Hilo (Motor + UI)** | `0x88f7f000..0x88f9f0d0` (`97.6 KB + 28.9 KB`) | `0x88339220 -> 0x88f80090`, `0x8830ac1a`, `0x885ae3e8`, `0x885ee3e8`, `0x88077e2c` | `D:\smsx.dat`, `D:\smsx_dv.dat`, `D:\smsx_dl.dat`, `D:\smsx_g9.dat`, `D:\smsx.cfg` (`NV 0xC4D5`) | WinID `0x00320001..03`, EditCtrl `0x00320010`, asigna `0x3100 + 0x4bd8 + 0x614` B en heap vía `SCI_ALLOC` con tag `"cal5"`, `WinProc 0x88f84b74`, fallback a `0x88811aa4` si falla heap |
| **Borradores / Programados / Secretos SMS** | `0x88e2d800`, `0x88ee7000`, `0x88f59800` | `0x880780ae`, `0x885b186a`, `0x885b190e` | `D:\smsx_dr.dat`, `D:\smsx_sch.dat/.tmp/.bak`, `D:\smsx_sec.dat` (`"SSB1"`), `D:\smsx_un.dat`, `NV 0xC4B6` | Borrado en `g3_kosher`/`g3_vaada`. Suma conteo de no leídos secretos al badge del sistema |
| **Control OTP / Gate Kosher** | `0x88e51000..0x88e52a00` | Hooks múltiples `G8K1` | `C:\g8.dat` (opcional), constante en `0x88e51248` | Permite filtrar/permitir mensajes o funciones según bitmask (`0x0000`, `0x2803`, `0x6fff`) |
| **Sidur / Tehilim / Chagim (c/ Nikud)** | `0x88d50000..0x88d67fff`, `0x88db8000..`, `0x88f48000` | Menú / Fuente `0x88d7553a` | `D:\prayer\*`, `D:\tefilon.cfg` | Usa **cargador relocalizable `0x7e000000`** (`0x88d50038`: `0x50c0 B .data`, `0x9240 B` total), fuente `TFN1` (`0x88dc0000`) y glifos PUA `0xE000..0xE271` |
| **Calendario Hebreo** | `0x88d46f00..0x88d48810` | `0x88339804`, `0x88339912`, hooks UI calendario | — | Verifica registro `CP15 TPIDRURO` (`mrc p15, #0, r0, c13, c0, #2`) vs `"MOD"`, calcula fechas exactas vía `0x88d46fdc` (verificado `2026-12-11 -> 5787 Tevet 1`) |
| **Zmanim + Tabla Mundial (incl. Argentina)** | `0x88ef0000..0x88ef3b00`, `0x88eed800+`, `0x88fac050..` | Hooks de menú/alarma | `NV 0xC361`, `0xC4B2` (328 B), `0xC4B3` (64 B) | Contiene lista en inglés y hebreo con países (`Argentina` @ `0x88eed9d1`/`0x88fac099`) y ciudades (`Buenos Aires` @ `0x88fac53a`, `בואנוס איירס, ארגנטינה` @ `0x88fae380`), recordatorios automáticos |
| **Captura de Pantalla BMP 24bpp** | `0x88e44000..0x88e44800` | `0x882d8194`, `0x882d83e6` (`mmk_kbd.c`) | `NV 0xC5A9` (`'S\x01\xa5\x5a'`), `E:\Screenshots\shot_NNNN.bmp` | Bloqueada en pantalla de bloqueo (`0x00300002`), búsqueda binaria hasta `10,000`, convierte framebuffer RGB565 en bloques de 16 filas (`11,520 B` heap) a BMP 24-bpp (`230,454 B`) |
| **Limitador de Carga de Batería + %** | `0x88d85000`, `0x88daf000` | Hooks barra/batería/carga | `NV 0xC4B7` (`0x54395042`), `NV 0xC4B5` (`'B'`), WinID `0x00120050` | Limita umbral de carga configurable y muestra porcentaje numérico en UI (`ctrl 0x00120145`) |
| **Modo Noche y Temas de Color** | `0x88d8d700`, `0x88f52800`, `0x88f62000`, `0x88f37400` | `0x880b7e4c`, `0x880b7ec8` (`guires_img.c`), `0x88b496b8` | `NV 0xC4B9` (1 B), `NV 0xC4FC` (`'N'`), `NV 0xC54D` (`'H'`) | Programable (`20:00-06:00`), intercepta `GUI_FillRect` y primitivas gráficas, temas: Turquesa, Negro, Blanco, Automático |
| **Menú Principal Configurable** | `0x88fb8000..0x88fb9190` | `0x88337a30`, `0x88b1d25a`, `0x88b99f98` | `NV 0xC375` (4 B) | Reordenamiento y modos visuales: Orden por defecto, Coverflow, Anillo, Pantalla completa (`WinID 0x00370001`) |
| **Marcador Inteligente T9** | `0x88e59000`, `0x88f0d038` | `0x88049fdc`, `0x88049eb8..0x8804ad7c` (`mmiidle_dial.c`) | `NV 0xC450` (`0x534e`) | Búsqueda T9 `"222333444..."` en nombres de contactos durante la marcación |
| **Bluetooth `+XAPL`, PBAP y Explorador** | `0x88f10d00`, `0x88ef4000`, `0x88f2c000` | `0x8801a7e4`, `0x8801c05c`, `0x882c96d0`, `0x882c9826` | `NV 0xC4F1` (`'B','T'`), `D:\pbap_in.vcf`, `D:\vCard\`, `E:\vCard\` | Reporte de batería BT estilo iPhone (`AT+XAPL`/`IPHONEACCEV`), sincronización PBAP y navegación OBEX |
| **Lista Blanca / Bloqueador Llamadas** | `0x88f34800`, `0x88fd0000` | `0x880c47ae`, `0x880c47f8`, `0x8837cbb6`, `0x885b2ca2` | `NV 0xC453`, `D:\callmgr\*` | Filtrado por lista blanca/negra y bloqueo de números privados/ocultos |
| **Grabación Selectiva de Llamadas** | `0x88fbf100` | Hooks de llamada | `ccard_rec\recsel.bin` / `.tmp` | Límite de hasta 30 números con reglas automáticas por contacto |
| **Expansión CallLog a 255 registros** | `0x88fd8000` + parches inline | `0x8833613c`, `0x880891f6..0x88337446` (`mmicl_wintab.c`) | `NV 0xC4A8` (24 B) | Parchea el buffer de estructura en `0x3398 -> 0x8618`, pila `sub sp, #0x530 -> #0xd70`, comparaciones `0x64 -> 0xff` (`255`) |
| **Respaldo y Restauración** | `0x88f54f20`, `0x88f55840`, `0x88f60020` | `0x882d7c88` (`mmimain.c`) | `E:\backup\*.bak`, `D:\ccard\a.bin`, `b.bin` | Auto-respaldo de contactos, multimedia y ajustes en SD |
| **Calculadora Expresiones / Horas / Gastos** | `0x88f1d000`, `0x88f12000`, `0x88eb7540` | `0x880d52a6`, `0x880d5480`, `0x880d606c` | `D:\hours\hrs.dat`, `D:\expense\`, `E:\expense\export\` | Evaluador de paréntesis hasta 15 dígitos, control de turnos entrada/salida y gestor de gastos exportable |
| **Editor y Zoom de Imágenes** | `0x88e33000`, `0x88f07000`, `0x88f0e000` | `0x88422a70` (`PTR`) | `D:\Edited`, `E:\Edited` | Texto, rectángulo, elipse, dibujo libre sobre imagen |
| **Contactos Multi-Número & Duplicados** | `0x88f3da50`, `0x88ffa080` | `0x8808ae16`, `0x8808ae3e`, `0x8835c062` | `.vcf` (`D:\vCard`, `E:\vCard`) | Escáner/fusión de duplicados y etiquetas Casa/Móvil/Fax |
| **Jelatine JVM** | `0x88e68000+` | Hooks menú/MIME `.jad`/`.jar` | — | Deshabilitado en `g3_kosher` y `g3_vaada` (`0x88f41600`, `0x88f4f240` anulados) |

---

## 6. Post-Mortem Forense: Por Qué Fallaban / Se Apagaban Nuestras ROMs Locales vs el Modder

Resultados completos en [06_postmortem.txt](file:///c:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/comparativa_roms_2026/logs/06_postmortem.txt) y [06b_audit_elf_and_bugs.txt](file:///c:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/comparativa_roms_2026/logs/06b_audit_elf_and_bugs.txt) tras auditar el binario `.elf` ([sms_v2.elf](file:///c:/V2000/99_NO_FLASHEAR_DESARROLLO/v2000_sms_v2/out/sms_v2.elf)) de `local_fox_zmanim` (`13,864,032 B`, `269` regiones inline, `.text = 85,072 B`) y los archivos fuente C.

### 6.1 Causas raíz verificadas de los reinicios/apagados en Mensajes y roturas de UI

1. **Causa Raíz #1 — Desbordamiento real de pila en `thread_win_proc` (`692 B > 512 B` límite) `[VERIFICADO EN ELF/BINARIO]`**:
   - Al analizar las `234` funciones de `sms_v2.elf` en `06b_audit_elf_and_bugs.txt`, **`thread_win_proc` (`0x88d2ae4c`, `2,878 B`) tiene un frame de `692 B` (`push=36 + sub sp, #656`)**, violando directamente la regla crítica de pila `<= 512 B` de ThreadX/MOCOR!
   - Peor aún: al procesar mensajes dentro de una conversación (`thread_win_proc` -> `draw_thread_screen_ex` `424 B` -> `nokia_draw_header` `296 B` -> `nokia_draw_ascii` `248 B`), la profundidad acumulada supera **`1,412 B..1,660 B`** solo en nuestro código, encima de la pila que ya traía el despachador nativo de `MMK`. En hardware físico con tarea MMI limitada, esto pisa la pila de la tarea o la guardia de ThreadX y **apaga/reinicia el teléfono al entrar o dibujar hilos**.
2. **Causa Raíz #2 — Secuestro e invasión de `NV17` (`0x81AD05A0..+800`) y 7 funciones internas de Stock `[VERIFICADO EN FUENTE/BINARIO]`**:
   - En [sms_v2_nv1500.c](file:///c:/V2000/99_NO_FLASHEAR_DESARROLLO/v2000_sms_v2/src/sms_v2_nv1500.c#L60-L89), para intentar escalar `NV17`/`NV8` a 1,500 SMS se reescribieron **7 puntos internos de Stock** (`0x88aae3a6`, `3f8`, `422`, `470`, `0x88b3d910`, `0x88b3e6f4`, `0x88b5b93e`, `0x88b5bd32`), y además se alojó el puntero `SmsV2Runtime*` en **`0x81AD0890` (`MMISMS_RAM_NV17_ADDR + 752 B`)** y la configuración persistente en `+756..799`, escribiendo bloques de `800 B` sobre `NV_SMS_PARAM_ITEM_ID`. Cualquier lectura/escritura asíncrona o rutina Stock no parcheada de SMS/NV17 corrupta ese puntero y provoca aborto de memoria / reinicio.
   - **Qué hizo el modder**: **Nunca** modificó el bitpacking binario de `NV17`/`NV8`. Dejó la base Stock SMS intacta y guardó su sistema en hilo + borradores + programados limpiamente en **`D:\smsx*.dat`** vía `SFS_CreateFileInternal`.
3. **Causa Raíz #3 — Abandono erróneo de SFS por usar `C:\` y firma equivocada `[VERIFICADO EN FUENTE/BINARIO]`**:
   - En `sms_v2_rtc_draft.c:191` se dejó escrito literalmente: `/* SFS calls disabled on hardware (C:\ is invalid / extra stack args in SFS_CreateFile reset phone) */`. Como vimos en `04_ram_sfs_nv.txt` y `05b_subsystems_details.txt` + Test B/C en Unicorn, el volumen interno grabable en V2000 es **`D:\`** (y microSD **`E:\`**), nunca `C:\`; y `SFS_CreateFileInternal` toma 4 argumentos limpios en `r0..r3` (`path, 0x31/0x22, 0, 0`). Al desactivar SFS, todo quedó colgado de un único megabloque `SmsV2Runtime` en heap anclado en `0x81AD0890`.
4. **Causa Raíz #4 — Ciclo de vida de ventana y hooks agresivos sin limpieza completa `[VERIFICADO EN BINARIO/FUENTE]`**:
   - `sms_v2_open_thread()` ([sms_v2_ui_thread.c](file:///c:/V2000/99_NO_FLASHEAR_DESARROLLO/v2000_sms_v2/src/sms_v2_ui_thread.c#L684-L689)) y las demás pantallas pasan `0u` como `add_data_ptr` a `MMK_CreateWin`, ignoran si `MMK_CreateWin` retorna `0` (sin fallback a Stock SMS), y nunca liberan la estructura principal `SmsV2Runtime` en `MSG_CLOSE_WINDOW`.
   - En `AlertRead` (`0x885c88e2`), el parche (`6 B`) sobreescribió `movs r0, #1; bl #0x8838b124` y saltó directo con `b #0x885c8932`, **saltándose el código Stock de `0x885c88e8..0x885c8931`** (cierre/limpieza del estado de alerta entrante).
   - En `EnterMainPre` (`0x8836f6d2`), `enter_main_stock_resume` usó `push {r4, lr}; bx 0x8836f6d7` sin preservar el contexto limpio ante errores tempranos.
5. **Causa Raíz #5 — Colisión potencial de Window IDs `0x003Exxxx` `[VERIFICADO EN BINARIO]`**:
   - Escaneando Stock V05 en `06_postmortem.txt` aparecen **`72` valores únicos `0x003Exxxx`** (`0x003e0000..0x003e1b59`, incluidos `0x003e1000`, `0x003e10b0`, `0x003e12a7`). El modder elige prefijos limpios sin uso como **`0x0032xxxx`** (SMS), **`0x0030xxxx`** (Sidur), **`0x0037xxxx`** (Menú).
6. **Causa Raíz #6 — Compresión forzada in-place en `MMIRes` vs *Append-and-Repoint* `[VERIFICADO EN BINARIO]`**:
   - Nuestras ROMs locales alteraron **`608,104 B` en `20,303` fragmentos** dentro de los `11,598,348 B` de V05 para no cambiar el tamaño de archivo ni recalcular punteros de cola. El modder demostró que **FDL2 soporta hasta `24 MiB` en `MMI_RES`**, por lo que basta añadir los assets nuevos al final de `mmi_res_240X320.bin` y actualizar `doff = abs_off - mbase` en el módulo correspondiente.

### 6.2 Tabla Comparativa Directa

| Dimensión | Nuestra ROM Local (`FOX_S30_HEB_ZMANIM`) | Modder (`G3_full`) |
|---|---|---|
| **Pila máx. por función** | **`692 B`** (`thread_win_proc`) — **Overflow RTOS** | Frames pequeños por handler + structs en heap (`SCI_ALLOC`) |
| **Estado de app** | Singleton global residente en **`0x81AD0890` (dentro de NV17)** | `SCI_ALLOC` al abrir -> `MMK_CreateWin(tab, state)` -> `SCI_FREE` al cerrar; o **cargador relocalizable `0x7e000000`** |
| **Almacenamiento SMS** | Hijack de `NV17`/`NV8` a 1,500 slots + 7 hooks internos | Stock NV intacto + archivos propios **`D:\smsx*.dat`** vía SFS |
| **Fallback ante fallo** | No verifica retorno de `MMK_CreateWin`; sin vuelta segura | Libera todos los buffers parciales y llama a `MMK_CreateWin(0x88811aa4, 0)` |
| **Window IDs** | `0x003E1001..0x003E1010` (módulo `0x003E` ya usado) | `0x00320001..` (SMS), `0x00300001` (Sidur), `0x00370001` (Menú) |
| **Recursos `MMIRes`** | `11,598,348 B` fijos (`20,303` parches in-place) | **`15,491,312 B`** (*append-and-repoint* `> 0xb2b7d4`) |
| **Configuración / Flags** | Bits comprimidos al final de `NV17` (bytes 756..799) | **Ítems NV dedicados `0xC361..0xC5AE`** con magic header de validación |

---

## 7. Recetario Práctico Paso a Paso ("Playbook" para Nuevos Mods)

Todas las reglas siguientes derivan directamente de los mecanismos verificados en G3 y resuelven los problemas previos del workspace:

### Receta 1 — Agregar una nueva App C segura (Patrón State Heap vs Patrón Relocalizable `0x7e000000`)

1. **Reglas de compilación innegociables**:
   - Compilar Thumb-2 Cortex-A7 (`-mcpu=cortex-a7 -mthumb -O2 -Wall -Wextra -Werror -ffunction-sections -fdata-sections`).
   - Verificar mediante script sobre el `.elf` generado que **`.data == 0`**, **`.bss == 0`** y **toda función tenga `stack_frame <= 256 B` (techo duro `512 B`)**. Prohibido declarar arrays grandes en pila (`wchar buf[256]`, structs >128 B): reservarlos en el struct de estado de la ventana o temporalmente con `SCI_ALLOC`/`SCI_FREE`.
   - Llamar todas las APIs Stock vía puntero en `.rodata` / `typedef (*Fn)(...)` (nunca `BL` directo fuera de rango, nunca funciones de `forbidden_apis`).
2. **Opción A (App ligera con estado en `SCI_ALLOC` — recomendada)**:
   - Asignar rango de `WIN_ID` y `CTRL_ID` libres (por ejemplo `0x00320100..` o módulo custom registrado, evitando `0x003E`).
   - En `app_open()`:
     ```c
     AppState *st = (AppState *)sdk_SCI_ALLOC(sizeof(AppState), "app", __LINE__);
     if (!st) return;
     sdk_SCI_MEMCLR(st, sizeof(AppState));
     if (!sdk_MMK_CreateWin(app_win_tab, st)) {
         sdk_SCI_FREE(st, "app", __LINE__);
     }
     ```
   - En `WinProc(win_id, msg_id, param)`:
     - Obtener `AppState *st = (AppState *)sdk_MMK_GetWinAddDataPtr(win_id); if (!st) return 0;`
     - En `MSG_CLOSE_WINDOW` (`0xF022`): detener timers, cerrar handles SFS, `sdk_SCI_FREE(st, "app", __LINE__)` y devolver `1` (`0` o `1` según convenga, sin tocar un `st` ya liberado).
     - En mensajes no manejados: devolver **`0` (`MMI_RESULT_FALSE`)**.
3. **Opción B (App compleja con globales/arrays normales — Patrón Sidur `0x7e000000`)**:
   - Colocar `.data` y `.bss` en una sección ELF con VMA `0x7e000000` y LMA en Flash tras `.rodata`, además de una tabla de punteros relocalizables `[__reloc_start .. __reloc_end]` (`0x7e000000..0x7e00xxxx`).
   - Usar el cargador compacto de ~35 instrucciones visto en `0x88d50038`: reservar `SCI_ALLOC(__bss_end - 0x7e000000)`, copiar `.data` desde Flash, limpiar `.bss`, sumar `heap - 0x7e000000` a cada palabra dentro del rango `[0x7e000000, __bss_end)`, y pasar `heap` a `MMK_CreateWin`.

### Receta 2 — Insertar Hooks Inline en Stock de Forma Segura

1. **Nunca cortar instrucciones de 32 bits ni saltar sobre lógica de limpieza**:
   - Verificar con Capstone el límite exacto de instrucciones de Stock en el punto del parche (`>= 4 B` para `BL` o `B.W`).
   - Preferir reemplazar llamadas `BL stock_func` existentes por `BL my_wrapper` cuando quieras envolver una llamada puntual (el wrapper recibe exactamente `r0..r3` + pila, ejecuta tu lógica, y llama al `stock_func` original si aplica).
   - Para enganchar la entrada de una función entera (`B.W my_entry`), tu trampolín de regreso debe:
     1. Preservar `r0..r3` (si decides caer al Stock) sin desalinear la pila ni dejar registros extra apilados.
     2. Ejecutar exactamente las instrucciones desplazadas (por ejemplo `push {r4..r6, lr}; ...`) y hacer `BX` al byte inmediatamente posterior al parche (`orig_addr + 4 | 1`).
2. **Inyectar en la cola ampliada de `UserImg`**:
   - Escribir desde **`0x88d46f00` en V09** (o `0x88d24000` en V05), extender `UserImg` hasta múltiplos de bloque alineados sin pasar de **`16,773,120 B` (`0xFFF000`)**, y actualizar **`DHTB[0x30]`** (`size_for_dhtb`) en el header de `EXEC_USER_IMAGE.bin` (respetando la longitud real de datos).

### Receta 3 — Guardar Archivos en `D:\` / `E:\` y Ajustes en NV Custom `0xC4xx`/`0xC5xx`

1. **SFS correcto (verificado en hardware G3 y Unicorn)**:
   - Usar siempre ruta UTF-16LE iniciada en **`L"D:\\..."`** (almacenamiento interno) o **`L"E:\\..."`** (tarjeta SD). Jamás usar `C:\`.
   - Antes de abrir en `E:\`, llamar `MMI_IsTFCardExist(2)` (o `0` según dispositivo) y crear subcarpetas con `SFS_CreateDirectory(u"E:\\MiCarpeta", 0)`.
   - Abrir con `SFS_CreateFileInternal`:
     - Lectura existente: `handle = SFS_CreateFileInternal(path_u16, 0x31, 0, 0)` (si `handle == 0`, no existe).
     - Crear / Sobreescribir: `handle = SFS_CreateFileInternal(path_u16, 0x22, 0, 0)`.
   - Leer/escribir pasando `bytes_rw` por referencia (`&n`), verificar retorno `0`, y cerrar siempre con `SFS_CloseFile(handle)`.
   - Incluir cabecera mágica + versión (`uint32 magic = 0x31425353`) en tu archivo `.dat` para descartar archivos corruptos con seguridad.
2. **Ítems NV custom (`EFS_NvitemRead` / `EFS_NvitemWrite`)**:
   - Elegir un ID libre en `0xC400..0xC5FF` (consultando la tabla de la Sección 4.4 para no chocar si se coexiste con mods V09).
   - Escribir una struct pequeña (`4..64 B`) encabezada por bytes mágicos (ej. `{'M', 'Y', 0xA5, 0x5A}`): si `EFS_NvitemRead != 0` o el magic no coincide, usar valores por defecto sin corromper RAM.

### Receta 4 — Añadir Íconos, Logos o Textos a `mmi_res_240X320.bin` (*Append-and-Repoint*)

1. Mantener intacto el bloque base `0..base_end` (`0xb2b7d4` en V09).
2. Anexar los nuevos blobs binarios (`BMP 16-bpp`, `ABMR`, datos `zlib`) al final del archivo (`< 24 MiB`), alineados a 4 bytes.
3. Calcular el nuevo desplazamiento relativo del módulo dueño: **`new_doff = abs_offset - module_base`** y actualizar únicamente esa entrada en la cabecera del módulo (`tres0001`). Así evitas reempaquetar los otros 46 módulos.

### Receta 5 — Interruptor de Variantes / Feature Bitmask (Patrón `0x88e51248`)

- Centralizar toda restricción o feature opcional en una única función pequeña `uint32 get_feature_mask(uint32 *mode)` en tu cola (`movw r2, #MASK; str r2, [r0]; ...`) + lectura opcional de archivo de debug en FS con checksum XOR `0xA5`. Así generas variantes (*Full*, *Lite*, *Kosher*) cambiando únicamente 2–4 bytes en el binario final sin recompilar todo el proyecto.

### Receta 6 — Empaquetar `.pac` con CRC1/CRC2 válidos y Checklist Pre-Flasheo

1. Verificar la firma e invariantes con `build` + `pac_tools.py` (calculando `wCRC1` y `wCRC2` válidos).
2. **Checklist obligatorio antes de flashear a teléfono físico**:
   - [ ] Todas las particiones (`FDL2`, `BOOT0`, `BOOT1`, `KernelImg`, `UserImg`, `MMIRes`, `NV`) pertenecen a la misma familia Stock (**todas V05** o **todas V09**).
   - [ ] En V05 local: `.data == 0`, `.bss == 0`, stack frame máximo `<= 512 B` (ideal `<= 256 B`), cero llamadas a `forbidden_apis`.
   - [ ] Todo `UserImg <= 16 MiB` (`DHTB[0x30]` actualizado) y `MMIRes <= 24 MiB`.
   - [ ] Todo hook conserva la barra de estado nativa `y = 0..17` y libera memoria en `MSG_CLOSE_WINDOW`.
   - [ ] `check_v2000.py` y pruebas en emulación (`Unicorn`) con código de salida `0`.

---

## 8. Pruebas Vivas de Assets Visuales y Emulación ARM Cortex-A7 (Unicorn)

Ejecutadas y verificadas directamente con [07_test_and_emulate.py](file:///c:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/comparativa_roms_2026/scripts/07_test_and_emulate.py) (`exit code 0`), resultados registrados en [07_emulation_tests.txt](file:///c:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/comparativa_roms_2026/logs/07_emulation_tests.txt):

1. **Test A — Conversión de Fecha y Calendario Hebreo nativo de `G3_full` (`2026-12-11`) `[PROBADO EN EMULACIÓN]`**:
   - `0x88f489f8(2026, 11 /* dic 0-based */, 11)` devolvió serial `2113389` (`0x203f6d`), ida y vuelta exacta vía `0x88f48a4c`.
   - `0x88d46fdc(2026, 12, 11, out_buf)` escribió en RAM la estructura `{5787, 3, 1, 1, 0x1d, 0xa}` = **`1 de Tevet de 5787`** (fecha hebrea exacta correspondiente al 11 de diciembre de 2026).
2. **Test B — Captura de Pantalla BMP 24bpp real de `G3_full` (`0x88e4434c`) `[PROBADO EN EMULACIÓN]`**:
   - Con framebuffer sintético RGB565 de `240x320` en RAM, `NV 0xC5A9 = "S\x01\xa5\x5a"` y `shot_0001.bmp` simulado como ya existente:
   - El código ARM del modder creó `E:\Screenshots`, ejecutó la búsqueda binaria saltando `shot_0001.bmp`, asignó y liberó limpiamente el buffer por tiras (`allocs=1, frees=1`), y escribió **`E:\Screenshots\shot_0002.bmp` (`230,454 B` = `54 B` header BMP + `240*320*3 B`)**, retornando `r0 = 1`.
   - BMP reconstruido e inspeccionado visualmente en [g3_emulated_screenshot.png](file:///c:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/comparativa_roms_2026/previews/g3_emulated_screenshot.png).
3. **Test C — Arranque de SMS en Hilo (`0x88f80090`) y Cargador Relocalizable de Sidur `0x7e000000` (`0x88d50038`) `[PROBADO EN EMULACIÓN]`**:
   - **Sidur (`0x88d50038`)**: reservó `0x9240 B` (`37,440 B` en `0x82000000`), copió `.data` desde ROM, puso a cero `.bss`, relocalizó los punteros de `0x7e000000..0x7e000608` e invocó `MMK_CreateWin(0x88d50020, 0x82000000)` sin un solo fallo de memoria.
   - **Threaded SMS (`0x88f80090`)**: reservó `0x3100 + 0x4bd8 + 0x614 B`, comprobó `MMI_IsTFCardExist` y sondeó sus archivos `D:\smsx*.dat` vía `SFS_CreateFileInternal`; en la ejecución donde SFS abrió lectura invocó `MMK_CreateWin(0x88f80030, 0x82000000)` devolviendo `r0 = 1`.
4. **Test D — Interruptor de variantes `0x88e51248` en las 3 variantes G3 `[PROBADO EN EMULACIÓN]`**:
   - `g3_full`: `ret=1, bitmask=0x0, mode=1`
   - `g3_kosher`: `ret=1, bitmask=0x2803, mode=2`
   - `g3_vaada`: `ret=1, bitmask=0x6fff, mode=3`
5. **Inspección visual de recursos `MMI_RES` y fuente Nikud `[VERIFICADO VISUALMENTE]`**:
   - Sello Vaada en `0xb2b7d4` (`153,666 B`, BMP 16bpp `240x320`): [g3_boot_logo.png](file:///c:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/comparativa_roms_2026/previews/g3_boot_logo.png).
   - Fondo de tema dark teal en `mmi_res`: [g3_mmires_m1_s412_240x320.png](file:///c:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/comparativa_roms_2026/previews/g3_mmires_m1_s412_240x320.png).
   - Catálogo de glifos PUA en `0x88d78900` (`626` entradas válidas de glifos `20x20` con cabecera SPML): [g3_nikud_glyphs.png](file:///c:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/comparativa_roms_2026/previews/g3_nikud_glyphs.png).

---

## 9. Índice de Scripts Reproducibles, Logs y Previews

Todos los artefactos viven sin alterar ningún backup ni archivo del firmware original bajo [comparativa_roms_2026/](file:///c:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/comparativa_roms_2026/):

### Scripts Python Reproducibles
1. [01_extract_and_inventory.py](file:///c:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/comparativa_roms_2026/scripts/01_extract_and_inventory.py) — Extracción de los 12 `.pac`, verificación CRC1/CRC2 y deduplicación de `37` blobs.
2. [02_diff_v05_vs_v09.py](file:///c:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/comparativa_roms_2026/scripts/02_diff_v05_vs_v09.py) — Diff completo V05 vs V09 y traductor de APIs/veneers/RAM.
3. [03_evolution_and_variants.py](file:///c:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/comparativa_roms_2026/scripts/03_evolution_and_variants.py) — Evolución Gen 1 -> Gen 2 -> Gen 3 y variantes Full/Kosher/Vaada.
4. [04_modder_architecture.py](file:///c:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/comparativa_roms_2026/scripts/04_modder_architecture.py) — Atlas de `226` bloques de cola, `709` hooks inline, RAM/SFS/NV y `mmi_res` (`1,015` punteros de cola).
5. [05_deep_subsystems.py](file:///c:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/comparativa_roms_2026/scripts/05_deep_subsystems.py) y [05b_details_subsystems.py](file:///c:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/comparativa_roms_2026/scripts/05b_details_subsystems.py) — Desensamblado de SMS, SFS `.rodata`, Sidur `0x7e000000`, Screenshot, Zmanim Argentina, Batería y Window IDs.
6. [06_postmortem_vs_local.py](file:///c:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/comparativa_roms_2026/scripts/06_postmortem_vs_local.py) y [06b_audit_elf_and_bugs.py](file:///c:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/comparativa_roms_2026/scripts/06b_audit_elf_and_bugs.py) — Auditoría ELF32, frames de pila y post-mortem vs ROMs locales.
7. [07_test_and_emulate.py](file:///c:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/comparativa_roms_2026/scripts/07_test_and_emulate.py) — Suite de pruebas vivas y emulación Unicorn ARM Cortex-A7.

### Logs y Mapas JSON Generados
- [01_inventory.txt](file:///c:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/comparativa_roms_2026/logs/01_inventory.txt) · [01_inventory.json](file:///c:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/comparativa_roms_2026/logs/01_inventory.json)
- [02_v05_vs_v09.txt](file:///c:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/comparativa_roms_2026/logs/02_v05_vs_v09.txt) · [02b_v05_vs_v09_details.txt](file:///c:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/comparativa_roms_2026/logs/02b_v05_vs_v09_details.txt) · [02_api_map_v05_v09.json](file:///c:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/comparativa_roms_2026/logs/02_api_map_v05_v09.json)
- [03_evolution_variants.txt](file:///c:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/comparativa_roms_2026/logs/03_evolution_variants.txt)
- [04_tail_atlas.txt](file:///c:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/comparativa_roms_2026/logs/04_tail_atlas.txt) · [04_tail_atlas.json](file:///c:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/comparativa_roms_2026/logs/04_tail_atlas.json) · [04_inline_hooks.txt](file:///c:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/comparativa_roms_2026/logs/04_inline_hooks.txt) · [04_ram_sfs_nv.txt](file:///c:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/comparativa_roms_2026/logs/04_ram_sfs_nv.txt) · [04_mmi_res_deep.txt](file:///c:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/comparativa_roms_2026/logs/04_mmi_res_deep.txt)
- [05_subsystems.txt](file:///c:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/comparativa_roms_2026/logs/05_subsystems.txt) · [05b_subsystems_details.txt](file:///c:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/comparativa_roms_2026/logs/05b_subsystems_details.txt)
- [06_postmortem.txt](file:///c:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/comparativa_roms_2026/logs/06_postmortem.txt) · [06b_audit_elf_and_bugs.txt](file:///c:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/comparativa_roms_2026/logs/06b_audit_elf_and_bugs.txt)
- [07_emulation_tests.txt](file:///c:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/comparativa_roms_2026/logs/07_emulation_tests.txt)

---

## 10. Anexo 2026-12-15: Hallazgos Verificados de `mocor-native-suite` sobre Base V09/G3

Tras auditar, desensamblar y compilar en entorno aislado la copia local de `ASDFG0537701349/mocor-native-suite` ([referencia_mocor_native_suite](file:///c:/V2000/99_NO_FLASHEAR_DESARROLLO/referencia_mocor_native_suite), reporte en [audit_mocor_native_suite_report.txt](file:///c:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/audit_mocor_native_suite_report.txt)), se incorporan **22 nuevas APIs verificadas en binario `V05 <-> V09`**, **2 structs** y advertencias críticas de ABI:

### 10.1 Ampliación de Tabla `V05 <-> V09` Verificada en Binario `[VERIFICADO EN BINARIO]`

| Símbolo / Función | Stock V05 | Stock V09 | Notas técnicas verificadas |
|---|---:|---:|---|
| `GUILCD_GetPixelFormat` | `0x883345e8` | `0x88090c18` | `fmt == 0 \|\| fmt == 9` -> **32-bit ARGB8888**; otro valor -> **16-bit RGB565** |
| `GUISTR_STYLE_Init` | `0x8837814c` | `0x8833c680` | `(style, align, font_px, color565)` |
| `GUISTR_LineBreak` | `0x885eb746` | `0x880b7202` | Salto de palabra nativo sobre `GUISTR_STYLE_T` |
| `MMIDEFAULT_TurnOnBackLight` | `0x88aa9f8c` | `0x885f449c` | Enciende retroiluminación |
| `MMIDEFAULT_AllowTurnOffBackLight` | `0x88aaaa5e` (corregida: `0x88aa9fde` solo llama a dos funciones vacías) | sin verificar (`0x885f44ee` es la equivalente de la vieja) | `0` impide apagado (lectura/juego); **obligatorio restaurar `1` en `MSG_CLOSE_WINDOW`/`MSG_LOSE_FOCUS`** |
| `GUIWIN_SetTitleDisplay` | `0x885b3620` | `0x88b4a60c` | En V09 hace `b.w 0x88b6c1cc`; `r0` debe ser `MMI_WIN_ID_T` |
| `GUIWIN_SetSoftkeyDisplay` | `0x885b3652` | `0x88b4a610` | En V09 hace `b.w 0x88b6c1fe`; `r0` debe ser `MMI_WIN_ID_T` |
| `GUIWIN_SetStbState` | `0x885b36ae` | `0x88b4a670` | En V09 hace `b.w 0x88b6c25a`; `r0` debe ser `MMI_WIN_ID_T` |
| `MMK_CreateWinTimer` | `0x88b29c5c` | `0x88b4adb4` | Dispara `MSG_TIMER (0xF020)` con `param = &timer_id` (`uint8`) |
| `MMK_PostMsg` | `0x8835a610` | `0x8835b4f0` | Encolado asíncrono de mensajes (`MSG_FULL_PAINT` = `0xF025`) |
| `SFS_SetFilePointerInternal` | `0x8835274a` | `0x885d4f3a` | `(h, int64_t offset /* r2:r3 */, origin /* [sp] */)` |
| `SFS_FindFirstFile` | `0x88352850` | `0x885d5040` | Pila interna `0x264 B`; alojar `SFS_FIND_DATA_T` (`0x22C B`) en heap (`attr@+0x14`, `length@+0x18`, `name@+0x1C`) |
| `SFS_FindNextFile` | `0x88352b50` | `0x885d5340` | Pila interna `0x254 B`; retorna `0` en éxito |
| `MMISMS_GetAutoSignatureStatus` / `Set` | `0x885e84ce` / `0x885e8516` | `0x885ee7f6` / `0x885ee83e` | Firma automática SMS en `NV 0x00070016` (`44 B`) |

### 10.2 Advertencias Críticas al Reutilizar `mocor-native-suite`
1. **Mensajes y teclas erróneos en ambos `mocor_api.h` del repo**: `MSG_GET_FOCUS` real es **`0xF024`** y `MSG_FULL_PAINT` real es **`0xF025`** (están invertidos en el repo, probado en V09 `0x883cf180..0x883cf24c`). Además `KEY_0` es **`0x12`**, `KEY_HASH` es **`0x13`** y `0x05` es `KEY_GREEN` (no `KEY_LSK`, que es `0x16`), probado en V09 `0x880d627e..0x880d62c2`.
2. **`skill/resources/mocor_api.h` desactualizado**: Trae `FN_MMK_SendMsg = 0x88365EE9` (falso; real `0x8835B433`) y `SFS_CloseFile`/`SFS_GetFileSize` intercambiados (corregidos en `epub_reader/mocor_api.h`).
3. **Diferencia `SFS_CreateFileInternal` vs `SFS_CreateFile`**: En V05 `0x88351c12` (`SFS_CreateFileInternal`, 4 args) es distinto del wrapper `0x88351cf2` (`SFS_CreateFile`, en `forbidden_apis` de V05). En V09 `0x885d4402` es `SFS_CreateFileInternal`.
4. **Riesgo de stack overflow en `zim_reader` y `doc_ole_open`**: `zim_reader` compila `.bss = 4 B` (`zstddeclib.c::g_debuglevel`) sin `-DZSTD_LINUX_KERNEL`, y tiene **10 funciones `> 512 B` de pila** (hasta **`4,108 B`** en `load_bookmarks`); `epub_reader::doc_ole_open` usa `580 B`. Por contraste, **`games` (`38,538 B`)** tiene `0` accesos desalineados, `.data=0, .bss=0` y pila máxima de **`276 B`**.
5. **Cuevas `0x00` reales (`>= 4 KB`)**: `G3_full` tiene `605,296 B` (`18` cuevas), ROM #1 (`v2000_g3_ar`) tiene `604,072 B` (`18` cuevas, caben las 3 apps), mientras ROM #2 (`v2000_g3_ar_java`) conserva **`206,856 B` (`17` cuevas)** porque `JVM2` ocupa `0x88EC0000..0x88EE3CE0` y `jar_lock+sms_1500` ocupa `0x88EFA000..0x88EFBFC8`.
