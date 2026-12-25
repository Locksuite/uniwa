# Prompt Maestro para Auditar y Expandir la ROM del UNIWA V2000 con Claude

> **Documento histórico**, de la auditoría previa a la V2. Para seguir con el proyecto hoy, usar `PROMPT_PARA_CONTINUAR_V2000.md`. Lo vigente es la ROM V3: `ARCHIVO_MAESTRO_V2000.md`, sección 26.

> **Instrucciones de uso rápido**:
> - **Si usas Claude Code / terminal con acceso local a `C:\V2000`**: Copia y pega todo el bloque dentro de la sección **"MODO A — PROMPT LISTO PARA COPIAR (ACCESO LOCAL)"**.
> - **Si usas Claude Web / Desktop (subiendo archivos)**: Adjunta primero los archivos listados en el **"MODO B — LISTA DE ADJUNTOS"** y luego pega el mismo prompt indicando que trabaje con los adjuntos.

---

## MODO B — Lista de archivos a adjuntar (solo si usas Claude Web / Desktop sin acceso a disco)

1. `C:\V2000\04_DOCUMENTACION\ARCHIVO_MAESTRO_V2000.md`
2. `C:\V2000\04_DOCUMENTACION\Analisis_ROM_V2000.md`
3. `C:\V2000\99_NO_FLASHEAR_DESARROLLO\v2000_kosher_build\src\kosher_ar.c`
4. `C:\V2000\99_NO_FLASHEAR_DESARROLLO\v2000_kosher_build\build_v2000_kosher_ar.py`
5. `C:\V2000\99_NO_FLASHEAR_DESARROLLO\herramientas_analisis\deep_audit\logs\01_hw_partitions_mmu.txt`
6. `C:\V2000\99_NO_FLASHEAR_DESARROLLO\herramientas_analisis\deep_audit\logs\02_connectivity.txt`
7. `C:\V2000\99_NO_FLASHEAR_DESARROLLO\herramientas_analisis\deep_audit\logs\03_sms_pb_storage.txt`
8. `C:\V2000\99_NO_FLASHEAR_DESARROLLO\herramientas_analisis\deep_audit\logs\05b_resolve_exact_vas.txt`
9. `C:\V2000\99_NO_FLASHEAR_DESARROLLO\herramientas_analisis\deep_audit\logs\06_experiments.txt`

*(Si tienes límite de archivos, prioriza los ítems 1, 3, 4, 8 y 9).*

---

## MODO A — PROMPT LISTO PARA COPIAR Y PEGAR A CLAUDE

