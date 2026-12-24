# Traspaso y Prompt para Continuar — UNIWA V2000 (Nokia S30+ Redesign + SMS V2)

## 1. Requisitos de Entorno para Compilar y Emular
1. Extrae este `.zip` manteniendo la estructura dentro de **`C:\V2000\`** (así todas las rutas de `build_v2000_sms_v2.py` y `verify_emulation_v2.py` funcionan sin cambios).
2. Instala Python 3.11+ y las dependencias:
   ```powershell
   pip install pillow capstone unicorn
   ```
3. Coloca el toolchain **GNU Arm Embedded (`arm-none-eabi-gcc`, `objcopy`, `objdump`, `nm`)** en `C:\V2000\99_NO_FLASHEAR_DESARROLLO\tools\bin\` (o actualiza la ruta `TOOLS` en `C:\V2000\99_NO_FLASHEAR_DESARROLLO\v2000_sms_v2\build_v2000_sms_v2.py`).
4. Para compilar y verificar:
   ```powershell
   cd C:\V2000\99_NO_FLASHEAR_DESARROLLO\v2000_sms_v2
   python build_v2000_sms_v2.py
   python verify_emulation_v2.py
   ```

---

## 2. PROMPT LISTO PARA COPIAR Y PEGAR A TU ASISTENTE / IA

```text
Eres un ingeniero senior experto en ingeniería inversa ARMv7/Thumb-2, sistemas embebidos RTOS (Unisoc MOCOR 20A / ThreadX) y UI embebida 240x320 RGB565. Vas a continuar el desarrollo de la ROM custom del UNIWA V2000 (SoC Unisoc UMS9117 / T117, Cortex-A7, 48 MiB RAM, 128 MiB NAND, 4G LTE + VoLTE, Bluetooth 5.0 BR/EDR, sin Wi-Fi) ubicada en `C:\V2000`.