```text
Eres un ingeniero senior experto en ingeniería inversa ARMv7/Thumb-2, sistemas embebidos RTOS (Unisoc MOCOR / ThreadX) y arquitectura móvil. Tu tarea es auditar críticamente una investigación técnica profunda ya realizada sobre las ROMs del UNIWA V2000 (SoC Unisoc UMS9117 / T117, 48 MB RAM, 128 MB NAND, pantalla 240x320 RGB565, 4G LTE + VoLTE, Bluetooth 5.0 BR/EDR, SIN chip Wi-Fi físico) ubicada en `C:\V2000`, encontrar puntos ciegos, bugs ocultos o APIs desaprovechadas, y ayudarme a llevar la futura ROM V2 al máximo nivel posible de funciones manteniendo seguridad absoluta ("cero brick").

### REGLAS INQUEBRANTABLES DE SEGURIDAD Y PRIVACIDAD
1. MODO SOLO LECTURA sobre archivos originales y backups: NUNCA modifiques, borres ni sobrescribas nada dentro de:
   - `C:\V2000\01_FLASHEAR_AQUI\`
   - `C:\V2000\02_BACKUP_STOCK_V05\`
   - `C:\V2000\03_MI_BACKUP_CELULAR\`
   - `C:\V2000\99_NO_FLASHEAR_DESARROLLO\v2000_kosher_build\`
   - `C:\V2000\99_NO_FLASHEAR_DESARROLLO\scratch\`
   Si generas scripts o pruebas nuevas, guárdalos exclusivamente en un subdirectorio aparte de desarrollo o tmp sin tocar esos directorios ni los logs existentes.
2. PRIVACIDAD ESTRICTA: Los archivos `03_MI_BACKUP_CELULAR\nv_full_COM11.bin`, `nv_imei_cali_COM11.bin` y `phasecheck_COM11.bin` contienen IMEI real, números de serie y calibración RF privada. NUNCA leas ni imprimas valores de IMEI, IMSI, MAC o seriales en tus respuestas ni en logs.
3. RIGOR DE EVIDENCIA: No des por sentado ninguna afirmación previa ni siquiera del Archivo Maestro sin verificarla si tienes los binarios delante. Distingue explícitamente `[VERIFICADO EN BINARIO]`, `[PROBADO EN EMULACIÓN]`, `[INFERIDO]` y `[NO VERIFICADO EN HARDWARE]`.

### ARCHIVOS CLAVE PARA LEER PRIMERO (en orden)
Si trabajas localmente en `C:\V2000`:
1. `C:\V2000\04_DOCUMENTACION\ARCHIVO_MAESTRO_V2000.md` (documento maestro con mapa de memoria, matriz 41 funciones Android vs V2000, auditoría V1, VoIP/dictado/WhatsApp, PoC Calendario Hebreo y VAs verificados).
2. `C:\V2000\04_DOCUMENTACION\Analisis_ROM_V2000.md`
3. `C:\V2000\99_NO_FLASHEAR_DESARROLLO\v2000_kosher_build\src\kosher_ar.c`
4. `C:\V2000\99_NO_FLASHEAR_DESARROLLO\v2000_kosher_build\build_v2000_kosher_ar.py`
5. `C:\V2000\99_NO_FLASHEAR_DESARROLLO\herramientas_analisis\fwlib.py`
6. Los logs y scripts ya ejecutados en `C:\V2000\99_NO_FLASHEAR_DESARROLLO\herramientas_analisis\deep_audit\logs\`:
   - `01_hw_partitions_mmu.txt`
   - `02_connectivity.txt`
   - `03_sms_pb_storage.txt`
   - `04_display_ui_media.txt`
   - `05_calendar_apps_runtime.txt`
   - `05b_resolve_exact_vas.txt`
   - `06_experiments.txt`

Nota: La imagen deserializada Stock V05 está en `C:\V2000\99_NO_FLASHEAR_DESARROLLO\scratch\fw_b28b\` (`EXEC_USER_IMAGE.bin` base `0x88000000`, `EXEC_KERNEL_IMAGE.bin` base `0x80a05e00`, `mmi_res_240X320.bin`) y la referencia V09 está en `scratch` / `fwlib.Img('u9')`. Puedes usar Python con `capstone`, `unicorn` y `fwlib` para verificar desensamblado o emular funciones.

---

### TUS 5 MISIONES DE AUDITORÍA Y EXPANSIÓN

#### Misión 1 — Auditar críticamente los puntos `[INFERIDO]` y `[NO VERIFICADO EN HARDWARE]`
El Archivo Maestro dejó marcados puntos críticos que necesito resolver antes de compilar la V2:
1. **Framebuffer RGB565 exacto y APIs de dibujo directo**: En `UILAYER_SwitchMainLayer` (`0x8833604a` / `0x883360da`) aparecieron punteros RAM `0x818bbcc8` y `0x81704180`, y `GUILCD_SetInvalidateMode` (`0x8856cdd2`) usa `0x8170d7dc`. Desensambla esa cadena (`0x883347ec` `UILAYER_CopyLcdToMainLayer`, `0x8833604a`, `0x883361d6`, `0x8856c9b2`, `LCD_InvalidateRect` en kernel) y dime la dirección/struct exacta donde vive el puntero activo al framebuffer 240x320 RGB565 (`153,600 B`) y qué función Thumb exacta invalida/refresca el LCD para poder implementar **Captura de pantalla (BMP a `E:\`)**, **Grabador de pantalla**, y UI personalizada.
2. **MMU y ejecución desde RAM (`Model B` vs `Model C`)**: Verifica qué dominio MMU (`DACR` `0xFFFFFFFF` en `0x814ccaf0` vs Domain=Client + `bit 4` XN en secciones L1 `0x80cfb554`) aplica realmente sobre el rango RAM del heap `SCI_ALLOCA` (`0x81xxxxxx`–`0x82xxxxxx`). ¿Es seguro intentar un cargador dinámico `.bin` en `E:\APPS\` usando `MMU_DmaCacheSync` (`0x8809da7c`), o el análisis confirma que una **Micro-VM/Bytecode en ROM** corriendo scripts `E:\APPS\*.vapp` es el único modelo 100% inmune a fallos XN?
3. **Idioma Hebreo + Nikud + RTL (`spml_bidi.c`, `guifont.c`, `MMISET_SET_LANGUAGE_WIN_ID`)**: Sabemos que `mmi_res` tiene el slot `18: Hebrew` en `lang` (`0xb0aff0`). Revisa `0x886abc04` (`MMISET_SET_LANGUAGE_WIN_ID`) y el parser `SPRD_FONT_TAG` (`0x88ae4978`): ¿el menú de idioma oculta el hebreo por filtro de binario, y las fuentes embebidas contienen realmente glifos de **Nikud** (U+0591..U+05C7) y **Alef-Tav** (U+05D0..U+05EA) o solo texto traducido parcial?
4. **Subida real del tope de Contactos (>1,000)**: `MMIPB_ReadPhoneContact` (`0x885a4000`) / `Write` (`0x885a411c`) acotan a `1000` (`0x3e8`), guardando 92 B/contacto en NV `0xCB61..0xCF48`. Verifica todas las tablas RAM de bitmaps/índices de `mmipb` y qué IDs NV siguen a `0xCF48` antes de proponer subir a 2000–3000 en NV, vs la alternativa segura de agenda extendida `.vcf` en microSD (`mmivcard.c` + `SFS`).
5. **Teclado HW (`KPD` / `GPIO`) para Safe Boot**: Localiza en Kernel/User la función más directa para leer en caliente si el usuario está manteniendo `#` o `*` durante el arranque o al abrir el menú principal, para diseñar un **Safe Boot irrompible** sin depender solo de `E:\SAFEBOOT.TXT`.
6. **Full-Duplex VoIP (`ARMVB_Record` + `ARMVB_Play` + AEC) y Firewall de Sockets**: Desensambla `ARMVB_Record_RegRecCallback` (`0x8802955d`), `AUDIO_Play` (`0x8835142c`), `amr_encode_open`, los perfiles `HandsetVOIP1..4` (`0x88d15324`) y `sci_sock_connect` (`0x8832f885`) + `sci_async_gethostbyname` (`0x88ba60bd`). Confirma si User puede capturar micrófono y reproducir audio simultáneamente con cancelación de eco (`AEC`) en una llamada VoIP propia sobre 4G UDP/TLS, y entrega las firmas exactas para montar un firewall IP whitelist sobre el PDP de `KOSHER_AR_V1`.
7. **Hook de Botón Central en Editor SMS para Dictado por Voz**: Localiza el win_proc de `mmisms_editsmswin.c` (`0x8861c3b8` / `MMISMS_EDIT_SMS_WIN_ID` `0x8840c6da`) y la función exacta tipo `GUIEDIT_InsertString` en `ctrltextedit.c` (`0x88625c60` / `baseedit_ctrl_ptr` `0x880a9b5d`) para interceptar el botón central (`MSG_KEYDOWN_WEB` / Softkey central), grabar un clip `AMR-NB`, transcribirlo por 4G o BT SPP e insertar texto UTF-16 en el cursor.

#### Misión 2 — Minar los 839 módulos `.c` de User y 1,072 de Kernel buscando joyas ocultas
Explora los símbolos, nombres de ventana (`*_WIN_ID`), trazas y funciones no aprovechadas en `EXEC_USER_IMAGE.bin` y `EXEC_KERNEL_IMAGE.bin`, por ejemplo:
- Calendario nativo (`mmicalendar_main.c` `0x88376090..` y `MMIFEAST_*` en `0x8840d742`): ¿qué hace `MMIFEAST` y cómo se compara con integrar `poc_hebcal`?
- Pantalla Idle (`mmiidle_cstyle.c`): ¿dónde y cómo dibuja la fecha/hora para inyectar la fecha hebrea en la pantalla principal de bloqueo/reposo?
- Lector E-Book (`MMIAPIEBOOK`), Notas (`Memo`), Grabador de llamadas/voz (`MMIRECORD_*`), Audio codec (`ARMVB_Record`, `amr_enc`, `PCMU`), Linterna (`GPIO_SetTorch`), Conversor, Cronómetro, `USB Share` (`rndis.c` / `usbshare_api.c`), Juegos (`SNAKE`, `BOXMAN`). ¿Cuáles están simplemente desactivados por un flag o un retorno temprano y pueden reactivarse o reciclarse en V2?
- Multimedia/Red/Voz: `mjpg_enc.c` / `avi_mux.c` / `JPEG_HalEncode` (`0x80b2789c`) para el grabador de pantalla; `rdabt_spp_connect_ind_cb` (`0x88a96f44`) para chat/dictado BT SPP; confirmación de ausencia total de `HFP-HF` en `rdabt_hfp.c`; `nghttp2` y la tabla de ciphers de MatrixSSL (`0x8172fbb4`); y funciones UDP reales (`udp_open` / `sci_sock_*` en `0x8832f400..0x88330800`) para una app propia VoIP + mensajería.