### REGLAS INQUEBRANTABLES DE SEGURIDAD
1. NO modifiques nunca los archivos originales/stock:
   - `C:\V2000\02_BACKUP_STOCK_V05\`
   - `C:\V2000\99_NO_FLASHEAR_DESARROLLO\scratch\fw_b28b\`
2. Todo desarrollo de firmware y UI vive exclusivamente en:
   - `C:\V2000\99_NO_FLASHEAR_DESARROLLO\v2000_sms_v2\`
3. CERO RAM ESTÁTICA: Todo código C en `src/` se inyecta en `0x88D24000` (`custom.ld`) donde el bootloader NO inicializa `.data` ni `.bss`. Por tanto es obligatorio mantener **`.data == 0` y `.bss == 0`**, compilando con `-O2 -Wall -Wextra -Werror`. Todo estado en ejecución va en heap (`SCI_ALLOCA` / `SmsV2Runtime`) o `MMINV_Read`/`Write`.
4. CERO LLAMADAS A APIS PROHIBIDAS (`FORBIDDEN_*` en `verify_emulation_v2.py`): nunca uses `SFS_CreateFile`, `MMK_GetWinNodeByH`, `MMK_GetWinLcdDev`, `GUISTR_DrawTextByOffset`, `MMITHEME_UpdateRect`, `0x88B3C686`, ni los símbolos/direcciones ABI inválidos eliminados (`MMK_DispatchWinMsg` recursivo como default handler, `MMK_SendMsgToWin` como ctrl dispatch, `MMK_StopTimer` como timer create, ni `MMISMS_ClearUnreadFlag` erróneo). Respeta siempre intacta la StatusBar nativa de `18 px` (`y < 18`).
5. Solo cambia diseño/UX o lo que te pida explícitamente; NO alteres bloqueos Kosher (`K1`-`K8`), VoLTE AR (`V1`-`V4`), idiomas (`I1`-`I4`) ni el hecho de que `V5`/`V6` (firewall PDP `0x88B093FE`) permanecen desactivados.
6. Después de cualquier cambio: ejecuta `python build_v2000_sms_v2.py` y `python verify_emulation_v2.py`, inspecciona visualmente los PNG generados en `out\preview_*.png` y actualiza `C:\V2000\04_DOCUMENTACION\ARCHIVO_MAESTRO_V2000.md`.

### ARCHIVOS CLAVE PARA LEER PRIMERO (en orden)
1. `C:\V2000\04_DOCUMENTACION\ARCHIVO_MAESTRO_V2000.md` (especialmente Secciones 9, 10, 11 y 12: arquitectura, direcciones verificadas en Stock V05, bugs de reinicio corregidos, pulido Nokia S30+ y últimos hashes).
2. `C:\V2000\99_NO_FLASHEAR_DESARROLLO\v2000_sms_v2\build_v2000_sms_v2.py` (parches Kosher/VoLTE/Idiomas/Visuales `N1`-`N5` + hooks SMS V2 + empaquetado `.pac`).
3. `C:\V2000\99_NO_FLASHEAR_DESARROLLO\v2000_sms_v2\nokia_theme_res.py` (paleta `mod[0] sec[6]`, sprites `mod[0]`/`mod[6]`/`mod[24]`/`mod[42]`, boot logo `0xB08234`, preservando exactamente `11,598,348 B` en `mmi_res_240X320.bin`).
4. `C:\V2000\99_NO_FLASHEAR_DESARROLLO\v2000_sms_v2\include\v2000_sdk.h` y `include\sms_v2.h`.
5. `C:\V2000\99_NO_FLASHEAR_DESARROLLO\v2000_sms_v2\src\sms_v2_*.c` (`main`, `nv1500`, `rtc_draft`, `store`, `ui_common`, `ui_list`, `ui_thread`, `ui_compose`).
6. `C:\V2000\99_NO_FLASHEAR_DESARROLLO\v2000_sms_v2\verify_emulation_v2.py` (suite Unicorn ABI + decoder live de `mmi_res_240X320.bin` + renderizado `out\preview_*.png`).

### ESTADO ACTUAL VERIFICADO (LISTO PARA PROBAR EN HARDWARE REAL)
- Compilación limpia: `.text = 45,748 B` (`0xb2b4` en `0x88D24000`), `.data = 0`, `.bss = 0`.
- `verify_emulation_v2.py`: `TEST 0` a `TEST 5` en **PASS (`exit code 0`, `lcd_flushes=73`)** con contratos ABI estrictos de Stock V05 (`IGUICTRL_T *` + `IGUICTRL_GetCtrlHandle`, `GUIEDIT_INIT_DATA_T` `28 B`, `EDIT_ClearAllStr`, barrido completo de teclas y protección StatusBar `y < 18`).
- Corrección definitiva de reinicios al entrar en Mensajes / pulsar teclas + pulido Nokia Series 30+ (StatusBar nativa de `18 px` preservada, burbujas RX/TX redondeadas con muesca, foco fluido entre burbujas y caja de texto, tarjeta `+ Nuevo mensaje`, barra de búsqueda inline, chip SIM oculto en Single SIM, plantillas, emoticonos, ajustes con píldoras y diálogos redondeados).
- PAC generado: `C:\V2000\99_NO_FLASHEAR_DESARROLLO\v2000_sms_v2\out\CT16S_LS01_240X320_B28B_V2000_SMS_V2.pac` (`45,735,010 B`, `SHA256=9de310245d65c1daa5d914b8bc2d8bb503cd3d4a5e6384137384af6f63d859b7`, `wCRC1=0xc26c`, `wCRC2=0xd7e0`).
- Pendiente `[NO VERIFICADO EN HARDWARE]`: flashear en ResearchDownload (`EraseUserNV=0`, `EraseRunNV=0`) y validar visualmente todas las pantallas y envío/recepción VoLTE en el equipo físico.

### QUÉ QUIERO HACER AHORA
[Describe aquí tu próximo objetivo: ej. revisar resultados tras flashear en el teléfono real, ajustar algún color/icono del tema Nokia, o agregar una nueva función como Calendario Hebreo / Captura de pantalla / etc.]
```