#### Misión 3 — Auditoría de bugs en `kosher_ar.c` (V1) y prevención de riesgos en V2
Ya descubrimos mediante emulación en Unicorn 3 fallos reales en V1:
1. `state_is_unread()` (`kosher_ar.c:798`) comprueba `(flags >> 9) & 7 == 1` creyendo que es `folder=MT`, cuando en binario `bits[11:9]` es `msg_type` (`0=SMS BCD`, `1..4=MMS ASCII`) y `bits[20:18]` es `folder`, causando `unread=0` en todos los SMS reales.
2. El preview en los nodos `0x74` B está acotado por stock a `0x0e` (14 chars UTF-16 = 28 B antes del puntero `+0x60 next`), mientras `kosher_ar.c` hace clamp a 28/38 chars y tampoco lee el cuerpo completo con `MMISMS_ReadByOrder` (`0x880b84e8`) + `MMISMS_GetReadContent` (`0x885e9018`).
3. Solo hookea `0x883e53b0`, dejando `0x88aebf5c` y los 6 callers de `MMISMS_EnterMessageBoxWin` (`0x8838b124`) sin interceptar.

Busca **más bugs sutiles** en `kosher_ar.c` y `build_v2000_kosher_ar.py`:
- Uso de stack en tareas ThreadX de MMI (riesgo de stack overflow al agregar variables grandes como `chat_ctx_t` o `thread_ctx_t` si alguna función las declara en el stack).
- Riesgos de concurrencia / reentrancia, fugas de heap (`SCI_ALLOCA`/`SCI_FREE`), manejo de mensajes largos multiparte (`MMISMS_SplitLongMsg`), normalización de números internacionales no argentinos, y borrado/marcado como leído dentro del hilo.
- Revisa el sistema de parches `patch_exact` + `DHTB[0x30]` + `sprd_crc16`: ¿hay algún riesgo con el techo de `userimg_COM11.bin` (`13.5 MiB`) vs FDL2 (`16 MiB`) o al modificar `mmi_res_240X320.bin` (`sres0001`/`tres0001`/`ABMP`/`ABMR`)?

#### Misión 4 — Nuevas ideas inspiradas en Android que sí funcionan en UNIWA V2000
Revisa la Matriz de 41 funciones en `ARCHIVO_MAESTRO_V2000.md` y propón **funciones adicionales útiles inspiradas en Android** que no hayamos pensado y que sean realmente factibles en este SoC/RTOS (sin Wi-Fi ni GPS), ordenadas por **relación Valor / Seguridad (Anti-Brick)**, explicando exactamente sobre qué APIs de MOCOR/Hardware se apoyarían.

#### Misión 5 — Propuesta de Arquitectura Concreta para `V2.0` Segura
Diseña la arquitectura de software exacta para `V2.0`:
- Estructura de memoria y `.ld` (garantizando `.data == 0`, `.bss == 0` y uso disciplinado de `SCI_ALLOCA`).
- Arquitectura del **App Hub** en MainMenu (`0x8841566c..`) + **Safe Boot** híbrido (`E:\SAFEBOOT.TXT` + tecla física).
- Cómo priorizar los módulos en V2.0 (bajo riesgo) vs V2.1/V2.2/V2.3, y qué batería de tests en **Unicorn Engine** debemos exigir antes de generar el primer `.pac` para flashear en un equipo real.

### FORMATO DE RESPUESTA ESPERADO
Responde en español, de forma rigurosa, estructurada y accionable (con direcciones VAs, desensamblados relevantes, fragmentos de C Thumb-2 seguros si propones fixes, y advertencias claras cuando algo siga siendo `[INFERIDO]` o requiera validación física).
```
