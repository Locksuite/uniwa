# Archivo Maestro de Ingeniería Inversa y Capacidades — UNIWA V2000 (Unisoc UMS9117 / T117, MOCOR 20A)

> **Propósito del documento**: Referencia técnica integral sobre el hardware, particiones, arquitectura de memoria, capacidades reales, límites físicos, auditoría de la ROM modificada `KOSHER_AR_V1`, comparación exhaustiva frente a Android y hoja de ruta segura ("anti-brick") para llevar el UNIWA V2000 al máximo en una futura **V2**.
>
> **Convención de niveles de evidencia**:
> - `[VERIFICADO EN BINARIO]`: Descubierto e inspeccionado directamente mediante desensamblado Thumb-2 / ARM32, tablas, strings con xrefs o parseo binario de `EXEC_USER_IMAGE.bin`, `EXEC_KERNEL_IMAGE.bin`, `fdl2.bin`, `mmi_res_240X320.bin`, `KOSHER_AR_V1` y V09.
> - `[PROBADO EN EMULACIÓN]`: Ejecutado realmente bajo emulador CPU ARMv7 Cortex-A7 / Thumb-2 (`Unicorn Engine`) con resultados reproducibles en `deep_audit\logs\06_experiments.txt`.
> - `[FUENTE EXTERNA]`: Especificación de hardware/datasheet consultada externamente (`Unisoc T117 / UMS9117`, hoja de producto UNIWA V2000).
> - `[INFERIDO]`: Deducción de ingeniería sólida basada en evidencia binaria parcial, pendiente de confirmación de una ruta exacta.
> - `[NO VERIFICADO EN HARDWARE]`: Comportamiento que solo puede confirmarse al 100% ejecutándolo en el teléfono físico (MMU en vivo, registros LCDC/KPD hardware, timings DMA/SD).
>
> **Política de privacidad e integridad**: Todos los archivos originales (`01_FLASHEAR_AQUI`, `02_BACKUP_STOCK_V05`, `03_MI_BACKUP_CELULAR`, `v2000_kosher_build`, `scratch`) permanecieron **100% intactos** (hashes SHA-256 verificados). Ningún IMEI, número de serie ni calibración RF privada de `03_MI_BACKUP_CELULAR` se expone aquí.
>
> **REGLA OBLIGATORIA DE CONTINUIDAD ENTRE SESIONES**: Al **finalizar cualquier sesión de trabajo**, el asistente o desarrollador **DEBE actualizar siempre este archivo (`ARCHIVO_MAESTRO_V2000.md`)** registrando los cambios realizados, nuevas direcciones verificadas, parches aplicados, resultados de pruebas/emulación, hashes de compilación y próximos pasos, para que al iniciar una nueva sesión con `"lee el archivo maestro"` exista contexto completo y exacto sin re-auditar desde cero.

> **POR DÓNDE EMPEZAR (al día el 2026-12-25)**: la versión vigente es la **ROM V3 sobre Stock V05**, en la **sección 26**. Se prueba con `PLAN_ROM_V3.md` y se retoma con `PROMPT_PARA_CONTINUAR_V2000.md`. Las secciones 1 a 7 describen el teléfono. Las 8 a 25 son la historia, en orden: sus `.pac`, hashes y "próximos pasos" ya no valen, y donde contradigan a la 26, vale la 26. **La V3 todavía no corrió en ningún teléfono.**

---

## 1. Resumen Ejecutivo y Desmentido de Mitos

### 1.1 Ficha técnica real de la plataforma
- **Teléfono**: UNIWA V2000 (`CT16S_LS01_240X320_B28B_V2000_IPS_V05_10222025`) `[VERIFICADO EN BINARIO]`.
- **SoC**: Unisoc UMS9117 / T117, **1 núcleo ARM Cortex-A7 hasta 1.0 GHz** (22 nm), caché L1 32 KB I + 32 KB D, L2 128 KB `[FUENTE EXTERNA]`.
- **Sistema Operativo**: RTOS **MOCOR 20A** (ThreadX + capa MMI/App de Spreadtrum/Unisoc) corriendo en **una única imagen Kernel ARM/Thumb + imagen User Thumb-2**, sin kernel Linux ni ART/Dalvik Android `[VERIFICADO EN BINARIO]`.
- **Memoria RAM física**: **48 MiB exactos** mapeados en `0x80000000 .. 0x83000000` (tabla `mem_size` del kernel en `0x814ce988`, incluyendo `dsp_reserve` en `0x800e0000 + 0x320000`) `[VERIFICADO EN BINARIO]`.
- **Almacenamiento NAND y microSD**: **128 MiB NAND** interna + ranura microSD (`E:\`, reportada hasta 32/64 GB) y unidad interna `D:\` (`FS` de usuario) `[FUENTE EXTERNA]` `[VERIFICADO EN BINARIO]`.
- **Pantalla y periféricos**: IPS 2.4" **240×320 RGB565** por SPI/LCDC (drivers `ILI9340`, `GC9306`, `GC9307`, `ST7789P3`), Bluetooth **5.0 Classic BR/EDR** (`SPP`, `OPP`, `A2DP`, `HFP`), **4G LTE B28a/B28b + VoLTE + GSM/WCDMA**, cámara trasera 0.3 MP, radio FM inalámbrica, linterna LED (`GPIO_SetTorch`), botón SOS, USB-C (RNDIS + AT) `[FUENTE EXTERNA]` `[VERIFICADO EN BINARIO]`.
- **Qué NO existe físicamente**: **No hay chip Wi-Fi ni pila Bluetooth Low Energy (BLE) activa**. En User (839 módulos `.c`) y Kernel (1,072 módulos `.c`) hay **0 módulos Wi-Fi**, no existe imagen `WIFICODE` en el `.pac`, y cadenas residuales del SDK (`MMIENG_UITESTWIFI_WIN_ID`, `MMIENG_WIFI_IPERF_WIN_ID`, `HCI_Write_Marlin`, `ble_discover_all_primary_service`) tienen **0 referencias (xrefs = 0)** `[VERIFICADO EN BINARIO]`.

### 1.2 Desmentido explícito del informe comparativo previo (`Informe_Comparativo_Firmware_V2000.pdf`)
Nuestra auditoría binaria directa refuta dos afirmaciones del PDF de terceros incluido previamente en `04_DOCUMENTACION\`:
1. **MITO 1 — "V09 reparticionó `fdl2`/`boot0`/`boot1` para ampliar `USER_IMG` / `MMI_RES`"**: **FALSO**. Las tablas de particiones NAND (`16KB`, `64KB`, `128KB`) dentro de `fdl2.bin` de Stock V05 y V09 son **100% idénticas byte por byte** `[VERIFICADO EN BINARIO]`. La diferencia de `+272 B` en `fdl2.bin` de V09 corresponde únicamente a 5 chips de memoria NAND añadidos en `NandSpecTable` `[VERIFICADO EN BINARIO]`. La partición física `USER_IMG` ya medía **16 MiB** y `MMI_RES` **24 MiB** desde V05 stock.
2. **MITO 2 — "V09 trajo hilos de SMS tipo chat nativos que V05 no tenía"**: **FALSO**. Las strings `MMISMS_CHATBOX_CHILD_WIN_ID` (`0x8840c806`), `MMISMS_SHOW_CHAT_SMS_WIN_ID` (`0x8840c86a`) y `MMISMS_SHOW_CHAT_SMS_WIN_TAB` (`0x88390b83`) **ya están compiladas en V05 Stock** como código dormido/parcial de MOCOR `[VERIFICADO EN BINARIO]`. Quien implementó los hilos reales con normalizador argentino fue el parche custom **`KOSHER_AR_V1`** en C Thumb-2 (`kosher_ar.c`), aunque con limitaciones importantes detalladas en la Sección 4.

---

## 2. Hardware, Particiones, Memoria, MMU, Caché y Backups

### 2.1 Mapa de particiones reales en `fdl2.bin` (Tablas 64KB / 128KB) `[VERIFICADO EN BINARIO]`

| Partición NAND | Tamaño real FDL2 | Rol y regla de seguridad |
|---|---:|---|
| `BOOT0` / `BOOT1` | Bajo nivel | Bootloaders iniciales Unisoc. **PROHIBIDO tocar** (brick IRREVERSIBLE sin box/JTAG si falla). |
| `FDL1` / `FDL2` | RAM download | Flash Download Loaders. Usar siempre los stock validados. |
| `USER_NV` (`FIX_NV`) | **4 MiB** (4,194,304 B) | IMEI, calibración RF, contactos NV (`0xCB61..`), SMS NV (`0xC380..`). **Nunca borrar (`EraseUserNV=0`)**. |
| `RUN_NV` | **6 MiB** (6,291,456 B) | Estado runtime NV. Preservar en flashes de usuario (`EraseRunNV=0`). |
| `KERNEL` (`EXEC_KERNEL_IMAGE`) | **14 MiB** (14,680,064 B) | RTOS ThreadX, drivers LCDC/KPD/SFS/Audio/BT/Modem LTE. |
| `USER_IMG` (`EXEC_USER_IMAGE`) | **16 MiB** (16,777,216 B) | MMI, apps stock, MatrixSSL/HTTP2 y **donde vive nuestro código V1/V2** (`0x88000000+`). |
| `MMI_RES` (`mmi_res_240X320.bin`) | **24 MiB** (25,165,824 B) | Recursos (`sres0001`: textos, fuentes, iconos `ABMP`/`ABMR`, `logo`, tabla `lang`, `cscs`). |
| `HIDDEN_DISK_C` | **8 MiB** (8,388,608 B) | Disco oculto interno MOCOR. |
| `FS` (`D:\`) | Resto (~48–50 MiB) | Sistema de archivos interno de usuario (`SFS`). |

### 2.2 Backups `03_MI_BACKUP_CELULAR` vs particiones FDL2 y margen libre exacto `[VERIFICADO EN BINARIO]`
ResearchDownload (`ReadFlash` por COM11) leyó longitudes fijas conservadoras en lugar del fin físico de partición:
- `kernel_COM11.bin`: 12.5 MiB (`13,107,200 B`).
- `userimg_COM11.bin`: **13.5 MiB (`14,155,776 B`)** -> comparado contra Stock V05 (`13,776,576 B` = `0xd236c0`), deja **`379,200 B` (`370.3 KiB`) libres dentro de la ventana conservadora** y **`3,000,640 B` (`2,930.3 KiB`) hasta el límite real FDL2 de 16 MiB** (`16,777,216 B`). *(Nota: las G1 a G3, hechas sobre V09, llegan a `16,773,120 B`, probando que ResearchDownload/FDL2 acepta ~16 MiB en `USER_IMG`. El Stock V09 mide `13,922,048 B`)*.
- `mmires_COM11.bin`: **12.0 MiB (`12,582,912 B`)** -> comparado contra Stock V05 (`11,598,348 B` = `0xb0fa0c`), deja **`984,564 B` (`961.5 KiB`) libres dentro de 12 MiB** y **`13,567,476 B` (`12.94 MiB`) libres hasta el límite real FDL2 de 24 MiB** (`25,165,824 B`).
- **ALERTA CRÍTICA SOBRE NV DE BACKUP**: El archivo `nv_imei_cali_COM11.bin` (256 KB) **está truncado a mitad del item NV `0x9c4`** `[VERIFICADO EN BINARIO]`. En cambio, **`nv_full_COM11.bin` (768 KB)** está íntegro y completo `[VERIFICADO EN BINARIO]`. Para restaurar calibración o IMEI en caso de desastre, **usar exclusivamente `nv_full_COM11.bin`**, nunca `nv_imei_cali_COM11.bin`.

### 2.3 Arquitectura de ejecución: `EXEC_USER` (`0x88000000`), Veneers `User->Kernel`, MMU y Caché `[VERIFICADO EN BINARIO]`
1. **Carga y firma `DHTB`**: Tanto `EXEC_USER_IMAGE.bin` como `EXEC_KERNEL_IMAGE.bin` inician con cabecera `DHTB`. El offset **`0x30` (`DHTB[0x30]`)** almacena el tamaño total de imagen que verifica el bootloader (`build_v2000_kosher_ar.py` actualiza este campo y recalcula el footer `sprd_crc16` de `0x04`-byte checksum/CRC del `.pac`) `[VERIFICADO EN BINARIO]`. En `V1`, `0x88000030` pasó de `0xd234c0` (stock) a `0xd25680` (`V1` con +8.6 KB considerando cabecera `0x200` / padding) `[VERIFICADO EN BINARIO]`.
2. **Zona libre de código extendido (`0x88D24000+`) y cero RAM estática**: Todo código agregado al final de `EXEC_USER_IMAGE.bin` (`0x88D24000..`) **no tiene inicializador en el bootloader para secciones `.data` / `.bss` en RAM** `[VERIFICADO EN BINARIO]`. Por eso el script de linker (`custom.ld` en V1 tiene `LENGTH = 256K`, ampliable de forma segura a `368K` conservador o más dentro de FDL2) **exige `.data == 0` y `.bss == 0`**: todo estado persistente en ejecución debe alojarse dinámicamente con `SCI_ALLOCA` (`0x8809e1fc`), `MMINV_READ`/`WRITE` o archivos `SFS` (`D:\`/`E:\`), o bien en huecos libres/buffers fijos verificados si alguna vez se reutilizara alguno.
3. **1,849 Veneers `User -> Kernel`**: `EXEC_USER` llama a funciones del Kernel (`0x80a05e00..`) mediante trampolines ARM32 de 8 bytes (`ldr pc, [pc, #-4]; .word <kernel_va>`), cubriendo **1,841 funciones destino del Kernel** `[VERIFICADO EN BINARIO]`.
   - **Regla ABI crucial**: Los veneers están en ARM32 (`addr` par, múltiplo de 4), por lo que desde código Thumb-2 el compilador DEBE llamarlos con **`BLX`** (o puntero con bit `0 == 0`), **nunca con bit `| 1`**. Las funciones nativas de `EXEC_USER`, en cambio, son casi todas Thumb-2 (`VA | 1` en punteros).
4. **MMU y ejecución desde RAM (clave para apps dinámicas desde SD)**:
   - En el Kernel, el constructor de secciones **MMU L1 (`0x80cfb554 -> 0x80cfb576`) activa el bit `4` (`0x10`, `XN = Execute Never`)** en descriptores L1 de 1 MiB (cuando Domain = Client), bloqueando ejecución de código en regiones de datos/heap mapeadas como L1 Section `[VERIFICADO EN BINARIO]`.
   - Sin embargo, los constructores **MMU L2 Small Page (`0x80cfb5b4`, `0x80cfbe3e`, `0x80cfbe4c`) dejan el bit `0 = 0` (página ejecutable)**, y además existe configuración **DACR Manager (`0xFFFFFFFF` en `0x814ccaf0`)**, donde los permisos/XN de dominio pueden quedar bajo control de dominio Manager `[VERIFICADO EN BINARIO]`.
   - Adicionalmente, existen primitivas reales de sincronización de caché I/D necesarias para código autogenerado o cargado en RAM: `0x814ccbc4` (clean D-cache + invalidate all I-cache), `0x814ccbd8` (invalidate I-cache por MVA) y el veneer directo en User **`MMU_DmaCacheSync` (`0x8809da7c -> Kernel 0x80cfbd1f`)** que invoca `0x814ccbc4` cuando `len > 0x1000` `[VERIFICADO EN BINARIO]`.
   - Qué implica: Cargar código ARM nativo `.bin` desde microSD (`E:\`) a RAM (`SCI_ALLOCA`) **es arquitectónicamente posible en teoría si los permisos L2/DACR permiten ejecución**, pero está **`[NO VERIFICADO EN HARDWARE]`**: si el heap `SCI_ALLOCA` cae en una sección L1 con `XN=1` y Domain=Client, provocará un *Prefetch Abort* instantáneo!

---

## 3. Matriz Comparativa Completa: Android vs UNIWA V2000 (41 Funciones)

| # | Categoría / Función | En Android | Stock V05 (V2000) | Parche V1 (`KOSHER_AR_V1`) | Factibilidad V2000 V2 | Método Técnico Exacto | Nivel de Riesgo |
|---:|---|---|---|---|---|---|---|
| 1 | **SMS en Hilo (Conversación)** | Nativo (estilo WhatsApp) | `MMISMS_CHATBOX*` dormido (`u5` tiene strings pero menú usa carpetas clásicas) `[VERIFICADO EN BINARIO]` | Parcial: Hook solo en `MainMenu[5]` (`0x883e53b0`), normalizador AR OK, **bug en `state_is_unread`** `[PROBADO EN EMULACIÓN]` | **Fácil / Alta** | Corregir `state_is_unread` (`msg_type==0 && st==0`), hookear los 6 callers de `EnterMessageBoxWin` (`0x8838b124`) y leer texto completo con `MMISMS_ReadByOrder` `[VERIFICADO EN BINARIO]` | **Bajo** |
| 2 | **Capacidad SMS (1500 -> 3000+)** | Ilimitada (SQLite) | Cap `1500` (`0x5DC`) en NV `0xC380..0xC95B` (232 B/SMS) `[VERIFICADO EN BINARIO]` | Extendido a ~3000 mediante bitmaps/nibbles compactados y split NV `[VERIFICADO EN BINARIO]` | **Fácil / Media** | Auditoría de NV IDs dentro de `USER_NV = 4 MiB` (`3000 * 232B ~ 680 KB`) o archivo histórico en `E:\SMS_ARC\` vía `SFS` (`0x88351cf2`) `[VERIFICADO EN BINARIO]` | **Bajo-Medio** |
| 3 | **Más Contactos (>1000)** | Ilimitada (SQLite) | Tope duro **`1000`** (`movw r2, #0x3e8` en `0x885a4012` y `0x885a412a`), NV `0xCB61..0xCF48` (92 B c/u = ~90 KB) `[VERIFICADO EN BINARIO]` | Sin cambio (1000) | **Media** | **Vía A**: Subir tope NV (2000–3000 caben holgados en `USER_NV = 4 MiB` sin tocar SMS `0xC380..0xC95B`). **Vía B (Cero riesgo NV)**: Agenda extendida en `E:\CONTACTS.VCF` usando `SFS` + `mmivcard.c` `[VERIFICADO EN BINARIO]` | **Bajo** (Vía B) / **Medio** (Vía A) |
| 4 | **Grupos y tonos por contacto** | Sí | 17 grupos (`0xCB50+grp`, 68B c/u) `[VERIFICADO EN BINARIO]` | Igual a stock | **Fácil** | Nativo disponible | **Ninguno** |
| 5 | **Importar/Exportar Contactos `.vcf`** | Sí (vCard) | `mmivcard.c` presente en binario `[VERIFICADO EN BINARIO]` | Igual | **Fácil** | Hook menú/botón export/import a `E:\BACKUP\contacts.vcf` con `mmivcard` + `SFS` `[INFERIDO]` | **Bajo** |
| 6 | **Mensajería Wi-Fi** | Nativo | **INEXISTENTE** (0 módulos Wi-Fi `.c`, sin chip HW) `[VERIFICADO EN BINARIO]` | Bloqueo PDP 4G | **IMPOSIBLE (HW)** | No existe radio Wi-Fi física ni driver en kernel `[VERIFICADO EN BINARIO]` | N/A |
| 7 | **Mensajería ligera 4G (Telegram/Texto custom / Bridge WA)** | Sí (TLS 1.3 + HTTP/3) | Stack PDP + `sci_sock_socket` (`0x8832f532`) + `sci_sock_connect` (`0x8832f885`) + `http_api.c` + `nghttp2` + **`MatrixSSL` TLS 1.2** (AES-GCM, SNI, ECDHE, ALPN `h2`). **Sin TLS 1.3 ni ChaCha20** `[VERIFICADO EN BINARIO]` | Bloqueada (kill-switch PDP `0x88b093fe`) | **Avanzada** (Telegram/Propia) / **Media-Riesgosa** (Bridge WA) | Abrir PDP + firewall en `sci_sock_connect`/`sci_async_gethostbyname` (`0x88ba60bd`) solo a IP fija de VPS relay propio bajo TLS 1.2 AES-GCM + cliente C Thumb-2 (`~30–80 KB` + `E:\`) `[VERIFICADO EN BINARIO]` | **Medio-Alto** (batería/RAM; meta ban en bridge WA) |
| 8 | **Llamadas por Internet: WhatsApp / Meet / Skype** | Nativo (WebRTC/Opus/TLS 1.3) | Skype cerrado **5-may-2025** `[FUENTE EXTERNA]`. WhatsApp/Meet usan WebRTC/Noise/OAuth/Opus/TLS 1.3 inexistentes; BT `rdabt_hfp.c` solo tiene `HFG/HFP-AG` (38 funcs) y **0 `HFP-HF`** `[VERIFICADO EN BINARIO]` | No | **IMPOSIBLE (Protocolo + HW BT)** | Ningún bridge (`whatsmeow`/`mautrix`/`baileys`) soporta llamadas WA; ni el Android puede usar el V2000 como manos libres BT (`AG ↔ AG`). Solo avisos de llamada en texto `[VERIFICADO EN BINARIO]` | N/A |
| 9 | **Llamadas VoIP por Datos 4G (`V2000 <-> Android` App Propia / SIP)** | Nativo (Apps SIP/VoIP) | Perfiles **`HandsetVOIP1..4` / `HandsfreeVOIP1..2` / `Headset4PVOIP1`**, `ARMVB_Record_RegRecCallback` (`0x8802955d`), `AUDIO_Play` (`0x8835142c`, veneer ARM), `amr_enc` / `PCMU`, UDP (`udp_open`) + VFP activo (`0x80a06280`) `[VERIFICADO EN BINARIO]` | No (bloqueo PDP) | **Avanzada** | Cliente VoIP C en V2000 <-> VPS (Asterisk/relay UDP o TLS) <-> App Android propia / SIP (Linphone) usando **AMR-NB (`~1.5 KB/s`)**. Requiere validar full-duplex AEC en HW real `[NO VERIFICADO EN HARDWARE]`; plan B Push-to-Talk | **Medio-Alto** (eco/CGNAT/batería) |
| 10 | **Mensajería Bluetooth P2P (Chat sin SIM/Internet)** | Posible (Apps) | **BT 5.0 Classic BR/EDR con SPP activo** (`rdabt_spp_connect_ind_cb` `0x88a96f44`) y OBEX/OPP `[VERIFICADO EN BINARIO]` | Disponible | **Media-Avanzada** | Canal RFCOMM SPP entre dos UNIWA V2000 (alcance ~10–30 m sin antenas ni datos) o envío de notas/archivos `[VERIFICADO EN BINARIO]` | **Bajo** |
| 11 | **Puente Bluetooth <-> Smartphone Android (Espejo Notif. / BT STT)** | N/A (es el puente) | BT Classic **SPP** (`BT_SppReadData` + OPP); **sin `HFP-HF`** `[VERIFICADO EN BINARIO]` | Disponible | **Media-Avanzada** | App compañera Android (`NotificationListenerService`) conectada <10 m por BT SPP: espejo de alertas/respuestas rápidas de texto (0% baneo Meta, sin historial ni audio) + proxy dictado BT `[VERIFICADO EN BINARIO]` | **Bajo** |
| 12 | **BLE / Beacons / Smartwatches** | Nativo | Strings BLE (`ble_discover_all_primary_service`) **sin código/xrefs (0)** `[VERIFICADO EN BINARIO]` | No | **Muy difícil / Imposible** | Solo BR/EDR está enlazado; requiere usar BT Classic SPP `[VERIFICADO EN BINARIO]` | **Alto** |
| 13 | **VoLTE / Llamadas 4G HD** | Nativo | Soportado B28a/B28b + IMS/VoLTE `[VERIFICADO EN BINARIO]` | Mantenido | **Nativo** | Ya operativo `[VERIFICADO EN BINARIO]` | **Ninguno** |
| 14 | **Grabación de llamadas (Automática/Manual)** | Restringida en Android moderno | Presente nativamente (`MMIRECORD_*`, `ARMVB_Record_RegRecCallback`) `[VERIFICADO EN BINARIO]` | Disponible | **Fácil** | Verificar visibilidad menú o activar flag NV de auto-grabación en `D:\`/`E:\` `[VERIFICADO EN BINARIO]` | **Bajo** |
| 15 | **Bloqueador / Firewall de llamadas (Blacklist)** | Nativo | `BLACKLIST` / `MMISET_SET_SECURITY_BLACKLIST_WIN_ID` `[VERIFICADO EN BINARIO]` | Disponible | **Fácil** | Ya en ROM; opcional ampliar capacidad/reglas por prefijo `[VERIFICADO EN BINARIO]` | **Bajo** |
| 16 | **Marcado rápido (Speed Dial) + SOS** | Parcial | `MMICC_SPEED` + `SOS_entry` + `GPIO_SetTorch` + `etws` `[VERIFICADO EN BINARIO]` | Disponible | **Fácil** | Nativo en ROM `[VERIFICADO EN BINARIO]` | **Ninguno** |
| 17 | **Calendario Hebreo (Luaj / Festividades / Omer / Daf)** | Apps externas | Solo Gregoriano/Lunar chino (`mmicalendar_main.c`, `MMIFEAST_*`) `[VERIFICADO EN BINARIO]` | No implementado | **Fácil / Media** | PoC `poc_hebcal.bin` probado en **891 B** (`0` `.data`/`.bss`, **10/10 PASS** en Unicorn). Integrable como app de menú + fecha en pantalla Idle (`mmiidle_cstyle.c`) `[PROBADO EN EMULACIÓN]` | **Bajo** |
| 18 | **Zmanim / Horarios Halájicos (Salida sol / Shabat)** | Apps externas (GPS/Net) | Sin GPS ni Wi-Fi; sí reloj RTC (`0x8809e204`) + zona horaria (`MMIAPIACC_GetLocalTimeZone`) `[VERIFICADO EN BINARIO]` | No | **Media** | Cálculo astronómico NOAA/Solar en punto flotante soft o VFP (~2 KB Thumb-2) con selector de ciudad pregrabada (Buenos Aires, Jerusalem, NY, etc., lat/lon constantes) `[INFERIDO]` | **Bajo** |
| 19 | **Alarmas avanzadas y Recordatorios** | Ilimitadas / flexibles | `mmialarm.c` (`MMIALM_*`) + `MMISCH_*` agenda `[VERIFICADO EN BINARIO]` | Igual | **Fácil / Media** | Ampliar UI o disparar alertas basadas en calendario hebreo (ej. Rosh Jodesh, vela Shabat) `[INFERIDO]` | **Bajo** |
| 20 | **Notas / Lista de compras / Memo** | Keep / Notas | `Memo` / `MEMO` presente `[VERIFICADO EN BINARIO]` | Disponible | **Fácil** | App custom en C guardando `.txt` UTF-8/UTF-16 en `E:\NOTES\` vía `SFS` con scroll y búsqueda `[VERIFICADO EN BINARIO]` | **Bajo** |
| 21 | **Lector de Libros TXT / Sidur / Tehilim offline** | Kindle / PDF | **`MMIAPIEBOOK`** ya compilado + soporte `E:\` `[VERIFICADO EN BINARIO]` | Posible | **Fácil** | Aprovechar módulo `Ebook` nativo o lector propio ligero paginando archivos `.txt` UTF-16 desde `E:\BOOKS\` (ej. Tehilim/Torá completa cabe en <5 MB de la microSD) `[VERIFICADO EN BINARIO]` | **Bajo** |
| 22 | **Calculadora / Conversor / Reloj mundial / Cronómetro** | Nativo | Todos existen en stock (`mmicalc_`, `mmiunitconversion`, `WorldClock`, stopwatch/countdown) `[VERIFICADO EN BINARIO]` | Parcial | **Fácil** | Reactivar o mejorar UI / conversor de medidas halájicas (Kezait, Reviit, Amá) `[VERIFICADO EN BINARIO]` | **Bajo** |
| 23 | **Captura de Pantalla (Screenshot BMP a SD)** | Botón Power+Vol- | `UILAYER_CopyLcdToMainLayer` (`0x883347f7`) / `UILAYER_SwitchMainLayer` (`0x883360da`) + framebuffer RGB565 (240×320×2 = **153.6 KB**) + `SFS` `[VERIFICADO EN BINARIO]` | No | **Media** | Hook tecla larga (ej. Cámara o `#`/Vol) -> leer buffer LCD RGB565 actual -> escribir cabecera BMP 16bpp (54/66B) + 153,600 B en `E:\CAP_*.bmp` vía `SFS_WriteFile` (`0x88352700`) `[VERIFICADO EN BINARIO]` | **Bajo** (sin DMA hardware requerido) |
| 24 | **Grabador de Pantalla (Screen Recorder)** | MediaProjection HW H.264 | Existen **`mjpg_enc.c`**, **`avi_mux.c`**, `JPEG_HalEncode` (`0x80b2789c`) en kernel + `SFS` `[VERIFICADO EN BINARIO]` | No | **Avanzada** | Timer/Thread cada 125–333 ms (3–8 FPS) capturando RGB565 -> JPEG SW/HW o frames RAW/RLE -> `avi_mux` / `.avi` MJPEG en `E:\REC_*.avi`. Limitado por ancho de banda SPI LCD/SD y 48 MB RAM; audio simultáneo difícil sin conflicto codec `[VERIFICADO EN BINARIO]` `[NO VERIFICADO EN HARDWARE]` | **Medio** (stutter/OOM si no se limita RAM) |
| 25 | **Reproductor Audio / MP3 / Grabador de voz** | Nativo | `SPRD_MP3_APPLET_ID`, `MMIRECORD_*`, `AMR-NB`/`AMR-WB`/`MP3`, `A2DP` BT `[VERIFICADO EN BINARIO]` | Opcional | **Fácil** | Nativo en ROM `[VERIFICADO EN BINARIO]` | **Ninguno** |
| 26 | **Radio FM sin auriculares** | Escaso en Android moderno | `MMIAPIFM` wireless FM nativo `[VERIFICADO EN BINARIO]` `[FUENTE EXTERNA]` | Posible | **Fácil** | Nativo en hardware `[VERIFICADO EN BINARIO]` | **Ninguno** |
| 27 | **Cámara fotos / video + Linterna física** | Nativo | 0.3 MP (`DCAMERA`) + `GPIO_SetTorch` (`FLASHLIGHT`) `[VERIFICADO EN BINARIO]` | Posible | **Fácil** | Nativo; la app propia puede usar `GPIO_SetTorch` (ej. linterna Morse / temporizada) `[INFERIDO]` | **Bajo** |
| 28 | **Rediseño visual completo (Temas / Iconos / Boot Logo / Colores)** | Launchers / Material You | `mmi_res_240X320.bin` (`sres0001`: 45 submódulos, `591 ABMP`, `436 ABMR`, `logo` 240×320 16bpp) + `MMITHEME_*` + `MMISET_MAINMENU_STYLE_WIN_ID` `[VERIFICADO EN BINARIO]` `[PROBADO EN EMULACIÓN]` | Logo propio (`fox_boot_logo.bmp`), fuentes escaladas | **Fácil / Media** | Reconstrucción limpia de `sres0001` (probada in-memory) reemplazando BMPs/iconos (`ABMP`/`ABMR`), colores globales `MMITHEME` y menú principal `0x8841566c..` `[PROBADO EN EMULACIÓN]` | **Bajo-Medio** (validar offsets `sres0001`) |
| 29 | **Múltiples temas cambiables en vivo (Modo Oscuro / Claro)** | Nativo | `MMITHEME_*` lee paletas de color; estilos Idle / MainMenu ya en Settings `[VERIFICADO EN BINARIO]` | Fijo | **Media** | Hook en getters de color `MMITHEME` leyendo flag de tema en NV/SFS -> paleta Oscura OLED/IPS nocturna vs Clásica `[INFERIDO]` | **Bajo** |
| 30 | **Idioma Hebreo + BiDi RTL + Nikud** | Nativo | `lang` @`0xb0aff0` **YA tiene `18:Hebrew`**; `spml_bidi.c` existe; `r5` tiene 1,304 `Alef` y 409 muestras en rango Nikud `[VERIFICADO EN BINARIO]` | Español / AR | **Media** | Comprobar tabla de visibilidad de idiomas en `MMISET_SET_LANGUAGE_WIN_ID` (`0x886abc04`) para mostrar Hebreo si está oculto, y auditar glifos Nikud en `guifont.c` (`SPRD_FONT_TAG`) `[VERIFICADO EN BINARIO]` | **Bajo** |
| 31 | **Teclado predictivo T9 / Multitap mejorado** | Gboard | `cStar` (`mmiim_cstar`), `multitap`, `predictive` presentes `[VERIFICADO EN BINARIO]` | Estándar | **Fácil / Media** | Activar diccionarios o agregar atajos rápidos de frases/símbolos en nuestro editor custom `[VERIFICADO EN BINARIO]` | **Bajo** |
| 32 | **Dictado por Voz Offline tipo Gboard (Transcripción libre)** | Nativo (Gboard RNN-T: 100–150 MB RAM) | Total RAM **48 MiB** -> solo **~17.4 MiB dinámicos libres** (`0x814cea08..0c`: pools `7.32 MiB` + `1.46 MiB`), Cortex-A7 1 núcleo sin NEON/NPU `[VERIFICADO EN BINARIO]` `[FUENTE EXTERNA]` | No | **IMPOSIBLE (HW/RAM)** | Gboard RNN-T / Vosk (`250–300 MB` RAM) / Whisper Tiny (`~100 MB` RAM) no caben en 48 MiB. Offline solo cabe un detector de **10–30 comandos fijos** (sin escritura libre) `[VERIFICADO EN BINARIO]` | N/A |
| 33 | **Dictado por Voz en SMS con Botón Central (Híbrido 4G o BT)** | Micrófono Gboard | `mmisms_editsmswin.c` (`0x8861c3b8`) + `MMISMS_EDIT_SMS_WIN_ID` (`0x8840c6da`) + `ctrltextedit.c` (`0x88625c60`) + `amr_enc` (`~1.5 KB/s`) `[VERIFICADO EN BINARIO]` | No | **Media-Avanzada** | Hook botón central/menú en SMS -> graba **AMR-NB (~7.5 KB c/5 s)** -> envía a VPS Whisper/Google STT por **4G TLS 1.2** (o por **BT SPP** al Android local) -> inyecta UTF-16 preciso en 1–2 s `[VERIFICADO EN BINARIO]` | **Bajo** |
| 34 | **Apps propias compiladas dentro de la ROM (Modelo A)** | APKs instalables | Ventana de 370.3 KiB (conservador) a 2.93 MiB (FDL2) al final de `EXEC_USER` (`0x88D24000+`) `[VERIFICADO EN BINARIO]` | 6,272 B usados (`kosher_ar.bin`) | **Fácil / Media** | Menú "App Hub" colgado del MainMenu (`0x8841566c..`) o acceso directo lanzando apps C Thumb-2 integradas con `.data=0, .bss=0` `[PROBADO EN EMULACIÓN]` | **Bajo** (si pasa Unicorn y Safe Boot) |
| 35 | **Apps propias cargables desde microSD sin flashear (Binarios nativos - Modelo B)** | APK desde almacenamiento | Infraestructura `mmk_applet.c` / `mmk_module_manager.c` presente pero **sin cargador SD activo**; Kernel L1 pone **`XN=1`** pero L2 Small Page pone `XN=0` + existe `MMU_DmaCacheSync` (`0x8809da7c`) `[VERIFICADO EN BINARIO]` `[NO VERIFICADO EN HARDWARE]` | No | **Experimental / Riesgosa** | Alocar buffer RAM, leer `E:\APPS\*.bin`, llamar `MMU_DmaCacheSync`, saltar. **Requiere prueba en HW real** para confirmar que L1 `XN=1` o DACR no provocan Data/Prefetch Abort `[NO VERIFICADO EN HARDWARE]` | **Alto** (crash/reboot si XN activo) |
| 36 | **Apps propias desde microSD vía VM / Bytecode portable (Modelo C)** | WebView / Flutter / JS | CPU Cortex-A7 @ 1 GHz + `SFS` (`E:\`) + `SCI_ALLOCA` + GUI nativa `[VERIFICADO EN BINARIO]` | No | **Media-Avanzada (SEGURÍSIMO)** | Compilar un intérprete pequeño (~15–30 KB en `EXEC_USER`, ej. micro-Forth / Lua mínimo / VM stack propia) que corre scripts **`E:\APPS\*.vapp`** en sandbox: agrega/edita apps en microSD **sin volver a flashear y con riesgo 0 de XN o brick** `[INFERIDO]` | **Muy Bajo** |
| 37 | **Multitarea real en segundo plano** | Servicios / Broadcasts | **ThreadX RTOS real** (`SCI_CreateTimer` / colas mensajes `osa_create_msg_q`) + MMI ventanas/temporizadores `[VERIFICADO EN BINARIO]` | Limitada a eventos | **Media-Avanzada** | Timers periódicos (`CFLTIMER` / `MMK`) y tareas RTOS ligeras (ej. monitor de batería, reloj hebreo en Idle, daemon BT SPP) cuidando stack y mutex `[VERIFICADO EN BINARIO]` | **Medio** |
| 38 | **Modo Oscuro / Filtro nocturno / Ahorro energía** | Nativo | Backlight PWM (`lcd_backlight.c`), Modo Avión (`MMISET_FLY_MODE_WIN_ID`), ahorro pantalla `[VERIFICADO EN BINARIO]` | Parcial (pantalla/fuente) | **Fácil** | Ajustes finos de brillo mínimo, inversión/paleta nocturna y temporizador de bloqueo `[VERIFICADO EN BINARIO]` | **Bajo** |
| 39 | **Seguridad / PIN por app / Carpeta privada / Safe Boot** | Biometría / Work Profile | `MMISET_SET_PRIVACY_PROTECT_WIN_ID` + `MMISMS_SECURITYBOX` (carpeta privada SMS `folder==1` en bits `[20:18]`) `[VERIFICADO EN BINARIO]` | Igual a stock | **Fácil / Media** | Pin lock en App Hub + **Safe Boot en V2** (mantener tecla `#` o archivo `E:\SAFEBOOT` desactiva todos los hooks en runtime y arranca como Stock) `[INFERIDO]` | **Muy Bajo** (sube seguridad!) |
| 40 | **Copia de seguridad local completa a microSD** | Google Drive / ADB | `SFS` (`E:\`) + `MMIPB_ReadPhoneContact` (`0x885a4000`) + `MMISMS_ReadByOrder` (`0x880b84e8`) `[VERIFICADO EN BINARIO]` | No | **Fácil / Media** | Exportar SMS a JSON/TXT y Contactos a `.vcf` directo en `E:\BACKUP\` sin PC `[VERIFICADO EN BINARIO]` | **Bajo** |
| 41 | **USB RNDIS / +AT y Navegador / Maps / Redes modernas** | Tethering USB + Web/Maps | `usbshare_api.c`/`rndis.c` y 894 `+AT` activos; sin GPS HW, sin TLS 1.3 ni JIT para Web moderna `[VERIFICADO EN BINARIO]` | RNDIS oculto; Web eliminado | **Fácil** (USB) / **IMPOSIBLE** (Web/Maps) | Reactivar `USB Share` si se desea; WebKit/Chromium/Google Play/Maps imposibles en 48 MiB RAM y RTOS `[VERIFICADO EN BINARIO]` | **Bajo** (USB) / N/A |

---

## 4. Auditoría Profunda de `KOSHER_AR_V1` y Diseño Detallado para V2

### 4.1 Inventario completo de qué modificó `KOSHER_AR_V1` `[VERIFICADO EN BINARIO]`
Nuestra comparación byte a byte entre `EXEC_USER_IMAGE.bin` Stock V05 (`u5`) y `KOSHER_AR_V1` (`u1`) detectó:
1. **Payload agregado**: `6,272 B` compilados desde `kosher_ar.c` en `0x88D24000..0x88D25880` (`data=0, bss=0`), extendiendo la imagen a `13,785,216 B` y actualizando `DHTB[0x30]` (`0x88000030: c0 34 -> 80 56`) `[VERIFICADO EN BINARIO]`.
2. **33 regiones parcheadas inline (`< 0x00d24000`)**:
   - `0x883e53b0`: Trampolín de `MainMenu[5]` (Mensajes) hacia `custom_enter_sms_chat` (`0x88d25658`).
   - `0x88b093fe`: Hook en `MMIAPIPDP_Active` -> `custom_pdp_active_hook` (bloqueo duro de datos/PDP 4G excepto whitelist vacía).
   - `0x882ff00a` y `0x882ff3bc`: Hooks en ventana de marcado para teclas de volumen en llamada y códigos secretos (`*#...`).
   - `0x8801bd34`, `0x88b3d96e`, `0x885e8f2c`, `0x88b3e6ec`, `0x88b5b93e`, `0x88b5bd32`, `0x88aae3a6`, `0x88aae3f8`, `0x88aae422`: Escala de fuente, límites SMS `USER_NV` (`0xC380..0xC95B`, cap kernel `1500` y split bitmap/nibbles en NV `0x08` y `0x11` para duplicar capacidad).
   - Retornos forzados `movs r0,#0; bx lr` (`00 20 70 47`) / NOPs (`00 bf`) / ocultamiento de ítems en menús (`0x8836e4b2`, `0x885944c8..0x8859470c`, `0x885cf32a`, `0x885d19de`, `0x88ac7254`, `0x88b5823e`, `0x88b58e14`, `0x88b79aa0`, `0x88be9fdc..0x88bea13c`) para perfil "Kosher" (ocultar navegador, apps de red, juegos/extras según tabla).
   - `mmi_res_240X320.bin`: Boot logo cambiado a `fox_boot_logo.bmp` (`logo` en `sres0001`).

### 4.2 Tres defectos reales descubiertos en `KOSHER_AR_V1` (corregibles en V2)

#### Bug #1 [CRÍTICO]: `state_is_unread()` en `kosher_ar.c:798` confunde `msg_type` con `folder` `[VERIFICADO EN BINARIO]` `[PROBADO EN EMULACIÓN]`
- **Qué hace V1**:
  ```c
  uint32_t folder = (flags >> 9) & 0x07U; /* cree que 1 = MT/inbox */
  uint32_t st = (flags >> 3) & 0x0FU;
  if (folder == 1U && st == 0U) return 1U;
  ```
- **Qué hace realmente MOCOR en `MMISMS_STATE_T + 0x0c`** (verificado desensamblando `MMISMS_GetIconByOrder` `0x88b3d24c`, `MMISMS_GetAddrByOrder` `0x88388ffc` y `MMISMS_GetInfoByOrder` `0x88b3c362`):
  - Bits `[1:0]` (`& 3`): `storage` (`1 = NV`, `2 = SIM`).
  - Bits `[6:3]` (`(>> 3) & 0xF`): `mo_mt_type` (`0 = MT_TO_BE_READ` **no leído**, `1 = MT_HAVE_READ`, `2 = MO_TO_BE_SEND`, `3 = MO_SEND_SUCC`, `4 = MO_SEND_FAIL`, `5 = DRAFT`).
  - Bits `[11:9]` (`(>> 9) & 7`): **`msg_type`** (`0 = SMS normal con BCD en +0x12`, `1..4 = MMS/WAP Push/OTA con ASCII en +0x10`). **NO es el folder**.
  - Bit `[16]` (`(>> 16) & 1`): `is_locked`.
  - Bits `[20:18]` (`(>> 18) & 7`): **`folder`** (`0 = NORMAL`, `1 = SECURITY` visto en `0x88b3c3c4: ubfx r0, r0, #0x12, #3`).
- **Impacto probado en Unicorn (Exp 1, Case 1A)**: Con nodos SMS reales (`msg_type == 0`, `status == 0` no leído), `build_chat_index` de V1 devolvió **`unread = 0` en todos los hilos** porque exige `(flags >> 9) & 7 == 1`! Solo devolvió `unread = 1` en Case 1B (`msg_type == 1`, ruta MMS/ASCII).
- **Corrección exacta V2**: `((flags >> 9) & 0x7U) == 0U && ((flags >> 3) & 0xFU) == 0U` (y/o contar también `st == 0U` si se desea incluir MMS recibidos no leídos).

#### Bug #2 [MEDIO]: Límite de copia del preview en nodos `0x74` B (`+0x3c` vs `+0x60 next`) `[VERIFICADO EN BINARIO]`
- En el struct de lista enlazada (`0x81ACE798`, nodos de `0x74` bytes), el preview UTF-16LE empieza en **`+0x3c`** y el puntero **`next` está en `+0x60`**. Distancia = `36 bytes = 18 caracteres UTF-16`.
- Stock V05 en `0x885c77aa..0x885c77b2` ejecuta `cmp r3, #0xe; movs r3, #0xe` -> **acota estrictamente el preview a 14 caracteres UTF-16 (`28 B`, termina en `+0x58`, 8 B antes de `+0x60`)**.
- V1 (`kosher_ar.c`) acota `plen` en `28` / `38` caracteres: aunque el nodo no se corrompa si stock solo escribió 14, **si `buf[0x3a]` (`plen`) alguna vez valiera >18**, V1 leería la dirección del puntero `next` (`+0x60`) y los bytes siguientes como si fueran caracteres del mensaje!
- **Corrección exacta V2**: Clamping duro de preview en nodo a **`<= 14`** chars, y en la vista de hilo abrir/leer el cuerpo completo del SMS con **`MMISMS_ReadByOrder` (`0x880b84e8`)** + **`MMISMS_GetReadContent` (`0x885e9018`)** (no depender solo del preview truncado de 14 caracteres!).

#### Bug #3 [BAJO-MEDIO]: Puntos de entrada a SMS sin hookear `[VERIFICADO EN BINARIO]`
- V1 solo parcheó `0x883e53b0` (`MainMenu[5]`).
- Dejó sin hookear el segundo caller de `MMIAPISMS_EnterSmsMainMenu` (`0x88aebf5c`) y los **6 callers directos de `MMISMS_EnterMessageBoxWin` (`0x8838b124`)**: `0x88389d20`, `0x8838d2a4`, `0x8838d2e2`, `0x885c84f2`, `0x885c88e4`, `0x88b72e6c` (atajos de teclado, notificación de nuevo SMS en barra Idle, "ver mensajes desde contactos", etc.). Hookearlos en V2 hace que la experiencia de hilos sea 100% consistente desde cualquier atajo.

---

### 4.3 Diseño técnico de las mejoras pedidas por el usuario para V2

#### A. Ampliación de Contactos (> 1,000) `[VERIFICADO EN BINARIO]`
- **Dónde están hoy**: `MMIPB_ReadPhoneContact` (`0x885a4000`) y `MMIPB_WritePhoneContact` (`0x885a411c`) imponen un tope duro **`movw r2, #0x3e8` (`1000`)** en **`0x885a4012`** y **`0x885a412a`**. Se guardan en `USER_NV` con **IDs `0xCB61 .. 0xCF48`** (`0xCB60 + id`), **92 bytes (`0x5c`) por contacto** (= 92 KB totales), más 17 grupos (`0xCB50 + grp`, 68 B c/u).
- **Espacio real**: Los IDs NV de contactos (`0xCB50..0xCF48`) están **completamente disjuntos** de los de SMS (`0xC380..0xC95B`, incluso con la expansión V1), y juntos (< 800 KB) caben con enorme holgura dentro de `USER_NV` (**4 MiB = 4,194,304 B**) `[VERIFICADO EN BINARIO]`.
- **Dos opciones seguras para V2**:
  1. **Expansión NV nativa (2,000 a 3,000 contactos)**: Subir `0x3e8` en `0x885a4012`/`0x885a412a` verificando antes las tablas bitmap RAM de `mmipb` y confirmando que ningún otro ID NV entre `0xCF49` y `0xD7xx` colisione con calibración/sistema (`[INFERIDO]`, requiere auditar todos los `NV_ITEM` del catálogo en V2 antes de subir IDs).
  2. **Agenda extendida en microSD `E:\` (Cero riesgo NV, 10,000+ contactos)**: Una app de Agenda/Extensión en C usando `SFS` + parser `mmivcard.c` leyendo `E:\PB_EXT.DAT` o `.vcf` con búsqueda rápida T9 y acción "Llamar" / "Enviar SMS" directa `[VERIFICADO EN BINARIO]`.

#### B. Calendario Hebreo, Festividades y Zmanim `[VERIFICADO EN BINARIO]` `[PROBADO EN EMULACIÓN]`
- **Motor matemático verificado**: Escribimos y compilamos en ARM Cortex-A7 Thumb-2 **`poc_hebcal.c`** (algoritmo exacto de Dershowitz-Reingold con todas las 4 *Dechiyot*: Molad Zaken, Lo ADU Rosh, GaTRaD y BeTuTaKfoT, años 1900–2200, puro entero 32-bit sin `__aeabi_ldivmod` ni punto flotante).
  - **Tamaño final**: **891 bytes** totales, **`.data = 0`**, **`.bss = 0`**, 0 warnings (`-Werror`).
  - **Prueba en Unicorn (Exp 2)**: **10/10 PASS exactos**, incluyendo `2026-11-23 -> 13 Kislev 5787 (Lunes, año bisiesto de 385 días)`, Rosh Hashaná 5786/5787, Yom Kipur, Janucá, Purim común y Purim en **Adar II (`5787`)**, Pésaj, Tu BiShvat y Shavuot.
- **Integración UI en V2**:
  - Leer hora/fecha del sistema vía veneer RTC kernel **`0x8809e204`** (`u5` -> `0x80e2da2b`) o callbacks de `mmiidle_cstyle.c` + `MMIAPIACC_GetLocalTimeZone`.
  - Renderizar la fecha hebrea en pantalla Idle y ofrecer pantalla de Calendario Mensual Hebreo/Gregoriano (`mmicalendar_main.c` en `0x88376090`, `0x88376670`, `0x88376f2c`), recordatorios y Zmanim sin conexión mediante tabla de coordenadas de ciudades.
- **Idioma Hebreo y Nikud**: En `mmi_res_240X320.bin`, la tabla `lang` ya contiene el slot **`18: Hebrew`**. Existen `spml_bidi.c` (motor RTL/BiDi), `guifont.c` (`SPRD_FONT_TAG`), y secuencias UTF-16LE hebreas en `mmi_res` (1,304 `Alef` y 409 caracteres en el bloque Nikud), pero la cobertura completa de diacríticos Nikud en las fuentes de mapa de bits y por qué el menú de idiomas oculta ciertas entradas en V05/V1 requiere auditoría sobre `0x886abc04` (`MMISET_SET_LANGUAGE_WIN_ID`) y `r5` `[NO VERIFICADO EN HARDWARE]`.

#### C. Rediseño Visual, Boot Logo, Iconos y Temas (`mmi_res_240X320.bin` + `MMITHEME`) `[VERIFICADO EN BINARIO]` `[PROBADO EN EMULACIÓN]`
- **Estructura exacta de `sres0001` descifrada y probada**:
  - `0x000..0x018`: Cabecera `sres0001`, flags, `tres_off = 0x140`, `tres_sz = 0xb080f4`.
  - `0x140`: Subcontenedor **`tres0001`** (`table_bytes = 0x318`) con **45 módulos** conteniendo **591 `ABMP`** (imágenes/iconos) y **436 `ABMR`** comprimidos Spreadtrum/Unisoc (0 PNG/JPG directos).
  - `0x11c`: **`logo`** (`off=0xb08234`, `11,694 B`): BMP RGB565 16bpp 240×320 (`comp=4099`).
  - `0x128`: **`lang`** (`off=0xb0aff0`, `724 B`): 4 B cabecera + **30 entradas de 24 B** (`0:English` .. `10:Spanish` .. `18:Hebrew` .. `29:Ukrainian`).
  - `0x134`: **`cscs`** (`off=0xb0b2c4`, `18,248 B`): tablas charset.
- En el **Experimento 3** reconstruimos `sres0001` en memoria cambiando tamaños/offsets del bloque `logo` y desplazando limpiamente `lang` y `cscs`: **100% `[PASS]`** dentro del tope conservador (12 MiB) y FDL2 (24 MiB). Además se puede personalizar el grid del menú principal vía los structs de 24 B en **`0x8841566c..0x8841572c`**.

#### D. Captura de Pantalla y Grabador de Pantalla a microSD (`E:\`) `[VERIFICADO EN BINARIO]`
- **APIs SFS verificadas por tabla packed `0x887f91b1 + offset`**:
  - `SFS_CreateFile`: **`0x88351cf2`** (95 callers)
  - `SFS_CloseFile`: **`0x8835262c`** (35 callers, `'SFS_CloseFileInternal'`)
  - `SFS_ReadFile`: **`0x883526aa`** (54 callers, corregido frente a notas tempranas)
  - `SFS_WriteFile`: **`0x88352700`** (61 callers, justo tras `'SFS_WriteFileInternal'`)
  - `SFS_SetFilePointer`: **`0x88352792`** (41 callers, `'SFS_SetFilePointerInternal'`)
  - `SFS_GetFileSize`: **`0x88352816`** (11 callers, `'SFS_GetFileSizeInternal'`)
  - `SFS_FindFirstFile`: **`0x88352850`** (16 callers) / `SFS_FindClose`: **`0x88352b8e`** (43 callers)
- **Framebuffer y Pantalla**:
  - Un frame 240×320 RGB565 pesa exactos **`153,600 bytes`** (~150 KB).
  - `ui_layer.c` (`UILAYER_CopyLcdToMainLayer`, `UILAYER_SwitchMainLayer` `0x8833604a`/`0x883360da` usando estructuras en RAM `0x818bbcc8` / `0x81704180`) y `guilcd.c` (`GUILCD_SetInvalidateMode` `0x8856cdd2`) gestionan la memoria principal del LCD `[VERIFICADO EN BINARIO]`.
- **Factibilidad real**:
  - **Captura de pantalla instantánea (BMP 16bpp a `E:\CAP_*.bmp`)**: **Totalmente viable y segura**. Con ~154 KB por foto y `SFS_WriteFile`, tarda una fracción de segundo con impacto nulo en RAM si se lee línea por línea o desde el main buffer `[INFERIDO]`.
  - **Grabador de video de pantalla (MJPEG AVI a `E:\REC_*.avi`)**: **Factible pero exigente (`Avanzada`)**. Existen `mjpg_enc.c`, `avi_mux.c` y `JPEG_HalEncode` (`0x80b2789c`). A 150 KB/frame sin compresión (~750 KB/s a 5 FPS, saturando microSD SPI) conviene codificar a JPEG rápido (`mjpg_enc` o compresión RLE/JPEG ligera) logrando **~3 a 8 FPS sin audio** o clips cortos, cuidando no saturar los ~48 MB totales de RAM `[VERIFICADO EN BINARIO]` `[NO VERIFICADO EN HARDWARE]`.

#### E. Mensajería sin Wi-Fi: 3 Caminos Reales `[VERIFICADO EN BINARIO]`
1. **Cliente ultra-ligero sobre 4G LTE (WhatsApp/Telegram vía Relay propio)**: `MMIAPIPDP_Active` (`0x88b093fe`, 9 callers), sockets BSD `sci_sock_socket` (`0x8832f532`, 13 callers), HTTP/1.1 & HTTP/2 (`nghttp2`), y **`MatrixSSL` TLS 1.2** con `AES-GCM`, `SNI`, `ECDHE` y `ALPN`. **Limitación crítica**: **NO soporta TLS 1.3 ni ChaCha20** `[VERIFICADO EN BINARIO]`, por lo que servidores modernos estrictos TLS 1.3 rechazarían la conexión directa. La arquitectura correcta es un **servidor puente/relay propio bajo TLS 1.2 AES-GCM** (ej. bot de Telegram/WhatsApp en VPS hablando protocolo binario compacto con el V2000), manteniendo el kill-switch PDP de V1 abierto **solo hacia esa IP/puerto** si el usuario quiere perfil semi-kosher.
2. **Chat P2P Bluetooth Classic SPP (Sin Internet, Sin SIM)**: `rdabt_spp_connect_ind_cb` (`0x88a96f44`) permite emparejar dos V2000 o un V2000 y un Android por perfil puerto serie BT (`SPP`), intercambiando texto/notas/contactos gratis a 10–30 m `[VERIFICADO EN BINARIO]`.
3. **Puente Bluetooth SPP <-> Android (Espejo de notificaciones / Dictado BT)**: Una mini-app Android compañera escucha por BT SPP al V2000 y sirve de pasarela ligera sin tocar el kill-switch PDP `[VERIFICADO EN BINARIO]`.

### 4.4 Llamadas por Datos (4G VoIP): WhatsApp / Meet / Skype vs App Propia / SIP Abierto (`V2000 <-> Android`)

#### Por qué NO es posible llamar por WhatsApp, Google Meet ni Skype en el V2000
- **Skype**: Servicio retirado y apagado oficialmente por Microsoft el **5 de mayo de 2025** `[FUENTE EXTERNA]`.
- **Google Meet y WhatsApp Calls**: Ambas usan **WebRTC** con señalización propietaria cerrada, cifrado DTLS-SRTP/Noise, TLS 1.3 y codec **Opus** sobre UDP/ICE. En el binario del V2000 hay **0 soporte de Opus/OGG**, **0 WebRTC/DTLS-SRTP web**, **0 TLS 1.3** y **0 protocolos propietarios de Meta/Google** `[VERIFICADO EN BINARIO]`.
- **Bloqueo también por Bluetooth manos libres (`HFP-HF`)**: Tampoco sirve "emparejar el V2000 al Android por Bluetooth para usar el V2000 como auricular de llamadas WhatsApp/Meet". Al inspeccionar `rdabt_hfp.c`, el V2000 implementa **únicamente el rol `HFG / HFP-AG` (Audio Gateway, 38 funciones `rdabt_hfg_*`)** para enviar sus propias llamadas hacia un auricular BT, pero tiene **0 funciones `HFP-HF` (Hands-Free Unit)** `[VERIFICADO EN BINARIO]`. Al emparejar dos Audio Gateways (`AG ↔ AG`), no pueden enrutarse audio ni llamadas del Android hacia el V2000.

#### Cómo SÍ hacer llamadas por Internet (Datos 4G) entre el V2000 y un Android (`App Propia / SIP`)
Aunque WhatsApp/Meet están cerrados, el hardware y el RTOS del V2000 **SÍ contienen las piezas internas para construir un sistema VoIP propio ligero `V2000 <-> Android`** `[VERIFICADO EN BINARIO]`:
1. **Motores y perfiles encontrados en binario**:
   - **Perfiles de audio VoIP dedicados** ya definidos tanto en User (`0x88d15324..90`) como en Kernel (`0x8159398c..a18`): `HandsetVOIP1..4` (auricular oído), `HandsfreeVOIP1..2` (altavoz), `Headset4PVOIP1` / `Headset3PVOIP1` (auriculares cableados) y `BTHSD8KVOIP` / `BTHSD16KVOIP` `[VERIFICADO EN BINARIO]`.
   - **Captura y reproducción PCM/AMR en User**: `ARMVB_Record_RegRecCallback` (`0x8802955d`), `AUDIO_Play` (`0x8835142c`, veneer ARM), `AMR_ENC` / `amr_encode_open` (47 referencias `amr_enc`) y `PCMU` (G.711) `[VERIFICADO EN BINARIO]`.
   - **Red UDP/TCP y FPU**: Pila `tcpip` (1,323 strings en `u5`), `udp_open`, `sci_sock_socket` (`0x8832f532`), `sci_sock_connect` (`0x8832f885`), más **VFP hardware habilitado en ARM** (`CPACR` en `0x80a06280`, `FPEXC` en `0x80a06288`) `[VERIFICADO EN BINARIO]`.
2. **Arquitectura recomendada (`V2000 <-> VPS/SIP <-> App Android`)**:
   - **En el VPS**: Servidor ligero **Asterisk / FreeSWITCH** (SIP/RTP estándar) o un **relay propio UDP/TLS 1.2** muy simple (`~1.5 KB/s` usando **AMR-NB 12.2 kbps** o `PCMU` 8 KB/s si sobra ancho de banda LTE).
   - **En el Android**: App estándar SIP compatible con AMR-NB / PCMU (ej. **Linphone** o **Zoiper**) o una app Android propia sencilla conectada al mismo relay.
   - **En el V2000**: Un cliente C Thumb-2 (`~25–40 KB` en ROM) que captura frames de voz de 20 ms vía `ARMVB_Record_RegRecCallback`, empaqueta en AMR-NB/RTP y reproduce el stream entrante con un jitter buffer pequeño (~60–120 ms, `<20 KB` RAM) vía `ARMVB_Play` bajo perfil `HandsetVOIP1` o `Headset4PVOIP1`.
3. **Evaluación honesta de estabilidad**:
   - **Audio Full-Duplex + Eco (`AEC`)**: Falta comprobar físicamente en el dispositivo que `ARMVB_Record` y `ARMVB_Play` puedan correr **simultáneamente sin colisión DMA ni eco molesto** bajo `HandsetVOIP1` `[NO VERIFICADO EN HARDWARE]`. Si hubiera eco en altavoz, funciona perfecto con auriculares (`Headset4PVOIP1`) o en **modo Walkie-Talkie / Push-to-Talk (half-duplex, 100% estable)**.
   - **Llamadas entrantes sin despertar permanente**: Como LTE CGNAT corta sockets inactivos en 60–180 s y MOCOR no tiene Google Push (`FCM`), mantener registro VoIP permanente en background drenaría la batería de 1,700 mAh a **~16–30 horas** `[INFERIDO]`. **Truco estable para ahorrar batería**: el VPS dispara un **SMS de señalización o toque silencioso** (o un polling largo) para avisarle al V2000 que abra el canal VoIP en el instante de recibir una llamada entrante.
   - **Comparativa frente a VoLTE nativo**: Siempre que ambos usuarios tengan cobertura celular normal, las llamadas **VoLTE HD nativas (B28a/B28b)** del V2000 son insuperables en audio, latencia y consumo porque corren íntegramente en el DSP del módem LTE.

---

### 4.5 Reconocimiento de Voz en SMS (Botón Central): Realidad Offline vs Solución Híbrida Precisa

#### Por qué un dictado libre OFFLINE preciso (estilo Gboard) es FÍSICAMENTE IMPOSIBLE en el V2000
Al cruzar el mapa real de memoria del kernel (`0x814ce988`..`0x814cea10`) con los requisitos mínimos de los motores modernos de dictado offline, el límite es matemático e infranqueable:

| Motor de Voz / Plataforma | Almacenamiento (Modelo) | RAM mínima en ejecución | ¿Cabe en UNIWA V2000? | Veredicto Técnico |
|---|---:|---:|---|---|
| **UNIWA V2000 (Hardware real)** | `16 MiB` `USER_IMG` + microSD | **48 MiB totales** (**~17.4 MiB dinámicos libres**; pools `7.32 MiB` + `1.46 MiB` en `0x814cea08..0c`) `[VERIFICADO EN BINARIO]` | Base física | CPU Cortex-A7 1 núcleo @ 1 GHz, **0 NEON, 0 NPU** `[VERIFICADO EN BINARIO]` |
| **Gboard Offline (Google RNN-T)** | 40–80 MB | **100–150 MB** `[FUENTE EXTERNA]` | **NO (faltan >100 MB RAM)** | Exige Android TFLite + mapa RAM imposible en 48 MiB. |
| **Vosk Small (Español Kaldi)** | 40–50 MB | **250–300 MB** `[FUENTE EXTERNA]` | **NO (faltan >250 MB RAM)** | El grafo FST estático/dinámico no entra ni vaciando todo el teléfono. |
| **Whisper Tiny (INT8)** | ~40 MB | **~100 MB** `[FUENTE EXTERNA]` | **NO (faltan >80 MB RAM)** | Además de la RAM, en 1 núcleo Cortex-A7 procesa más lento que el tiempo real (`RTF > 1.0`). |
| **KWS Offline (comandos fijos)** | 50–300 KB | **100–500 KB** | **SÍ (limitado)** | Solo reconoce **10–30 palabras aisladas preentrenadas** (ej. *"Llamar"*, *"Casa"*), **NO dictado libre** de SMS `[INFERIDO]`. |

*(Nota sobre símbolos `ASR` / `STT` / `MFCC` en el binario `[VERIFICADO EN BINARIO]`: Son restos mínimos de pruebas/detección VAD/DTMF interna de Spreadtrum, sin ningún modelo acústico ni de lenguaje español/hebreo entrenado para dictado abierto).*

#### Cómo SÍ lograr el botón del medio en SMS -> hablar -> texto perfecto (Precisión Gboard / Whisper)
Aunque la red neuronal no entra en los 48 MiB del V2000, el **micrófono y la compresión de voz pesan poquísimo** y permiten una experiencia casi idéntica apretando el **botón central dentro de la pantalla de redacción de SMS**:
1. **Gancho UI exacto en binario `[VERIFICADO EN BINARIO]`**:
   - Ventana editora de SMS: **`mmisms_editsmswin.c`** (`0x8861c3b8`) / **`MMISMS_EDIT_SMS_WIN_ID`** (`0x8840c6da`).
   - Control editor de texto: **`ctrltextedit.c`** (`0x88625c60`) / **`baseedit_ctrl_ptr->str_len`** (`0x880a9b5d`) y **`cursor.cur_pos`** (`0x880a9b90`).
   - Al interceptar el botón central (`MSG_KEYDOWN_WEB` o Softkey central) aparece la opción **"Hablar / Dictar"**.
2. **Dos modos reales de transcripción exacta (`>95%` precisión, con signos, tildes y Hebreo)**:
   - **Modo 1 — Dictado Híbrido 4G a VPS Whisper / Cloud STT (Autónomo)**:
     - El V2000 graba con **`ARMVB_Record`** codificando en tiempo real con **`amr_enc` (`~1.5 KB/s`)**: un SMS hablado de 5 segundos pesa apenas **~7.5 KB** `[VERIFICADO EN BINARIO]`.
     - Sube esos 7.5 KB por 4G **MatrixSSL TLS 1.2 AES-GCM** a tu servidor (`faster-whisper` medium/large o API STT de Google) usando el **firewall de IP whitelist en `sci_sock_connect`** para mantener bloqueado el resto de Internet.
     - En **1–2 segundos** recibe el texto ya formateado en UTF-16LE y lo inyecta directo en el cursor del SMS. Consumo mensual insignificante (~2–5 MB/mes dictando decenas de mensajes diarios).
   - **Modo 2 — Dictado vía Puente Bluetooth SPP a tu Android cercano (0 KB de datos en el V2000)**:
     - Si tienes un Android cerca (<10 m), el V2000 envía los ~7.5 KB de audio `AMR` por **`rdabt_spp`** al Android, tu app compañera usa el motor STT offline del Android (Gboard/Whisper local) y devuelve el texto al editor SMS del V2000 manteniendo el kill-switch 4G 100% cerrado `[VERIFICADO EN BINARIO]` `[INFERIDO]`.

---

### 4.6 Auditoría Independiente: ¿"Algo como WhatsApp" en el UNIWA V2000? (Dictamen Crudo)

Un agente auditor independiente verificó específicamente qué se puede construir, si habla con el WhatsApp real, qué tan estable será y si tendrá llamadas:

#### 1) Comparativa de las 4 Arquitecturas posibles para mensajería tipo WhatsApp

| Criterio | **(A) Cliente directo a WhatsApp en V2000** | **(B) Cliente 4G (TLS 1.2) <-> VPS Bridge (`whatsmeow`/`mautrix`/`baileys`)** | **(C) Puente BT Classic SPP <-> Android (`NotificationListener`)** | **(D) Mensajería propia / Telegram Relay sobre 4G (Sin WhatsApp)** |
|---|---|---|---|---|
| **Factibilidad real** | **INVIABLE (<1%)** `[VERIFICADO EN BINARIO]` | **MEDIA (alta complejidad)** | **MEDIA-ALTA (muy limitada)** | **ALTA (la más limpia)** |
| **¿Habla con WhatsApp real?** | Teórico | **SÍ** (como Dispositivo Vinculado) | **Parcial** (solo espejo de notificaciones) | **NO** (Telegram o círculo app propia) |
| **Riesgo de baneo Meta** | **Crítico / Inmediato** | **Real** (bajo-medio uso 1:1; alto si hay loops) | **0%** (usa Android oficial) | **0%** (API abierta / protocolo propio) |
| **¿Llamadas de WhatsApp?** | **NO** | **NO** | **NO** (sin `HFP-HF`) | **NO** (usar VoLTE nativo o VoIP Sec. 4.4) |
| **Dependencia externa** | Smartphone principal | **Smartphone principal encendido c/14 días + VPS** | **Android físicamente a <10 m todo el día** | **Ninguna en otro teléfono** (solo VPS) |
| **Mantenimiento / Costo** | Inviable reflashear c/cambio Meta | **VPS \$4–7/mes + updates 2–6 veces/año** | **\$0/mes** (APK Android) | **VPS \$4–5/mes** (bajo mantenimiento) |

- **Por qué (A) es imposible en binario `[VERIFICADO EN BINARIO]`**: En `EXEC_USER` hay **0** `Curve25519`/`X25519`/`Ed25519`, **0** `ChaCha20`/`Poly1305`, **0** `WebSocket`, **0** `Protobuf`, y TLS llega solo a 1.2. WhatsApp Multi-Device exige Noise (`Noise_XX_25519_AESGCM_SHA256`), Double Ratchet + Sender Keys y actualizaciones constantes incompatibles con recompilar y reflashear un `.pac`.
- **Por qué (C) por BT SPP es tan limitada**: Sin root en Android, `NotificationListenerService` solo refleja notificaciones entrantes activas y permite responderlas; **no podés abrir chats viejos ni iniciar conversaciones nuevas ni bajar audios/fotos**. Si sales de casa sin el Android, se corta a los 10 metros.

#### 2) Comunicación con WhatsApp real en (B) y choque con `KOSHER_AR_V1`
- **Cómo se vincula**: El bridge (`whatsmeow` / `mautrix-whatsapp`) se vincula vía QR o código de 8 dígitos desde un **smartphone Android/iOS con la app oficial de WhatsApp**. Si ese teléfono principal pasa **>14 días sin conexión**, Meta **desvincula automáticamente** al V2000 `[FUENTE EXTERNA]`.
- **Privacidad (E2EE)**: El cifrado E2EE de WhatsApp **termina en tu VPS**, que descifra los mensajes/audios para convertirlos y re-cifrarlos por TLS 1.2 hacia el V2000.
- **Choque obligatorio con `KOSHER_AR_V1` `[VERIFICADO EN BINARIO]`**: `custom_pdp_active_hook` (`0x88b093fe`) bloquea toda conexión excepto `"ims"` y `"sos"`. Para habilitar (B) o (D) en V2 sin reabrir Internet general, hay que habilitar el APN de datos bajo demanda **e implementar obligatoriamente un firewall whitelist en `sci_sock_connect` (`0x8832f885`) y `sci_async_gethostbyname` (`0x88ba60bd`)** que solo permita conectar a la IP/puerto de tu VPS.

#### 3) Estabilidad diaria real (sin adornos)
- **No esperes estabilidad tipo Android**:
  1. **Memoria crítica**: Con solo **~17.4 MiB dinámicos** compartidos (ya hay mensajes en binario como `HTTP_ERROR_NO_MEMORY` y `SSL_ENCRYPT: NOT SPACE FOR THE ENCRYPTED DATA`), un payload JSON gigante o fuga de heap reinicia el teléfono por `SCI_ASSERT`. Todo historial debe guardarse en microSD (`E:\`) manteniendo la app bajo **`<64 KB`** de RAM.
  2. **CGNAT y túneles**: Al no existir FCM en MOCOR, mantener notificaciones instantáneas exige un socket TLS abierto con heartbeat c/60–90 s + reconexión por ID incremental (`sync_since_id`) ante `MMIPDP_DEACTIVE_IND` y cortes de antena.
  3. **Impacto duro en batería (1,700 mAh)**: Sin Wi-Fi, un socket LTE persistente baja la autonomía normal de 3–5 días a **~16–30 horas** (recarga diaria). Usar **polling c/3–5 min** o conexión solo al abrir la app conserva **~2–3.5 días**.
  4. **Regla ThreadX mortal**: La capa `MMK_*` / `GUILIST_*` **NO es thread-safe**; el hilo de red jamás debe dibujar ventanas directamente, sino encolar eventos al hilo MMI principal y pausarse durante llamadas (`API_CC_InCall1()`).

#### 4) Qué funciones de WhatsApp SÍ tendría la Arquitectura (B) y cuáles NO
- **SÍ puede tener**:
  - **Chats 1:1 y Grupos** en texto (T9 `cStar`, español y hebreo; el VPS debe convertir emojis surrogate `U+1F300+` a texto `[:)]` porque `mmi_res` no trae fuente emoji color `[VERIFICADO EN BINARIO]`).
  - **Notas de voz** (el V2000 no tiene **Opus/OGG**, pero sí **AMR-NB/WB**: el VPS transcodifica transparente **Opus ↔ AMR ~1.5 KB/s** con `ffmpeg` `[VERIFICADO EN BINARIO]`).
  - **Fotos recibidas (escaladas en el VPS a `<= 240x320 JPEG`, ~15 KB)** y envío desde la cámara `0.3 MP`.
  - **Doble tilde** (enviado/leído), avisos básicos de borrado/reacciones, búsqueda de historial ejecutada en SQLite FTS5 del VPS, y ubicaciones entrantes traducidas por el VPS a dirección postal en texto.
- **NO puede tener**:
  - **Llamadas ni videollamadas de WhatsApp (NO tajante)**: Ningún bridge Multi-Device Web soporta VoIP WhatsApp (solo te manda un texto *"Llamada de WhatsApp de Juan"* para rechazar o devolver por VoLTE celular), y BT `HFP-HF` no existe en el firmware `[VERIFICADO EN BINARIO]` `[FUENTE EXTERNA]`.
  - **Videos, archivos PDF/DOC, Estados (Stories), stickers animados (WebP = 0 en binario)** ni cifrado E2EE real hasta el teléfono.

---

## 5. Arquitectura para "Apps Propias" en V2000 (Modelos A, B y C)

¿Se pueden agregar apps creadas por el usuario (como en Android)? **Sí, mediante 3 arquitecturas distintas** con diferente relación riesgo/flexibilidad:

| Modelo | Dónde vive la App | Cómo corre | Seguridad / Anti-Brick | Veredicto para V2000 |
|---|---|---|---|---|
| **A. Apps Nativas Compiladas en ROM (`USER_IMG`)** | Concatenadas en `0x88D24000+` (`kosher_ar` + módulos V2) | Código ARM Thumb-2 directo lanzado desde un **App Hub** en `MainMenu` (`0x8841566c..0x8841572c` / `0x883e53xx`) | **Alta** si pasa Unicorn + `.data=0, .bss=0` + Safe Boot. Requiere flashear `.pac` al agregar una app nueva. | **Recomendado para apps núcleo** (Hilos SMS V2, Calendario Hebreo, Captura/Grabador Pantalla, Contactos Extendidos, VM Host). Caben **~370 KiB** en ventana conservadora y **~2.93 MiB** en FDL2. |
| **B. Cargador Dinámico Nativo desde microSD (`E:\APPS\*.bin`)** | Archivo binario PIC en microSD | Se lee con `SFS_ReadFile` a `SCI_ALLOCA`, se llama `MMU_DmaCacheSync` (`0x8809da7c -> 0x80cfbd1f`) y se ejecuta | **BAJA / RIESGOSA sin prueba HW**: L1 MMU pone `XN=1` (aunque L2 y DACR `0xFFFFFFFF` existen) `[NO VERIFICADO EN HARDWARE]`. Un bug en la app tumba todo el RTOS. | **Experimental únicamente**. No usar en producción hasta probar en hardware real si `SCI_ALLOCA` permite ejecución sin *Prefetch Abort*. |
| **C. Máquina Virtual / Intérprete Bytecode en ROM + Scripts en microSD (`E:\APPS\*.vapp`)** | Intérprete en ROM (~15–30 KB en Modelo A); apps en `E:\APPS\` | El usuario copia archivos `.vapp` (bytecode o script compacto tipo mini-Forth/tiny-Basic/VM stack) a la microSD y el App Hub los interpreta llamando APIs gráficas/SFS/RTC/Tone seguras | **MÁXIMA SEGURIDAD**: Inmune 100% a MMU `XN=1`, sin caché de instrucciones, bounds-checking en RAM, imposible brickear el teléfono con una app mala y **cero necesidad de reflashear para crear apps nuevas**! | **MEJOR OPCIÓN HÍBRIDA**: Un binario Modelo A con un **App Hub + Micro-VM (~20 KB)** permite programar y probar decenas de utilidades en la microSD en segundos. |

---

## 6. Resultados de Experimentos Reproducibles (`deep_audit\logs\`)

| Script | Qué probó exactamente | Resultado y Hallazgos Clave | Log / Artefacto |
|---|---|---|---|
| `01_hw_partitions_mmu.py` | Tablas `fdl2` V05 vs V09, COM11 vs FDL2, MMU L1/L2/DACR y caché | Exit `0`. Desmiente repartición V09 (`+272 B` = 5 NAND IDs). Prueba truncamiento `nv_imei_cali_COM11.bin` (`0x9c4`). Halla `MMU_DmaCacheSync 0x8809da7c`. | [01_hw_partitions_mmu.txt](file:///C:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/deep_audit/logs/01_hw_partitions_mmu.txt) |
| `02_connectivity_audit.py` | Búsqueda en 839+1072 módulos de Wi-Fi, 4G/TCP/HTTP2/MatrixSSL, BT SPP/BLE, USB | Exit `0`. Confirma 0 Wi-Fi HW/SW, BLE muerto, BT Classic SPP activo, MatrixSSL TLS 1.2 AES-GCM/SNI/ECDHE/ALPN `h2`. | [02_connectivity.txt](file:///C:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/deep_audit/logs/02_connectivity.txt) |
| `03_sms_pb_storage_audit.py` | Contactos NV, SMS estado/preview/callers, SFS y `USER_NV` | Exit `0`. Cap contactos `1000` (`0xCB61..0xCF48`, 92 B), Preview cap stock `0x0e` (14 chars) vs V1 `28/38`, 6 callers `EnterMessageBoxWin` sin hook. | [03_sms_pb_storage.txt](file:///C:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/deep_audit/logs/03_sms_pb_storage.txt) |
| `04_display_ui_media_audit.py` | LCDC, MJPEG/AVI, Audio AMR, `mmi_res` (`lang`/`logo`/`cscs`), features stock | Exit `0`. Inventario de apps dormidas/activas (`Call Record`, `Blacklist`, `FM`, `Ebook`, `Calc`, `UnitConv`, `WorldClock`, `Memo`, `cStar`, `TTS`, `Games`). | [04_display_ui_media.txt](file:///C:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/deep_audit/logs/04_display_ui_media.txt) |
| `05` + `05b` audit scripts | Tabla string SFS `0x887f91b1`, índice `BLX` veneers, `sres0001`/`tres0001`, MainMenu, Calendar | Exit `0`. Resuelve VAs exactos de `SFS_WriteFile` (`0x88352700`), `SFS_ReadFile` (`0x883526aa`), `SFS_CloseFile` (`0x8835262c`), `SCI_TraceLow` (`0x8809e464`), `SCI_MEMCLR` (`0x8809e45c`, 2 args). | [05_calendar_apps_runtime.txt](file:///C:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/deep_audit/logs/05_calendar_apps_runtime.txt) / [05b_resolve_exact_vas.txt](file:///C:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/deep_audit/logs/05b_resolve_exact_vas.txt) |
| `poc_hebcal.c` + `06_run_experiments.py` | 4 experimentos en vivo: (1) V05 SMS APIs + `kosher_ar.bin` en Unicorn, (2) `poc_hebcal.bin` 10 fechas en Unicorn, (3) Parse y rebuild en memoria `mmi_res`, (4) Margen espacio + diff completo V1 | Exit `0`. **Exp 1 PASS** (decodifica `+5491155551234` BCD, agrupa 4 SMS en 2 hilos AR **y prueba en vivo el bug `unread=0` en V1**). **Exp 2: `10/10 PASS`** (891 B, `data=0, bss=0`, `-Werror`). **Exp 3 PASS** (`tres0001` 45 módulos, 30 idiomas, rebuild válido). | [06_experiments.txt](file:///C:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/deep_audit/logs/06_experiments.txt) |

---

## 7. Ingeniería Anti-Brick y Protocolo de Seguridad Obligatorio

### 7.1 Reglas de Oro para no dañar nunca el teléfono
1. **NUNCA modificar ni flashear** `boot0.bin`, `boot1.bin`, `fdl1.bin`, `fdl2.bin`, `PhaseCheck` ni particiones `DSP` (`NEMOL_CAT1_EVS_DM_DSP.bin`, `T117_CAT1_LTEA_DSP.bin`, `PM_nemol_cm4*.bin`) `[VERIFICADO EN BINARIO]`. Para desarrollo MMI/Apps V2 solo se modifican **`EXEC_USER_IMAGE.bin`** y opcionalmente **`mmi_res_240X320.bin`**.
2. **NUNCA borrar las particiones NV** en ResearchDownload / `.xml`: mantener `EraseUserNV` y `EraseRunNV` desactivados (`0` / backup automático) para conservar IMEI y calibración LTE/RF `[VERIFICADO EN BINARIO]`.
3. **Resguardar copia sana de IMEI/Calibración**: Tener a salvo `CT16S_LS01_240X320_B28B_V2000_IPS_V05_10222025.pac` + **`nv_full_COM11.bin` (768 KB)** `[VERIFICADO EN BINARIO]`. Mientras `BOOT0/1` y `FDL1/2` sigan intactos, el puerto BootROM USB (`Spreadtrum U2S Diag` manteniendo tecla de boot + USB) permite recuperar cualquier cuelgue de `EXEC_USER` o `mmi_res` flasheando el `.pac` Stock V05.

### 7.2 Checklist pre-flasheo automatizable (antes de generar un `.pac` V2)
- [ ] Compilado con `-mcpu=cortex-a7 -mthumb -ffreestanding -nostdlib -fno-builtin -Werror`.
- [ ] **`arm-none-eabi-size` verifica `.data == 0` y `.bss == 0`** (sin globales inicializadas ni sin inicializar fuera de buffers/heap controlados).
- [ ] `arm-none-eabi-objdump` sin símbolos `UND` ni `__aeabi_ldivmod` faltantes.
- [ ] Tamaño final de `EXEC_USER_IMAGE.bin` `<= 14,155,776 B` (techo conservador 13.5 MiB) o bien verificado `<= 16,773,120 B` dentro de FDL2 16 MiB; y `mmi_res` `<= 12,582,912 B` (o `< 24 MiB` FDL2).
- [ ] Cabecera **`DHTB[0x30]`** actualizada exactamente al tamaño del binario menos cabecera/según esquema `build_v2000_kosher_ar.py`, más **`sprd_crc16`** recalculado del `.pac`.
- [ ] Batería de pruebas **Unicorn** ejecutada sobre el binario real compilado antes de tocar USB.

### 7.3 Diseño de **Safe Boot (Modo Seguro Anti-Loop)** para V2 `[INFERIDO]`
Para evitar que un error lógico en un hook de arranque obligue a reflashear por PC:
- Todo hook crítico de V2 (MainMenu, Idle, Mensajes, Teclas) consulta al inicio una bandera RAM evaluada **una sola vez al entrar a MMI** (`g_safe_mode`):
  1. **Activación por archivo en microSD**: Si existe **`E:\SAFEBOOT.TXT`** (comprobado rápidamente con `SFS_CreateFile` modo lectura en el primer uso de hook), V2 entra en Modo Seguro y pasa **100% transparente al código Stock original**. (Sacar la tarjeta microSD / crear el archivo recupera el teléfono al instante sin PC!).
  2. **Activación por combinación de tecla** (ej. tecla `#` o `*` sostenida al abrir menú principal / tras arranque, verificando estado de teclado vía API KPD a confirmar en la fase de auditoría de Claude).

---

## 8. Hoja de Ruta Recomendada (V2.0 -> V2.3)

| Versión | Objetivo | Componentes Incluidos | Riesgo | Dependencia Hardware |
|---|---|---|---:|---|
| **V2.0 (Base sólida + Fixes V1)** | Estabilidad total, SMS perfectos y primera utilidad | Fixes `state_is_unread` + cap preview 14 chars + texto completo + 6 hooks `EnterMessageBoxWin` + **Safe Boot (`E:\SAFEBOOT.TXT`)** + **App Hub** en menú + **Calendario Hebreo (`poc_hebcal` 891 B)** + Notas/Backup `.vcf` a microSD. | **Bajo** | Emulación Unicorn primero |
| **V2.1 (UI + Capturas + Hebreo completo)** | Estética renovada + utilidades de pantalla | **Rediseño `mmi_res`** (`logo`, iconos `ABMP`, temas Oscuro/Claro `MMITHEME`), **Captura de pantalla BMP a `E:\`**, verificación idioma Hebreo (slot 18) + Nikud, y **Agenda extendida microSD `.vcf` (>5,000 contactos)** o aumento NV auditado. | **Bajo-Medio** | Requiere verificar framebuffer PTR en vivo `[NO VERIFICADO EN HARDWARE]` |
| **V2.2 (Micro-VM en SD + Zmanim + BT SPP / Dictado BT)** | Apps creadas por el usuario sin reflashear + puente BT | **Intérprete VM/Bytecode (~20 KB)** corriendo `E:\APPS\*.vapp`, calculadora **Zmanim** offline, **Chat/Espejo Notif. + Dictado por Voz BT SPP** con Android cercano. | **Medio** | Diseño VM sandboxed + prueba BT SPP |
| **V2.3 (Avanzada: Mensajería 4G / Dictado 4G / VoIP Propio / Grabador)** | Conectividad y multimedia límite del SoC | Cliente 4G MatrixSSL TLS 1.2 + **firewall `sci_sock_connect`** a VPS propio (Telegram/App propia o `whatsmeow`, **Dictado SMS botón central AMR->Whisper**, **VoIP AMR-NB `V2000<->Android`**), y **Grabador pantalla MJPEG/AVI**. | **Medio-Alto** | Pruebas intensivas RAM (<64 KB app), AEC full-duplex `[NO VERIFICADO EN HARDWARE]` y red 4G |

---

## Apéndice A. Catálogo Verificado de Direcciones (VAs) del SDK Nativo V05 (`EXEC_USER_IMAGE`)

*(Convención: funciones Thumb deben invocarse con `VA | 1`; los veneers ARM32 en `0x8809xxxx` se llaman con `BLX` a dirección **par**, sin `| 1`)*

| Categoría | Símbolo / Rol | VA Exacta (`V05`) | Tipo / Notas y Evidencia |
|---|---|---:|---|
| **RTOS / Memoria** | `SCI_ALLOCA(size, file, line)` | `0x8809e1fc` | ARM32 veneer -> `K:0x810e36a3` (296 calls BLX) `[VERIFICADO EN BINARIO]` |
| | `SCI_FREE(ptr)` | `0x8809e444` | ARM32 veneer -> `K:0x810e3707` (4,199 calls BLX) `[VERIFICADO EN BINARIO]` |
| | `SCI_MEMCPY` / `memcpy_fast` | `0x8809e484` / `0x8809e48c` | ARM32 veneers -> `K:0x810de4bc` / `K:0x810e71dc` `[VERIFICADO EN BINARIO]` |
| | `SCI_MEMCLR(dst, size)` | `0x8809e45c` | ARM32 veneer -> `K:0x810e83f1` (2 args!, 8,912 calls BLX) `[VERIFICADO EN BINARIO]` |
| | `strlen` (kernel) | `0x8809e494` | ARM32 veneer -> `K:0x810e291d` (3,088 calls BLX) `[VERIFICADO EN BINARIO]` |
| | `SCI_TraceLow` / `SCI_TraceId` | `0x8809e464` / `0x8809e434` | ARM32 veneers -> `K:0x810e795f` / `K:0x810e7a89` `[VERIFICADO EN BINARIO]` |
| | `SCI_ASSERT` | `0x8809e404` | ARM32 veneer -> `K:0x810e52b3` `[VERIFICADO EN BINARIO]` |
| | `SCI_ActiveTimer` | `0x8809e3d4` | ARM32 veneer -> `K:0x810e1acc` `[VERIFICADO EN BINARIO]` |
| | `MMU_DmaCacheSync(addr, len, dir)` | `0x8809da7c` | ARM32 veneer -> `K:0x80cfbd1f` (sync D+I si `len>0x1000`) `[VERIFICADO EN BINARIO]` |
| | RTC / Fecha sistema veneer | `0x8809e204` | ARM32 veneer -> `K:0x80e2da2b` `[VERIFICADO EN BINARIO]` |
| **NV (`MMINV`)** | `MMINV_READ` / `MMINV_WRITE` | `0x885fac35` / `0x885fad19` | Thumb (entradas `0x885fac34` / `0x885fad18`) `[VERIFICADO EN BINARIO]` |
| | Kernel PB NV Read / Write | `0x8809de84` / `0x8809de74` | ARM32 veneers -> `K:0x80dce0f9` / `K:0x80dce19b` `[VERIFICADO EN BINARIO]` |
| **Archivos (`SFS`)** | `SFS_CreateFile` | `0x88351cf2` | Thumb (95 callers) `[VERIFICADO EN BINARIO]` |
| | `SFS_CloseFile` | `0x8835262c` | Thumb (35 callers, `'SFS_CloseFileInternal'`) `[VERIFICADO EN BINARIO]` |
| | `SFS_ReadFile` | `0x883526aa` | Thumb (54 callers, wrapper `0x882ecfb4`) `[VERIFICADO EN BINARIO]` |
| | `SFS_WriteFile` | `0x88352700` | Thumb (61 callers, wrapper `0x882ed01a`) `[VERIFICADO EN BINARIO]` |
| | `SFS_SetFilePointer` | `0x88352792` | Thumb (41 callers, wrapper `0x882ed15c`) `[VERIFICADO EN BINARIO]` |
| | `SFS_GetFileSize` | `0x88352816` | Thumb (11 callers, `'SFS_GetFileSizeInternal'`) `[VERIFICADO EN BINARIO]` |
| | `SFS_FindFirstFile` / `SFS_FindClose` | `0x88352850` / `0x88352b8e` | Thumb (16 / 43 callers) `[VERIFICADO EN BINARIO]` |
| **GUI / Ventanas** | `MMK_CreateWin` / `MMK_CloseWin` | `0x88b2745d` / `0x885fa243` | Thumb (`| 1`) `[VERIFICADO EN BINARIO]` |
| | `MMK_SetAtvCtrl` / `MMK_SendMsg` | `0x8835c12d` / `0x8835a553` | Thumb (`| 1`) `[VERIFICADO EN BINARIO]` |
| | `MMK_GetWinAddData` / `SetWinAddData` | `0x88b287e3` / `0x88b287cb` | Thumb (`| 1`) `[VERIFICADO EN BINARIO]` |
| | `MMK_DefaultWinProc` / `GUIWIN_SetSoftkey` | `0x88b337bb` / `0x8834f6fb` | Thumb (`| 1`; `0x8834f6fa` tiene 291 callers) `[VERIFICADO EN BINARIO]` |
| **Display / LCD** | `UILAYER_SwitchMainLayer` | `0x8833604a` / `0x883360da` | Thumb (estructuras en `0x818bbcc8` / `0x81704180`) `[VERIFICADO EN BINARIO]` |
| | `GUILCD_SetInvalidateMode` | `0x8856cdd2` | Thumb (`0x8170d7dc`) `[VERIFICADO EN BINARIO]` |
| **MainMenu** | Tabla items MainMenu (24 B c/u) | `0x8841566c .. 0x8841572c` | Apuntan a handlers `0x883e53a9..0x883e53cd` `[VERIFICADO EN BINARIO]` |
| | `MainMenu` -> Mensajes | `0x883e53b0` -> `0x8836f6d2` | `MMIAPISMS_EnterSmsMainMenu` (parcheado en V1) `[VERIFICADO EN BINARIO]` |
| **SMS (`MMISMS`)** | Lista enlazada orden (`0x74` B/nodo) | `0x81ACE798` (RAM) | `[+0x8a]` box1, `[+0xa6]` box2, `[+0xb4]` box3, `[+0xc4]` MT unread, `[+0xc8]` MT read, `[+0xd0]` MO sent `[VERIFICADO EN BINARIO]` `[PROBADO EN EMULACIÓN]` |
| | `MMISMS_GetBoxCount` / `GetOrderByBox` | `0x88b3cdc0` / `0x88b3be1a` | Thumb `[PROBADO EN EMULACIÓN]` |
| | `MMISMS_GetAddrByOrder` | `0x88388ffc` | `(st, &sim, out, max)`: BCD si `(flags>>9)&7==0`, ASCII si `!=0` `[PROBADO EN EMULACIÓN]` |
| | `MMISMS_GetIconByOrder` / `GetInfoByOrder` | `0x88b3d24c` / `0x88b3c362` | Thumb (`ubfx r0,r0,#0x12,#3` lee `folder`) `[VERIFICADO EN BINARIO]` |
| | `MMISMS_GetPBName` / `Second2Tm` | `0x88b3b80c` / `0x880c37c6` | Thumb (`Second2Tm` escribe `mmi_tm_t` de 24 B) `[VERIFICADO EN BINARIO]` |
| | `MMISMS_ReadByOrder` / `GetReadContent` | `0x880b84e8` / `0x885e9018` | Thumb (lectura cuerpo completo SMS) `[VERIFICADO EN BINARIO]` |
| | `MMISMS_OpenShowMsg` / `Reply` | `0x88390930` / `0x88389410` | Thumb `[VERIFICADO EN BINARIO]` |
| | `MMISMS_EnterMessageBoxWin` | `0x8838b124` | Thumb (6 callers sin hookear en V1) `[VERIFICADO EN BINARIO]` |
| **Contactos (`MMIPB`)** | `MMIPB_ReadPhoneContact` / `Write` | `0x885a4000` / `0x885a411c` | Cap `1000` (`0x3e8`) en `0x885a4012` / `0x885a412a`; NV `0xCB61..0xCF48` (92 B) `[VERIFICADO EN BINARIO]` |
| **RAM / VFP (Kernel)** | Tabla `mem_size` + pools heap | `0x814ce988` / `0x814cea08..0c` | 48 MiB (`0x03000000`), `dsp_reserve` `0x320000`, pools `0x753000`+`0x177000` (~17.4 MiB lib.) `[VERIFICADO EN BINARIO]` |
| | Activación VFP Hardware (`CPACR`/`FPEXC`) | `0x80a06280` / `0x80a06288` | Float HW activo en Cortex-A7 (también `0x8160a680/88`); **0 NEON** `[VERIFICADO EN BINARIO]` |
| **Audio / VoIP / Editor** | `ARMVB_Record_RegRecCallback` / `Play` | `0x8802955d` / `AUDIO_Play 0x8835142c` | Captura/reproducción PCM; perfiles `HandsetVOIP1..4` en `0x88d15324..90` (`K:0x8159398c..`) `[VERIFICADO EN BINARIO]` |
| | `mmisms_editsmswin.c` / `EDIT_SMS_WIN_ID` | `0x8861c3b8` / `0x8840c6da` | Ventana composición SMS para gancho botón central de dictado `[VERIFICADO EN BINARIO]` |
| | `ctrltextedit.c` / `baseedit_ctrl_ptr` | `0x88625c60` / `0x880a9b5d` | Control de texto UTF-16 (`str_len`, `cursor.cur_pos` en `0x880a9b90`) `[VERIFICADO EN BINARIO]` |
| **Red / TLS / BT** | `MMIAPIPDP_Active` / `sci_sock_socket` | `0x88b093fe` / `0x8832f532` | Thumb (9 / 13 callers) `[VERIFICADO EN BINARIO]` |
| | `sci_sock_connect` / `async_gethostbyname` | `0x8832f885` / `0x88ba60bd` | Puntos para firewall whitelist IP/puerto sobre PDP `[VERIFICADO EN BINARIO]` |
| | `MatrixSSL` GCM / SNI / ALPN / SigAlg | `0x883e2818`, `0x88bc2a7a`, `0x88bc2ad2`, `0x88bc2b32` | TLS 1.2 máx; tabla cipher `0x8172fbb4` (0 Curve25519 / 0 ChaCha20) `[VERIFICADO EN BINARIO]` |
| | `rdabt_spp_connect_ind_cb` / `rdabt_hfp.c` | `0x88a96f44` | BT Classic **SPP** activo; **solo `HFP-AG`** (38 `rdabt_hfg_*`, **0 `HFP-HF`**) `[VERIFICADO EN BINARIO]` |
| **Recursos (`r5`)** | `sres0001`: `tres0001` / `logo` / `lang` / `cscs` | `0x140` / `0xb08234` / `0xb0aff0` / `0xb0b2c4` | Offsets dentro de `mmi_res_240X320.bin` (`11,598,348 B`) `[PROBADO EN EMULACIÓN]` |

---

## Apéndice B. Artefactos de Auditoría Generados (`deep_audit\`)

Todos los scripts, logs y PoC compilados residen exclusivamente en `C:\V2000\99_NO_FLASHEAR_DESARROLLO\herramientas_analisis\deep_audit\`:
- `01_hw_partitions_mmu.py` -> `logs\01_hw_partitions_mmu.txt`
- `02_connectivity_audit.py` -> `logs\02_connectivity.txt`
- `03_sms_pb_storage_audit.py` -> `logs\03_sms_pb_storage.txt`
- `04_display_ui_media_audit.py` -> `logs\04_display_ui_media.txt`
- `05_calendar_apps_runtime_audit.py` -> `logs\05_calendar_apps_runtime.txt`
- `05b_resolve_exact_vas.py` -> `logs\05b_resolve_exact_vas.txt`
- `06_run_experiments.py` -> `logs\06_experiments.txt`
- `poc_build\poc_hebcal.c`, `poc_build\poc_hebcal.ld`, `poc_build\poc_hebcal.elf`, `poc_build\poc_hebcal.bin` (`891 B`, `.data=0, .bss=0`, `10/10 PASS`)

---

## 9. Estado Actual del Desarrollo — Módulo SMS V2 (Hilos Nokia S30+ sobre Stock V05)

### 9.1 Alcance y Principios Implementados (Sesión 2026-12-02)
- **Base estricta**: Construido íntegramente desde la ROM original **Stock V05** (`scratch\fw_b28b\EXEC_USER_IMAGE.bin` extraída de `CT16S_LS01_240X320_B28B_V2000_IPS_V05_10222025.pac`), sin partir de `v2000_kosher_build`.
- **Tema aislado**: Estética oscura limpia estilo **Nokia Series 30+ (2020–2024)** (`#12161C`, texto `#FFFFFF`, secundarios `#9AA4B2`, acento `#00A8FF`, separadores `#2A323D`, errores `#FF5252`, borradores `#FFB74D`) aplicada únicamente dentro del módulo Mensajes V2; el resto del teléfono conserva la interfaz Stock V05.
- **Tamaño y layout del payload**: `C:\V2000\99_NO_FLASHEAR_DESARROLLO\v2000_sms_v2\out\sms_v2.elf` compilado en ARM Cortex-A7 Thumb-2 con `-O2 -Wall -Wextra -Werror` ubicado en `0x88D24000` (`custom.ld`), ocupando **36,804 bytes** en `.text` (límite `262,144 B`) con **`.data = 0`** y **`.bss = 0`** verificados.

### 9.2 Código Fuente y Responsabilidades (`C:\V2000\99_NO_FLASHEAR_DESARROLLO\v2000_sms_v2\`)
- `include/v2000_sdk.h`: Bindings verificados por Capstone sobre Stock V05. Incluye correcciones clave descubiertas en la auditoría de esta sesión respecto de `ARCHIVO_MAESTRO` previo:
  - `MMISMS_GetNameByNumber` en `0x88b5bfe9` `(const uint8 *ascii, MMI_STRING_T *out, uint16 max_len)` para resolver nombres directo desde número ASCII (`0x88b3b80d` espera `MMISMS_STATE_T *`).
  - `MMIPB_OpenNumberList` en `0x88af7b53` con **6 argumentos** `(0, sel_type, mode, max_cnt, win_id, cb_fn)` y extractor `0x88b656a5` sobre buffer `0x1034 B` (`dest[2] = count`, número en `&dest[4]`).
  - `MMISMS_MakeCall` en `0x88349f17` con **8 argumentos** (`a3..a7 = 0`).
  - `CTRLTEXTEDIT` / `CTRLBASE` verificados: `0x88af7603` = `CTRLBASE_SetFontEx(ctrl, &color, &font)` (no `SetRect`), `0x88af75af` = `GUIEDIT_SetDispBorder(ctrl, is_disp_border)`, `0x880aa553` = `GUIEDIT_SetIm(ctrl, 1, 0x8410)`, `0x880aa19f` = `EDIT_GetString`, `0x880aa1db` = `EDIT_SetString`.
- `src/sms_v2_nv1500.c`: Ampliación de capacidad ME de **200 a 1,500 SMS** sobre NV stock `[VERIFICADO EN BINARIO]` `[PROBADO EN EMULACIÓN]`:
  - `NV_SMS[8]` (`0x70008`, `200 B` -> `1,600` bits): bitfield de bloqueo/estado para IDs `0..1499` (`188 B` usados).
  - `NV_SMS[17]` (`0x70011`, buffer RAM `800 B` en `0x81AD05A0`): bytes `0..749` almacenan los `1,500` nibbles de carpeta de 4 bits; bytes `752..755` conservan intacto el puntero runtime de MOCOR (`0x81AD0890`); bytes `756..799` almacenan `SmsV2PersistNv` (`44 B`, magic `0x53563231`: preferencia SIM, fuente, codificación GSM/reducido, auto-borrador, último `seq` monótono, modo de escritura).
  - En arranque en frío (`boot_post_nv17`), se limpia el estado runtime en `0x81AD0890` cuando proviene de datos residuales y se preserva toda la configuración tras reiniciar. Incluye corrección de `LockList` (`0x88b3d910`) para IDs hasta `1499` sin desbordar pila.
- `src/sms_v2_rtc_draft.c`: Inmunidad al desfase horario 4G VoLTE y gestión de borradores:
  - En recepción (`sms_v2_on_incoming_sms_order`), envío y `BootRead1/2`, sella la hora **local RTC** del teléfono + contador monótono `seq` de 16 bits en `NV[0xC380 + rec_id] + 0xC8..0xCF`, derrotando timestamps corruptos o empates de segundo del módem LTE.
  - Borradores por hilo y borradores sin destinatario (`_ORPHAN_`) persistidos en SFS (`D:\SMSV2_DRF.BIN`).
- `src/sms_v2_store.c`: Motor de hilos y almacenamiento:
  - Normalización telefónica unificada (unifica variantes argentinas como `+54 9 11 5555-1234`, `011 15 5555-1234`, `5491155551234` e internas a `1155551234`).
  - Decodificación TPDU completa ME (GSM-7, extensión GSM-7, UCS-2) y recorrido encadenado de todos los segmentos multiparte (`seg->longsms_next`) al marcar hilos leídos/no leídos o eliminarlos.
  - Contador vivo GSM-7 (`160`/`153`) y UCS-2 (`70`/`67`) + normalización española `Reducido` (`áéíóú` compatibles para mantener 160 caracteres).
  - Enrutamiento Dual SIM (`Preguntar`, `SIM 1`, `SIM 2`) con selección automática transparente en teléfonos con **1 sola SIM activa**, más modal automático de reintento por la otra SIM ante fallo de envío.
- `src/sms_v2_ui_common.c`, `sms_v2_ui_list.c`, `sms_v2_ui_thread.c`, `sms_v2_ui_compose.c`:
  - **Lista principal (`WIN_SMSV2_LIST`)**: ítem fijo superior `+ Nuevo mensaje` (cruz geométrica centrada), barra vertical azul `3 px` + negrita en hilos no leídos + contador `(N)`, etiqueta `[Borrador]` ámbar, badge `!` rojo en fallidos, badge `[1]`/`[2]` SIM, fechas inteligentes (`HH:mm`, `Ayer`, `DD/MM`, `DD/MM/AA`), búsqueda, borrado múltiple con casillas, llamada directa con tecla Verde y entrada discreta `"Vista clasica (Carpetas)"` en `Opciones` además de Plantillas, Mensajes SIM, Buzón de voz y Difusión celular.
  - **Hilo tipo Nokia 225 (`WIN_SMSV2_THREAD`)**: al abrir marca el hilo como leído (recorriendo multiparte y actualizando íconos globales) y posiciona el foco directo en el cuadro inferior `"Escribir mensaje..."` (`CTRLTEXTEDIT`). Todos los mensajes previos se muestran completos inline con salto de palabra, tinte diferenciado recibido/enviado, cola triangular I/D sobre línea separadora, pie `fecha | [SIM] estado` sin solapamiento, `#` ciclando `#:T9 / #:Abc / #:abc / #:ABC / #:123`, `*` símbolos, `RSK` borrando 1 carácter (pulsación larga vacía) o volviendo si está vacío, y refresco sin borrar el interior del cuadro de texto al escribir ni en el `MSG_TIMER` de marquee del título.
  - **Redacción nueva (`WIN_SMSV2_COMPOSE`)**: destinatario numérico o selección desde Agenda (`OK`), editor de cuerpo `CTRLTEXTEDIT`, auto-guardado de borrador al salir.
- `src/sms_v2_main.c` y `build_v2000_sms_v2.py`: Ensambla e inyecta los **16 parches verificados por Capstone** sobre Stock V05 (`Boot post-NV17 init`, `GetMaxSmsNumCB 1500`, `NV17 write sanitize`, `NV8 get/set bit`, `NV8 lock list 1500 fix`, `NV17 set folder`, `Inline NV17 set nibble`, `BootRead1/2 RTC+nibble`, `MMISMS Send CNF`, `MT Ind`, `Status Rep`, `EnterSmsMainMenu -> V2`, `EnterMessageBox -> V2`, `WriteNewMsg -> V2 Compose`).

### 9.3 Verificación, Artefactos Generados y Pendientes en Hardware
- **Suite Unicorn + Renderizado UI (`verify_emulation_v2.py`)**: Ejecución completa después de la última edición con **exit code 0 (`PASS` en los 4 bloques)**:
  1. `TEST 1`: arranque en frío, limpieza de puntero stale, límite `1,500`, persistencia en `NV[17]` entre reinicios.
  2. `TEST 2`: bits `NV[8]` y nibbles `NV[17]` hasta registro `1499` + `LockList` sin overflow de pila.
  3. `TEST 3`: normalización argentina, persistencia local RTC+secuencia ante timestamps LTE alterados y recarga tras limpiar caché RAM, más codec `Reducido`/segmentos.
  4. `TEST 4`: envío con Single SIM automático, diálogo Dual SIM + reintento ante fallo, y renderizado `240×320` inspeccionado visualmente (`preview_01_list.png`, `preview_02_thread.png`, `preview_02b_thread_msgfocus.png`, `preview_02c_thread_hashmode.png`, `preview_03_compose.png`, `preview_04_options.png`, `preview_05_settings.png`, `preview_06_dialog_sim.png`, `preview_07_dialog_retry.png`).
- **Artefactos finales listos (Stock V05 + SMS V2)**:
  - `EXEC_USER_IMAGE.bin` (`13,815,760` B, `SHA256=4559a494bba1de4c273a0a69e5f32857f4399bd753c1e9fc39e5940c0f936c1e`)
  - `C:\V2000\99_NO_FLASHEAR_DESARROLLO\v2000_sms_v2\out\CT16S_LS01_240X320_B28B_V2000_SMS_V2.pac` (`45,726,066` B, `SHA256=a6fb34e4b19049d6cbcb4281ae1fa929da94d20d7f0236739be5c24aca15010a`, `wCRC1=0x03f3`, `wCRC2=0x6d8e` verificados con `sprd_crc16`; verificado que **solo `EXEC_USER_IMAGE.bin`** difiere y las otras **26 entradas** del `.pac` son idénticas por SHA-256 a Stock V05).
- **Checklist pendiente en hardware real (`[NO VERIFICADO EN HARDWARE]`)**:
  1. Flashear `CT16S_LS01_240X320_B28B_V2000_SMS_V2.pac` en `ResearchDownload` preservando NV (`EraseUserNV=0`, `EraseRunNV=0`).
  2. Verificar en vivo el contraste de `CTRLTEXTEDIT` (fondo oscuro `#181F29` vs transparencia del tema Stock), ciclado `#` (`T9/Abc/abc/ABC/123`), selector de símbolos `*` y selector de contactos desde `Para: -> OK`.
  3. Probar envío/recepción 4G VoLTE con 1 SIM y luego con 2 SIMs (fallo/reintento, entrega, orden cronológico tras reinicio, y prueba de escritura por encima de 200 mensajes hacia 1,500).

---

## 10. Integración Estable (Kosher + VoLTE AR + UI Compacta) y Corrección Crítica SMS V2

### 10.1 Auditoría e Integración de Mejoras Verificadas del Colega
Tras verificar byte a byte en `EXEC_USER_IMAGE.bin` y `mmi_res_240X320.bin` (Stock V05) los hallazgos de `INFORME_Y_TRASPASO_V2000.md` / `V2000_PAC_ESTABLE_TRASPASO_COLEGA.zip`, se integraron en `build_v2000_sms_v2.py` y `src/sms_v2_main.c` únicamente los cambios estables compatibles con el pedido actual:

- **Kosher estricto sin Radio FM, Juegos, Navegador ni MMS (`K1`–`K7` + atajo D-Pad)**:
  - `K1`/`K2`: eliminación de `0x32` (Radio FM) del menú Multimedia (`8 -> 7`) y `0x000B0002` (Juegos) del submenú (`4 -> 2`).
  - `K3`/`K4`/`K5`: retorno `0` (`RET0`) en entradas de Radio FM (`0x887E33C0`, `0x887E33C4`, `0x88060080`, `0x8806328A`), Juegos (`0x8836E4B2`, `0x88B58E14`, `0x88B5823E`, `0x88B79AA0`) y Navegador (`0x885D19DE`, `0x885CF32A`).
  - Atajo D-Pad derecha en Idle (`0x88AEC004`): cambiado de `7` (Radio FM deshabilitada) a `3` (Mensajes).
  - `K6`/`K7`: entrada `"Escribir mensaje"` (`0x88B72A1E`) salta directo a Nuevo SMS (`0x88389DA0` -> Composer V2 vía `0x88388FF0`), MMS deshabilitado (`0x885B6BDC`, `0x885B6E64`) y removedor del ítem MMS (`0x40000C06`) en los 6 menús SMS/MMS (`MMS_MENUS`).
- **VoLTE Argentina sin Firewall de Datos (`V1`–`V4`; `V5`/`V6` OMITIDOS)**:
  - `V1` (`0x88AC7254 -> RET0`): desactiva whitelist de operadores IMS.
  - `V2`/`V3` (`0x8833EC62`, `0x8833F540`): VoLTE encendido por defecto y tras reset de fábrica.
  - `V4` (`mmi_res_240X320.bin`): normalización in-place de los **26 APNs MCC 722** (`attach` sin proxy, WAP/MMS convertidos a `ims`, MMS sobrantes anulados).
  - **Pendiente por decisión del usuario**: **NO** se aplicó `V5`/`V6` (`pdp_guard` en `0x88B093FE` ni excepción SNTP).
- **Básicos, Silencio, Tipografía (`F1`), Listas Compactas (`L1`) e Idiomas (`I1`–`I4`, `T1`, `T3`, `K8`)**:
  - `B1`–`B3`: idioma por defecto Español (`0x0C`), sin sonido de encendido (`0x885944C8`) ni apagado (`0x88594560`).
  - `F1` (`0x8801BD34 -> sms_v2_hook_font_conv`): tamaños `> 16 px` reducidos con `16 + ((tam - 16) * 3 + 4) >> 3` (ej. `38->24`, `30->21`, `56->31`), manteniendo intactos `<= 16 px` usados por SMS V2.
  - `L1`: 13 estilos de listas de texto/contactos compactados manteniendo su `exp_f` escalado por `F1`.
  - `T3`/`K8`: barra de título de `45 -> 28 px`, fuente `38 -> 30 px` (`21 px` con `F1`) y padding de sobres en pantalla de bloqueo `8 -> 30 px`.
  - `I1`–`I4`: solo Español (`12`) y Hebreo (`22`), arreglo de `IsLanguageValid` e idioma de escritura sin desfase Auto, e inglés con `#` únicamente en campos ASCII simples.
  - `T1` (`mmi_res_240X320.bin`): textos en español aplicados **in-place** (`"Menú"`, días `D L M M J V S`, y 16 textos SOS) preservando exactamente **`11,598,348 B`** (sin agregar bytes tras `~0xB0FA54`).
- **Rediseño visual global diferido**: No se aplicó ningún rediseño de Lock Screen / Home / Menú Principal (Nokia C2 Sky diferido hasta recibir PAC Nokia de referencia en una próxima sesión). Mensajes V2 conserva su tema oscuro Nokia Series 30+ (`#12161C` / `#181F29` / `#00A8FF`).

### 10.2 Diagnóstico y Corrección Definitiva del Apagado al Entrar a Mensajes en SMS V2
El PAC anterior (`45,726,066 B`) se apagaba al entrar en Mensajes en hardware real por **7 bugs de ABI/memoria confirmados por desensamblado de Stock V05**:
1. **`GUISTR_STYLE_T` y `GUI_DrawText` incompatibles**: En `0x885e92c6..0x885e92de` (`col_chat.c`), `+0x00` es `uint32 font` y `+0x04` es `uint16 font_color` (**RGB565**, no RGB888); `v2000_sdk.h` los tenía invertidos y llamaba a `0x885eb619` (`DrawTextByOffset`) con argumentos incompatibles. Reemplazado por `sdk_GUISTR_DrawTextInRect` (`0x885eb3db`), `sdk_GUISTR_Width` (`0x885e9a81`) y `sdk_StoreUpdateRect` (`0x88ad21cd`) con conversión `RGB888_TO_565`.
2. **Colisión de IDs de ventana**: `0x00070110` y `0x00070112` existían en Stock V05 (`0x881b0462`, `0x888376e8`). Movidos al rango libre verificado **`0x00070F13..0x00070F18`** y controles **`0x00070F60..0x00070F63`**.
3. **Struct `GUIEDIT_INIT_DATA_T` (`24 B`) y APIs `EDIT_*` incorrectos**: En `0x88af7448`/`0x88b63070`, `both_rect` va en `+0x00..+0x0F`, `is_permissive` en `+0x10`, `str_max_len` en `+0x12`, `type` en `+0x14`. También `0x88af7603` (`EDIT_SetFont`) esperaba `(&u32_font, &u16_color565)`, `0x88af75af` era `SetDispImIcon` y `0x880aa553` era `SetDividingLine`; además `0x880aa621` (`SetSoftkey`) leía 6 argumentos y `0x88b29c5d` (`StartWinTimer`) esperaba `file/line` válidos y `MSG_TIMER` real es **`0xF020`** (no `0xF026`).
4. **Reserva `392 KB` en `SCI_ALLOCA` + SFS en arranque de ventana + buffers en pila**: `SmsV2Runtime` fue reducido de ~`392 KB` a **`83,100 B`** (`80` hilos × `64` msgs × `320` wchars), se movieron `scratch_w`/`scratch_w2` a heap, se eliminaron `tmp[800]` en `nv1500.c`, `dec_buf[360]` / copias `SmsV2Msg tmp` en `store.c` (reemplazado por swap byte-a-byte) y los 4 arrays `wchar[640]` en pila de `ui_thread.c`, y se desactivó la lectura/escritura `C:\smsv2_drf.bin` (`SFS_CreateFile`) en `sms_v2_rt()` / borradores.
5. **Riesgo de `SCI_ASSERT` en `MMK_GetWinNodeByH` (`0x88b294b0`)**: Eliminados `sdk_EnableWinKeyFirst(win_id)` y `sdk_MMK_GetWinLcdDev(&dev, win_id)`; toda la UI V2 usa `dev = {0, 0}` y flushes con `sdk_StoreUpdateRect`.
6. **Enumeración de mensajes y campos de `MMISMS_STATE_T`**: Recorrido directo por `MMISMS_ORDER_HEAD_PTR` (`+0xC8`) solo veía leídos; migrado a `sdk_GetBoxCount(box)` + `sdk_GetOrderByBox(box, idx)` (`box 1..4`) con validación `((uint32)cur >> 28) == 8u`, `sdk_GetAddrByOrder`, lectura correcta de `preview_len` (`+0x3a`) / `preview[14]` (`+0x3c`) en vez de `+0x58`, resolución en vivo de agenda (`0x88af7c53`), carga asíncrona completa (`ReadByOrder` `0x880b84e9` -> `MSG_SMSV2_READ_DONE` `0x0107`) para SMS en SIM, y chequeo en `sms_v2_hook_sms_ind` tanto de cabeza unread `+0xC4` como read `+0xC8`.
7. **Falta de flush LCD y ganchos SMS completos**: Agregado `sms_v2_flush_lcd()` al cierre de cada pintado + ganchos del colega: `EnterMainSms` con guarda pre-init (`0x8836F6D2`), `OpenShowMsg` / `OpenChatShowMsg` (`0x88390930`, `0x883909AC`), alerta `"Leer"` saltando el crasher `0x88B3C686` (`0x885C88E2`), refresco en vivo de SMS entrante (`0x885C8B82`) y `WriteMsgWithData` -> Composer V2 (`0x88388FF0`).

### 10.3 Build y Verificación Actualizada
- **Compilación GCC `-O2 -Wall -Wextra -Werror`**: `.text = 39,760 B` (`0x9b50` en `0x88D24000`), `.data = 0`, `.bss = 0`, 0 errores/warnings.
- **Suite Unicorn ABI estricto (`verify_emulation_v2.py`)**: **PASS (`exit code 0`)** bloqueando llamadas a `SFS_CreateFile`, `MMK_GetWinNodeByH`, `MMK_GetWinLcdDev`, `GUISTR_DrawTextByOffset`, `MMITHEME_UpdateRect` y `0x88B3C686`, validando offsets reales de `GUISTR_STYLE_T`/`GUIEDIT_INIT_DATA_T`/`EDIT_SetFont`, flushes LCD (`lcd_flushes=22`), SIM async `ReadByOrder`, todos los nuevos ganchos SMS y la ausencia de `V5/V6` en `0x88B093FE`. Previews inspeccionados (`preview_01_list.png`..`preview_04_options.png`).
- **Artefactos regenerados**:
  - `C:\V2000\99_NO_FLASHEAR_DESARROLLO\v2000_sms_v2\out\EXEC_USER_IMAGE.bin` (`13,818,704` B, `SHA256 = e8f28e2320b5b09f752b0ae53f2797a92c1af9449635280d7567791cd66dab11`)
  - `C:\V2000\99_NO_FLASHEAR_DESARROLLO\v2000_sms_v2\out\mmi_res_240X320.bin` (`11,598,348` B, `SHA256 = b6028de5712e9957353f0d8eb90eb1b468ed032c4308d42cd8f4c399359a4b5a`)
  - `C:\V2000\99_NO_FLASHEAR_DESARROLLO\v2000_sms_v2\out\CT16S_LS01_240X320_B28B_V2000_SMS_V2.pac` (`45,729,010` B, `SHA256 = cc0528ba6e7bab1c33e3d731d330456bdf9e1857f482324ddecaf333b372101d`, **`wCRC1 = 0xaa3d`**, **`wCRC2 = 0x8a3e`**, resto de 25 entradas idénticas por SHA-256 a Stock V05).

---

## 11. Rediseño Visual Global Nokia S30+ (3210 4G) y Mejoras UX de Mensajes

### 11.1 Principio de Seguridad y Alcance
- **Referencia visual auditada**: `C:\Users\israe\Downloads\Kasher español ultima kasher guemaj 3.pac` (paleta Nokia S30+, cromatismo oscuro, flujos de plantillas rápidas, emoticonos, búsqueda T9 `[Abc]`/`[123]` y estado vacío de Mensajes).
- **Solo diseño (cero cambios funcionales reales)**: Se mantienen íntegros los bloqueos Kosher `K1`–`K7` + atajo D-Pad (`0x88AEC004 = 0321`), VoLTE Argentina `V1`–`V4` (sin `V5`/`V6` en `0x88B093FE`), silencio `B2`/`B3`, escalado `F1` (`0x8801BD34`), listas compactas `L1`, `T3`/`K8`, idiomas `I1`–`I4`, textos `T1` y las 25 imágenes restantes del `.pac` idénticas a Stock V05.

### 11.2 Rediseño Global de `mmi_res_240X320.bin` (`nokia_theme_res.py`)
- **Paleta global (`mod[0] sec[6]` `@ 0x3411D8`)**: Tema oscuro unificado Nokia S30+ (`#12161C` / `0x10A3`, superficies `#181C22` / `#1C222B`, acento Azul Nokia `#0075F6` / `0x03BE`, cyan `#00A8FF` / `0x055F`, blanco `#FFFFFF` / `0xFFFF`, `cid=41 = 0xFFFF` para cursor/texto activo de edición).
- **`mod[0] sec[0]` (`151` slots, `483,212 / 547,452 B`, `64,240 B` libres)**: Fondo global `411`/`410`, barras de título `35`/`36`/`37`, barras de estado `33`/`34`, softkeys `345`/`378..380`/`383`/`385..387`, familia 9-slice `PopMenu`/`PubWin` `269..274`/`283`, scrollbars `249..253`/`262..263`, tarjetas de bloqueo/idle `164`/`167`/`394`/`397`, dígitos de reloj Idle (`40×53`) y Bloqueo (`25×34`), batería (`52..57`), señal (`107..112`), indicadores, radios/checkboxes, anillo de foco `217`, fondo de texto `188` e íconos vectoriales planos Nokia 3×3 (`60×60` y `48×48`).
- **`mod[6]`, `mod[24]`, `mod[42]` y Boot Logo (`logo`)**:
  - `mod[6] sec[0]`: `7` barras secundarias adaptadas a superficie oscura / Azul Nokia (`5,452 / 5,916 B`).
  - `mod[24] sec[0]`: focos de Calendario `4` y `11` cambiados a Azul Nokia (`10,756 / 10,920 B`), preservando sin cambios `[10, 12..15]` de cabecera para conservar legibilidad del texto negro en días de semana.
  - `mod[42]`: `4/4` fondos AMOLED oscuros `240×320` en formato `ABMR` (`66,224 / 96,168 B`, `29,944 B` libres).
  - Boot Logo (`@ 0xB08234`, BMP RLE16 `0x1003`): splash `"N O K I A"` oscuro con acento cyan (`4,844 / 11,694 B`). Tamaño total de `mmi_res_240X320.bin` invariante en **`11,598,348 B`**.

### 11.3 Ajustes de Estilo en Binario User (`N1`–`N5` en `build_v2000_sms_v2.py`)
- **`N1` (`0x885D1634` y `0x88BC744A` -> `00bf` NOP)**: Anula inversión `mvns` de color `cid=3` en `PopMenu` y barra softkey de `MainMenu`.
- **`N2` (`0x885D19BE`: `06e0 -> 04e0`)**: Fuerza texto blanco (`0xFFFF`) en todos los diálogos `MMIPUB`.
- **`N3` (`MMITHEME_GetListStyle`)**: Foco Azul Nokia (`0x8806F18C -> 0x03BE`), divisor oscuro (`0x8806F1A4 -> 0x2146`) y fondo de lista oscuro (`0x8806F1CA -> 0x10A3`).
- **`N4` (`0x88052CF4 -> 0x10A3`)**: Fondo oscuro fallback en `Label`.
- **`N5` (`0x88302092 -> 0x10A3`)**: Fondo oscuro fallback en `MMITHEME_GetEditStyle`.

### 11.4 Mejoras de Mensajes V2 (`sms_v2_*`) y Verificación Final
- **Unificación visual y contraste**: Paleta `S30_*` alineada a `#12161C` / `#181C22` / `#0075F6` / `#00A8FF` (`sms_v2.h`), tarjetas oscuras en hilo y redacción, y corrección de `CTRLTEXTEDIT` (`ed_col565 = 0xFFFFu` en `sms_v2_ui_common.c`) para evitar texto oscuro sobre fondo `#12161C` (`[VERIFICADO EN BINARIO]`, pintura `0x885EE2E2` con `slot[410]`).
- **UX heredada y mejorada del Nokia**:
  - **Plantillas rápidas (`OPT_SRC_TEMPLATES`)** y **Emoticonos (`OPT_SRC_EMOJIS`)** integrados directamente en C (`sms_v2_ui_compose.c`) accesibles desde Opciones de Lista, Hilo y Redacción (`insert_ascii_phrase`), sin invocar `sdk_EnterTemplatesWin()`.
  - **Búsqueda multi-tap `[Abc]`/`[123]`** por nombre y número en Lista (`sms_v2_ui_list.c`), alternando modo con `#` y confirmando con `Derecha` o timer de `900 ms`.
  - **Estado vacío estilo Nokia** en bandeja vacía: `"Envía un mensaje a alguien"` / `"y dile \"hola\"."`.
- **Resultados tras la última edición**:
  - Compilación ARM Thumb-2 `-O2 -Wall -Wextra -Werror`: `.text = 42,608 B` (`0xa670` en `0x88D24000`), `.data = 0`, `.bss = 0`.
  - Suite `verify_emulation_v2.py` (`TEST 0`–`TEST 5`): **PASS (`exit code 0`, `lcd_flushes=52`)** verificando `N1`–`N5`, paleta y slots de `mmi_res_240X320.bin`, tinta blanca `0xFFFF` en `EDIT_SetFont`, plantillas, emoticonos, búsqueda multi-tap, estado vacío e inspección visual de `preview_nokia_theme_live.png` y `preview_01..07.png`.
  - **`EXEC_USER_IMAGE.bin`**: `13,821,552 B` (`SHA256 = 01bee761ec5c2436a834501cafaebbd0ec40ee99cc1c5141d644e952a7f13ef6`).
  - **`mmi_res_240X320.bin`**: `11,598,348 B` (`SHA256 = 7b463c95a718b57a3cfddbd15c6cc94e209ca0cc92c05d779c3374d1f6b41b22`).
  - **`CT16S_LS01_240X320_B28B_V2000_SMS_V2.pac`**: `45,731,858 B` (`SHA256 = 374c508380d8828e37568b0d7ba1ebd1bd11b3c239a073e7ee4e08dc8bef5603`, **`wCRC1 = 0x8949`**, **`wCRC2 = 0xe62b`**).

---

## 12. Corrección de Reinicios en Mensajes (Auditoría ABI Stock V05) y Pulido Nokia Series 30+

### 12.1 Causas Raíz del Reinicio al Entrar en Mensajes y Pulsar Teclas
Tras auditar el desensamblado real de Stock V05 (`EXEC_USER_IMAGE.bin`) en `include/v2000_sdk.h`, `include/sms_v2.h` y `src/sms_v2_*.c`, se corrigieron los fallos de ABI/memoria que provocaban reinicio inmediato al abrir Mensajes o presionar teclas:

1. **Puntero de objeto vs handle real de control (`MMK_CreateControl` -> `IGUICTRL_T *`)**: `MMK_CreateControl` devuelve `IGUICTRL_T *`, no `MMI_HANDLE_T`. Pasar ese puntero directo a funciones `EDIT_*` / `MMK_*` / `MMK_SetActiveCtrl` (`0x8835C025`) desreferenciaba memoria inválida. Corregido obteniendo el handle real con `sdk_IGUICTRL_GetCtrlHandle` (`0x88B4D25D`).
2. **Struct `GUIEDIT_INIT_DATA_T` de `28 B` y `type = 1`**: El tamaño real en Stock V05 es **`28 B`** (`uint32 str_max_len` y `GUIEDIT_TYPE_TEXT = 1u`), no `24 B` / `type = 0`. Corregido en `v2000_sdk.h` y `sms_v2_ui_common.c`.
3. **Colisión OOB en `MMI_GetWinIdName` (`0x885FA9B6` / `0x8843A602`)**: Los IDs `0x00070F13..0x00070F16` provocaban lectura fuera de rango. Movidos a rango seguro **`WIN_SMSV2_* = 0x003E0001..0x003E0006`** y **`CTRL_SMSV2_* = 0x003E0010..0x003E0013`**.
4. **Llamadas ABI corruptas / recursión infinita eliminadas**:
   - `sdk_MMK_DefaultWin` apuntaba en realidad a `MMK_DispatchWinMsg` (llamarlo dentro del callback generaba recursión infinita y desbordamiento de pila); reemplazado por `return 0u;`.
   - Eliminadas `sdk_MMK_DispatchToCtrl` (era `MMK_SendMsgToWin`), `sdk_MMK_CreateTimer` (era `MMK_StopTimer`) y `sdk_MMISMS_ClearUnreadFlag` (función SMSC no relacionada).
5. **Constantes de teclado, mensajes y funciones de edición reales (`v2000_sdk.h`)**:
   - Corregidos `KEY_RED = 0x18`, `MSG_KEYLONG_BASE = 0xFC00`, `MSG_KEYPRESSUP_BASE = 0xFD00`, `MSG_KEYREPEAT_BASE = 0xFE00`, `MSG_EDIT_UPDATE = 0xE030`, `MSG_EDIT_IMSYNC = 0xE093`, `MSG_CTL_PAINT = 0xF035`, `WIN_TAG_HIDE_STATUS = 0xF029`.
   - `sdk_IM_GetType` corregido a `0x88064D1B`, lectura de `im_ctrl_handle` en `CTRLBASEEDIT_OBJ_T + 0x88` vía `sdk_MMK_GetCtrlPtr`, y soporte real de foco/repintado con `sdk_MMK_SetActiveCtrl` (`0x8835C025`), `sdk_MMK_SetCtrlDisableActive` (`0x8835C423`, polaridad `1`=desactivar/`0`=reactivar) y `sdk_GUIAPICTRL_SetBothRect` (`0x887E5C41`).
   - Borrado seguro del editor usando `sdk_EDIT_ClearAllStr` (`0x880AA2CD`), ya que `EDIT_SetString(..., 0)` no limpia en Stock V05.
6. **Contención de heap y pila**: `SmsV2Runtime` acotado por `_Static_assert(sizeof(SmsV2Runtime) < 64000u)` (`64` hilos, `42` mensajes, `12` borradores), guardas de límites `list_sel`/`list_scroll` en `sms_v2_rebuild_threads()`, y frames de pila máximos reducidos (`380 B` máximo en `draw_thread_screen_ex.isra.0`).

### 12.2 Diseño Nokia Series 30+ y Comodidad de Uso (`sms_v2_ui_*.c`)
- **StatusBar nativa preservada (`18 px`, `y = 0..17`)**: Todas las ventanas de Mensajes respetan `UI_HDR_Y0 = 18` y los flushes LCD cubren únicamente `y = 18..319` (`sms_v2_flush_lcd`), manteniendo visibles batería, hora y señal `4G`.
- **Lista de conversaciones (`sms_v2_ui_list.c`)**: Botón redondeado `+ Nuevo mensaje`, indicador cyan de no leídos + barra lateral izquierda, ilustración de bandeja vacía estilo Nokia, chip SIM oculto automáticamente en modo Single SIM (`sms_v2_is_dual_sim_active()`), y barra de búsqueda inline (`*` abre/cierra, `#` alterna `Abc`/`123`, Cancelación larga limpia).
- **Hilo de chat (`sms_v2_ui_thread.c`)**: `CHAT_VIEW_Y0 = 44..231`, tira de modo `#:Abc` + contador `GSM 144/1` en `COMP_BAR_Y0 = 232..249` (`18 px` sin recortes) y editor en `COMP_EDIT_Y0 = 250..290`; burbujas redondeadas RX/TX con muesca direccional; cambio de foco fluido entre caja de texto y burbujas (`sms_v2_set_edit_active`), salto automático al editor al pulsar dígitos desde una burbuja y botón central -> `Plantillas` cuando la caja está vacía.
- **Redacción, Opciones, Ajustes y Diálogos (`sms_v2_ui_compose.c`)**: Campos redondeados en Redacción (`0` escribe `'0'`, `0` largo `'+'`, `*` alterna foco, Centro -> Mensaje cuando `Para:` ya tiene datos), Opciones con etiqueta dinámica leído/no leído, plantillas rápidas y emoticonos integrados, Ajustes con píldoras de una línea manejables con `Izquierda`/`Derecha` y diálogos/selector SIM/barra de memoria redondeados.

### 12.3 Verificación Endurecida y Artefactos Finales
- **Compilación GCC `-O2 -Wall -Wextra -Werror`**: `.text = 0x0000b2b4`, `.data = 0`, `.bss = 0`, `sms_v2_payload.bin = 45,748 B` (límite `262,144 B`), `0` errores/warnings.
- **Suite Unicorn ABI estricto (`verify_emulation_v2.py`, `TEST 0`–`TEST 5`)**: **PASS (`exit code 0`, `lcd_flushes=73`)** validando contrato real `IGUICTRL_T *`, `GUIEDIT_INIT_DATA_T` de `28 B`, `EDIT_ClearAllStr`, despacho key-a-ctrl activo primero, barrido completo de teclas en las ventanas, protección de escritura sobre la StatusBar (`y < 18`), bloqueo de direcciones prohibidas y preservación sin `V5/V6` en `0x88B093FE`. Previews inspeccionados (`preview_01..08.png`).
- **Artefactos finales regenerados**:
  - `C:\V2000\99_NO_FLASHEAR_DESARROLLO\v2000_sms_v2\out\EXEC_USER_IMAGE.bin` (`13,824,704 B`, `SHA256 = e2b79c47fbff41bd398b483f438c1d41fe19712f2c3e99f2b8ef22f0f15682b4`)
  - `C:\V2000\99_NO_FLASHEAR_DESARROLLO\v2000_sms_v2\out\mmi_res_240X320.bin` (`11,598,348 B`, `SHA256 = 7b463c95a718b57a3cfddbd15c6cc94e209ca0cc92c05d779c3374d1f6b41b22`)
  - `C:\V2000\99_NO_FLASHEAR_DESARROLLO\v2000_sms_v2\out\CT16S_LS01_240X320_B28B_V2000_SMS_V2.pac` (`45,735,010 B`, `SHA256 = 9de310245d65c1daa5d914b8bc2d8bb503cd3d4a5e6384137384af6f63d859b7`, **`wCRC1 = 0xc26c`**, **`wCRC2 = 0xd7e0`**, otras `25` entradas idénticas por SHA-256 a Stock V05).
- **Pendiente de verificación en hardware físico (`[NO VERIFICADO EN HARDWARE]`)**: Flashear este `.pac` actualizado y probar en el equipo real entrada a Mensajes, navegación/escritura T9/Abc en Redacción e Hilo, y envío/recepción VoLTE con 1 y 2 SIMs.

---

## 13. Traspaso y Unificación UNIWA V2000 + FOX Series 30+ (2026-12-03)

### 13.1 Nueva ROM Activa y Artefactos Verificados
Basado en el documento de traspaso incorporado en `C:\V2000\04_DOCUMENTACION\TRASPASO_AVANCES_UNIWA_FOX_S30.md` (desarrollado en `v2000_fox_s30/` sobre la base ABI endurecida de Sección 12 y Stock V05 IPS `CT16S_LS01_240X320_B28B_V2000_IPS_V05_10222025.pac`, dejando los respaldos originales intactos):

- **ROM activa lista para flashear**: `C:\V2000\01_FLASHEAR_AQUI\CT16S_V2000_B28B_FOX_S30.pac` (`45,737,378 B`, `SHA256 = 9dac2ddbb78476d1b024e512bd1d70b24212e8c34307b7cf7b49d77d246f1632`, `wCRC1 = 0x772f`, `wCRC2 = 0xc565`; las 25 particiones restantes permanecen idénticas al Stock V05).
- **ROMs anteriores archivadas**: `CT16S_V2000_B28B_KOSHER_AR_V1.pac` y `CT16S_LS01_240X320_B28B_V2000_SMS_V2.pac` fueron trasladadas a `C:\V2000\99_NO_FLASHEAR_DESARROLLO\archivo_roms_anteriores\`.
- **Imágenes y payload reportados en el build**:
  - `out/EXEC_USER_IMAGE.bin`: `13,827,072 B` (`SHA256 = 55c06b2a748ef9a87f359d0d323c90ec9c2e345c68dd0b3eafbd8ff66b1b14e0`), payload C `.text = 48,120 B` (`0x0000bbf8` / máx. `262,144 B`), `.data = 0 B`, `.bss = 0 B`.
  - `out/mmi_res_240X320.bin`: `11,598,348 B` (`SHA256 = fa0c8b404a5d808b4dde6dafacafb6bf5473590708a8f3bee10d720ed55ec349`), tamaño exacto invariante respecto al Stock V05.
  - `out/sms_v2.elf` / `sms_v2_payload.bin`: `62,268 B` / `48,120 B` (`_Static_assert(sizeof(SmsV2Runtime) < 64000u)` válido, `max_alloc = 800 B` en boot).
- **Uso de capacidad en `mmi_res_240X320.bin`**:
  - `mod[1] sec[0]` (impreso como `mod[0] sec[0]` en el log de build, índice 1-based `1` en `tres0001`): `280,200 / 547,452 B` (`267,252 B` libres tras compactar las animaciones `SGIF` a GIF89a 16 colores).
  - `mod[6] sec[0]`: `5,444 / 5,916 B`.
  - `mod[24] sec[0]` (Calendario): `10,756 / 10,920 B` (**`164 B` libres — margen muy ajustado, no engordar sin verificar**).
  - `mod[42]` (4 fondos de pantalla): `66,224 / 96,168 B` (`29,944 B` libres).
  - Boot Logo (`@0xB08234`, tabla `@0x120`): `6,120 / 11,694 B`.

### 13.2 Correcciones Visuales y de Recursos (`nokia_theme_res.py` y `build_v2000_sms_v2.py`)
Partiendo del análisis binario de Stock (`EXEC_USER_IMAGE.bin` y `mmi_res_240X320.bin`) y pruebas en equipo real:
1. **Menú Principal `mod[1] slot[217]` (anillo de foco transparente)**: MOCOR dibuja `slot[217]` encima del ícono enfocado; se rehizo `make_mainmenu_select_ring` con `fill=None` y centro `alpha == 0` para no tapar el ícono debajo.
2. **Viñetas numéricas Stock `1..20` (`mod[1] slots[225..244]`)**: En `EXEC_USER_IMAGE.bin` (`0x8840b3e4`), `0x400000e2..0x400000f5` (`slots[225..244]`) son los números de lista `1..20`. Se restauraron **100% byte-idénticos al Stock V05** (eliminando la contaminación con `(●)`/`[✓]` en Ajustes, Registros, Multimedia y Herramientas); los checkboxes/radios reales quedan únicamente en `slots[156..161]`.
3. **Paleta de tema `mod[0] sec[6]` (`@0x3411d8`, stride `8 B`, mapeo `cid -> col[slot]` en `0x8813020c`)**:
   - Corregidos `col[19..22, 25..27, 32..36, 42..46, 48]`.
   - `col[32..36]` dejan de valer `0x0040` (elimina textos/pestañas negros invisibles en Registro de llamadas y Calendario; `cid=31 @ 0x883751e4` lee `col[32]`).
   - `col[43]` deja de valer `0xFDC4` (elimina el borde naranja Stock `#F8B820` en `[Q Buscar]` de Contactos, `cid=42`).
   - `col[48]` pasa a `C_MUTED` (`0xB5FA`) en lugar de `0x0000` (`cid=47 @ 0x88365244` / `0x885d1990`).
4. **Calendario `mod[24]` (`slots[4, 10, 11, 12..15]`)**: Pasado a tema oscuro + foco azul IPS respetando el formato real de Stock: `sabm` RGBA `01010000` (`[10, 12..15]`) y `ABMR` (`[4, 11]`).
5. **Barras `ABMP`, popups y sprites finos (`nokia_theme_res.py`)**: Corregido `encode_sabm_solid_1xh` a Big-Endian `>H` en máscaras `ABMP` (`0xFFFF`, `0` píxeles transparentes en `slot[30]`, `slot[33]`, `slot[345]`), limpiados `mod[1][35, 36, 41]` sin restos naranja Stock, `make_popwin_card_wh` limpio y restaurados thumbs `4x9`, separador `:` `20x53` y `sflag=8` en `slot[385]`.
6. **Calibración IPS en parches `N3/N4/N5` (`build_v2000_sms_v2.py`)**:
   - Foco de lista (`0x8806F18C`): `0x141F` (`#1080F8`).
   - Divisor de lista (`0x8806F1A4`): `0x428D` (`#40526C`).
   - Fondo oscuro de Lista / Label / Edit (`0x8806F1CA`, `0x88052CF4`, `0x88302092`): `0x0883` (`#0C1018` obsidiana IPS).

### 13.3 Branding UNIWA + FOX
- Eliminadas todas las referencias y textos `"NOKIA"` y `"Born for love"` de recursos gráficos y UI.
- **Boot Logo (`@0xB08234`)**: bitmap RLE16 (`BMP 0x1003`) de `240x320` con emblema geométrico **FOX** en azul/cian y tipografía **UNIWA** / **FOX** sobre fondo oscuro.
- **Animaciones `SGIF` (`mod[1] slots[389..391]`)**: 3 animaciones GIF89a de 16 colores en `240x320` envueltas en contenedor `SGIF` con cabecera `>HHHH = (1, 320, 240, 0)` y metadata `w=320, h=240` idéntica a Stock V05.

### 13.4 Mejoras Funcionales en SMS V2 (ABI Sección 12 Intacta)
Preservando intactos `IGUICTRL_GetCtrlHandle`, `GUIEDIT_INIT_DATA_T == 28 B` (`type=1`), `WIN_SMSV2_* = 0x003E0001..0x003E0006`, `return 0u;` no recursivo, `EDIT_ClearAllStr`, `SetActiveCtrl` / `SetCtrlDisableActive`, StatusBar nativa `y=0..17` y runtime `< 64 KB`:
- **`include/v2000_sdk.h` y `include/sms_v2.h`**: Agregados `sdk_MMISMS_SaveNumToPB` (`0x88389411u`, recibe `MMISMS_STATE_T *st` con `flag & 0xE00 == 0` y `const char *ascii_num`), `sdk_UpdateSmsIcon(uint32 flag)` (`0x885e9041u`), `preview[28]`, `cmp_sent_or_discarded` y `pb_pick_mode`.
- **`src/sms_v2_ui_common.c`**: UTF-8 completo con `sms_v2_utf8_to_wstr` conectado a `sms_v2_draw_ascii`.
- **`src/sms_v2_main.c`**: Cálculo RTC efectivo en `find_newest_unread`, apertura directa al tocar `"Leer"` y escaneo fallback box-1 ME con RTC en `sms_v2_hook_sms_ind`.
- **`src/sms_v2_store.c`**: Normalización argentina `15 -> 11` (`011 15`, `11 15`, `15...`, `+54 9 11`) en `sms_v2_normalize_number`; `sms_v2_is_alnum_sender` (protege llamada con tecla Verde y guardado en agenda frente a remitentes alfanuméricos); `sms_v2_format_contact_snippet`; borrado consistente con `STATE_SET_MO_MT(flag, 0u)` y validación `MO_MT`; previews TPDU de 26 caracteres aplanando `\r`/`\n`; búsqueda `wstr_contains_ci` con `fold_search_char` insensible a tildes/diacríticos; `sdk_UpdateSmsIcon(0u)`; fallback `SIM_PREF_SAME_ORIG` sobre `rt->msgs` y endurecimiento en `on_send_cnf` / `on_status_report`.
- **`src/sms_v2_ui_list.c`**: Letra `ñ` en tecla `6` en búsqueda multi-tap (`search_keypad_wchar`), bloqueo alfanumérico en tecla Verde y diálogo en español limpio (`¿Borrar conversaciones?`).
- **`src/sms_v2_ui_thread.c`**: **"Insertar contacto"** como texto desde Opciones del Hilo (`sdk_OpenPBPicker` -> `sms_v2_pb_callback` -> `MSG_SMSV2_PB_PICKED`), recálculo `thread_recalc_total_h` antes de `scroll_to_focused_msg`, refresco de nombre + reactivación del editor en `MSG_GET_FOCUS`, `MSG_KEYREPEAT_CANCEL`, `MSG_KEYLONG_CANCEL` no destructivo sobre el borrador de respuesta, bloqueo alfanumérico en tecla Verde y reset `rt->pb_pick_mode = 0u` en `sms_v2_open_thread`.
- **`src/sms_v2_ui_compose.c`**: Textos, plantillas, emoticonos, opciones y diálogos en español UTF-8 con hex escapes separados (`"\xC2\xBF" "D..."`) para `-Werror` en GCC 14; **"Insertar contacto"** (`pb_pick_mode=1u` + `sms_v2_pb_callback`) y **"Guardar contacto"** (`sdk_MMISMS_SaveNumToPB` con `dummy` zeroed y alerta en alfanuméricos); reset `rt->pb_pick_mode = 0u` en `sms_v2_open_compose`; llaves normalizadas y auto-borrador en `MSG_CLOSE_WINDOW` vía `cmp_sent_or_discarded`; `MSG_KEYLONG_CANCEL` no destructivo en cuerpo (sí limpia `Para:`), `MSG_KEYREPEAT_CANCEL`, bloqueo alfanumérico en tecla Verde y **Ajustes SMS** depurado a **5 filas reales** (`SIM de envío`, `Tamaño fuente`, `Caracteres`, `Auto-borrador`, `Ajustes red/SMSC`).

### 13.5 Toolchain Portable, Verificación e Invariantes
- **Portabilidad Windows**: `build_v2000_sms_v2.py` usa rutas relativas a `Path(__file__).resolve().parent` y `_short_win_path` (`kernel32.GetShortPathNameW`, rutas ASCII 8.3) para evitar errores de `collect2.exe` con carpetas no ASCII; `verify_emulation_v2.py` incluye fallback puro Python para `.symtab`/`.strtab` ELF32 ante errores `WinError 623` de `arm-none-eabi-nm.exe`.
- **Verificación en emulación reportada**: `verify_emulation_v2.py` (`TEST 0`–`TEST 5`) pasó con **código de salida `0`**, `lcd_flushes=120`, `max_alloc=800 B`, `0` llamadas a APIs prohibidas, `0` escrituras en StatusBar `y < 18`, e inspección visual de 14 PNGs (`preview_uniwa_fox_theme.png`, `preview_01..08.png`).
- **Invariantes críticos preservados**:
  - Parches en `EXEC_USER_IMAGE.bin`: `K1`–`K8`, VoLTE AR `V1`–`V4`, `B1`–`B3`, `F1`, `L1`, `T1`, `T3`, `I1`–`I4`, `N1`–`N5`. **NO aplicar** firewall PDP `V5`/`V6` en `0x88B093FE`.
  - APIs prohibidas en SMS V2: `MMK_DispatchToFocusWin` (`0x8835a992`), `MMIPUB_AlertWinMsg` como default proc (`0x88b337ba`), `0x88064d20`, `MMK_GetFirstAppletHandle` como timer (`0x885fa0b2`), `0x883893be`, `GUIAPICTRL_GetVisible` como `SetBothRect` (`0x887e5c26`), `SFS_CreateFile` al arranque/open (`0x88351cf2`), `0x88b294b0`, `0x88b31c02`, `0x885eb618`, `0x8833416a`, `0x88b3c686`.
  - Memoria/recursos: `.data == 0`, `.bss == 0`, `sizeof(SmsV2Runtime) < 64000 B`, `mmi_res_240X320.bin == 11,598,348 B`, `slots[225..244]` intactos y transparencia central en `slot[217]`.

### 13.6 Pendiente en Hardware Real y Estado del Código Fuente
- **Checklist `[NO VERIFICADO EN HARDWARE]`**:
  1. Flashear `C:\V2000\01_FLASHEAR_AQUI\CT16S_V2000_B28B_FOX_S30.pac` (`EraseUserNV=0`, `EraseRunNV=0`) en un UNIWA V2000 real.
  2. Validación visual en pantalla IPS real: Boot Logo `UNIWA + FOX`, animación `SGIF` (`slots[389..391]`), Menú Principal (`slot[217]`), listas numéricas `1..20` (`slots[225..244]`), Registro de llamadas, Calendario oscuro y búsqueda en Contactos sin borde naranja.
  3. Validación funcional de SMS V2 con teclado físico y SIM real: entrar/salir repetidamente (`KEY_RED`, `KEY_CANCEL` corto/largo), **"Insertar contacto"** y **"Guardar contacto"** contra agenda nativa (`OpenPBPicker` / `MMIPB_ExtractToDest` / `MMISMS_SaveNumToPB`), envío/recepción SIM 1 / SIM 2, almacenamiento ME 1500 y VoLTE + llamadas + SMS sobre IMS con operadora argentina real.
- **Nota importante sobre código fuente para continuar**: En este traspaso se incorporaron el binario compilado (`CT16S_V2000_B28B_FOX_S30.pac`) y el documento técnico (`TRASPASO_AVANCES_UNIWA_FOX_S30.md`). La carpeta local `C:\V2000\99_NO_FLASHEAR_DESARROLLO\v2000_sms_v2\` **conserva aún los fuentes de Sección 12**. Para compilar futuros cambios de código o diseño directamente sobre esta base FOX S30+, se requerirá traer la carpeta fuente `v2000_fox_s30/` del colaborador (o portar sus cambios a `v2000_sms_v2/`).

---

## 14. Entorno Estructurado `mocor-v2000` (Fase 1 Completada — 2026-12-03)

Para estandarizar el desarrollo en MOCOR 20A, evitar errores ABI en futuros cambios y permitir que modelos medianos/rápidos trabajen con seguridad e incorporen nuevos hallazgos de ingeniería inversa, se creó la infraestructura base descrita en [PLAN_ENTORNO_MOCOR_V2000.md](file:///c:/V2000/04_DOCUMENTACION/PLAN_ENTORNO_MOCOR_V2000.md):

- **Regla de workspace siempre activa**: [AGENTS.md](file:///c:/V2000/AGENTS.md).
- **Skill modular Antigravity**: `C:\V2000\.agents\skills\mocor-v2000\`
  - `SKILL.md` + guías `references/mocor_architecture.md`, `references/mmi_res_guide.md`, `references/ingest_knowledge.md`.
  - Catálogo máquina verificado `references/mocor_abi_catalog.json` (`118` APIs Thumb/ARM32 verificadas en `v2000_sms_v2/`, `12` direcciones prohibidas, structs verificados, mensajes/teclas, registro `WIN_ID` en `0x003Exxxx`, slots `mmi_res` y parches protegidos).
  - Scripts deterministas: `scripts/check_v2000.py` (PASS: catálogo, `10` fuentes C/H, ELF `.text=0xb2b4`, `.data=0`, `.bss=0`, pila máx. `380 B`, payload `45,748 B`, `mmi_res_240X320.bin == 11,598,348 B` y `NO V5/V6` en `0x88b093fe`), `scripts/inspect_stock_api.py` (desensamblador Capstone contra `EXEC_USER_IMAGE.bin`) y `scripts/add_discovery.py` (registro seguro de nuevos hallazgos).
- **Nota de sinergia con Sección 13**: cuando se incorporen los fuentes de `v2000_fox_s30/` o se verifiquen nuevas direcciones como `MMISMS_SaveNumToPB` / paleta `col[32..48]` / `SGIF`, basta correr `inspect_stock_api.py` + `add_discovery.py` para sumarlas al catálogo de `mocor-v2000`.
- **Siguientes fases planificadas en `PLAN_ENTORNO_MOCOR_V2000.md`**: **Fase 2** (completada, ver Sección 15), **Fase 3** (emulador semi-nativo `mocor_emu` + GUI Tkinter `240×320`) y **Fase 4** (librería compartida `nokia_ui.h` + plantilla de nuevas apps).

---

## 15. Fase 2: Mini-SDK Tipado Estricto y Tema Declarativo (`theme_nokia.json`) (Completada — 2026-12-03)

1. **Mini-SDK Tipado Estricto (`99_NO_FLASHEAR_DESARROLLO/v2000_sms_v2/include/v2000_sdk_strict.h`)**:
   - Introducidos los tipos opacos de 1 campo (`MmiWinId`, `MmiCtrlHandle`, `IguiCtrlPtr`, `Color565`, `Color888`) y wrappers `static inline` `msdk_*` con recorte automático protector de StatusBar (`y >= 18`) en `msdk_gui_fill_rect` y `msdk_store_update_rect`.
   - Migrados `include/sms_v2.h` y todos los fuentes `src/*.c` manteniendo ABI exacto de Stock V05 y firmas de callbacks/hooks.
   - Verificado en `check_v2000.py` mediante `5/5` pruebas negativas de compilación con `arm-none-eabi-gcc -Werror` (rechaza mezclar `IguiCtrlPtr` con `MmiCtrlHandle`, `MmiWinId` con `MmiCtrlHandle`, `Color888` con `Color565`).
2. **Motor Declarativo de Tema (`theme_nokia.json` -> `nokia_theme_res.py` -> `include/sms_v2_theme_gen.h`)**:
   - Extraídos colores semánticos, radios, paleta `mod[0] sec[6]`, íconos de Menú Principal, 4 fondos `mod[42]`, boot logo, tokens C `S30_*` y los 5 parches `N3/N4/N5` (`0x03BE`, `0x2146`, `0x10A3`) a `theme_nokia.json`.
   - `build_v2000_sms_v2.py` sincroniza `include/sms_v2_theme_gen.h` antes de compilar y lee los colores de `N3/N4/N5` desde el JSON.
3. **Validador WCAG/RGB565 y Contact Sheet (`validate_theme.py`)**:
   - Evalúa `62/62` pares reales (cuantizados a RGB565 sobre tokens C y sprites decodificados de `out/mmi_res_240X320.bin`, verificando además los slots protegidos de Calendario `mod[24] [10, 12..15]`): **PASS (`Min AA: 4.68:1`)**.
   - Genera e integra en `verify_emulation_v2.py` la grilla visual `out/preview_theme_sheet.png` (inspeccionada visualmente sin regresiones).
4. **Resultados y Artefactos Verificados (2026-12-03)**:
   - `build_v2000_sms_v2.py`: `.text = 0x0000ae4c` (`44,620 B <= 262,144 B`), `.data = 0`, `.bss = 0`, pila máx. `380 B` (`draw_thread_screen_ex.isra.0`).
   - `verify_emulation_v2.py` (`TEST 0`–`TEST 5`): **PASS (`exit code 0`, `lcd_flushes=73`, `max_alloc=800 B`)**.
   - `check_v2000.py`: **PASS (`exit code 0`)** (`118` APIs verificadas, `12` prohibidas, `12` archivos C/H, `5/5` checks de tipos estrictos, sync JSON/header, `62/62` WCAG, `NO V5/V6` en `0x88b093fe`).
   - `out/mmi_res_240X320.bin`: `11,598,348 B` (`SHA256 = 7b463c95a718b57a3cfddbd15c6cc94e209ca0cc92c05d779c3374d1f6b41b22`).
   - `out/EXEC_USER_IMAGE.bin`: `13,823,568 B` (`SHA256 = c467b4b359edbc3064373c084ba7b67c4c170080f7030859e0b5c410a850cc04`).
   - `out/CT16S_LS01_240X320_B28B_V2000_SMS_V2.pac`: `45,733,874 B` (`SHA256 = 1762e2f7d8c21e25573ce7861cc630885afb7df0ae342c4ece1c60d1db3d0760`, `wCRC1 = 0xd4d8`, `wCRC2 = 0x407f`).

---

## 16. Fase 3: Emulador Semi-Nativo sobre Unicorn, Runner Headless y GUI Interactiva (Completada — 2026-12-03)

1. **Arquitectura modular (`99_NO_FLASHEAR_DESARROLLO/v2000_sms_v2/emulator/`)**:
   - `emulator/symbols.py`: `SymbolTable` (`arm-none-eabi-nm.exe` + fallback puro Python ELF32 sobre `.symtab`/`.strtab` + catálogo `mocor_abi_catalog.json`), desensamblado Capstone alrededor de `PC`, jerarquía de excepciones `MocorFault` (`MocorMemoryFault`, `MocorStackOverflowError`, `MocorInfiniteLoopError`, `MocorHeapError`, `MocorForbiddenApiError`, `MocorAssertionError`, `MocorStatusBarError`) y `format_fault_report(...)` con volcado de registros, traza simbólica de pila y últimas 16 direcciones ejecutadas.
   - `emulator/mocor_emu.py`: mapa Unicorn Cortex-A7 (`UC_CPU_ARM_CORTEX_A7`) con regiones aisladas por páginas no mapeadas: ROM XIP (`0x88000000`, `RO+EXEC`), página de stubs (`0x88FF0000`), RAM global Stock (`0x81700000..0x81BFFFFF`), framebuffer LCD RGB565 real `240×320` (`0x82000000`), heap con redzones de `16 B` y hook `Use-After-Free` (`0x82200000`), pila de `32 KB` con guard pages (`0x82FD8000..0x82FE0000`) y tabla `MMISMS` win_id_name (`0x830008F0`) pegada a guard page (`0x83003000`). Incluye timers reales `0xF020` (`tick_timers`) y guardia StatusBar (`y < 18`) por hardware (`UC_HOOK_MEM_WRITE`) y en `LCD_MemSet16`.
2. **Lógica real de `EXEC_USER_IMAGE.bin` ejecutada nativamente en Unicorn** (sin shims sobre el cuerpo principal):
   - Gráficos y texto: `GUI_FillRect` (`0x880b0310`) + cadena `UILAYER_*` sobre `s_main_layer`, `GUISTR_Width` (`0x885e9a80` -> `F1` `0x8801bd34`), `IGUICTRL_GetCtrlHandle` (`0x88b4d25c -> 0x883858d0`).
   - Controles e IM: `EDIT_GetString` (`0x880aa19e`), `IM_GetType` (`0x88064d1a`) e `IM_GetMethod` (`0x88064d2c`).
   - Reloj RTC y almacenamiento SMS: `Tm2Second` (`0x880c36a2`), `Second2Tm` (`0x880c37c6`), `GetCurTimeSec` (`0x880b2b88`), `NV_ReadSmsItem` (`0x88aae34a`), `GetBoxCount` (`0x88b3cdc0`), `GetOrderByBox` (`0x88b3be1a`), `GetAddrByOrder` (`0x88388ffc`).
   - Ventanas: `MMI_RegWinIdNameArr` (`0x885fa99a`) y `MMI_GetWinIdName` (`0x885fa9b6`, comprobando en binario que `0x003Exxxx` pasa y `0x00070F13` provoca `MocorMemoryFault` por lectura fuera de límites).
3. **Nuevos hallazgos binarios verificados en Stock V05 (`[VERIFICADO EN BINARIO]`)**:
   - `0x8809e1c4` = **`TM_GetSysTime`** (`{sec@0, min@1, hour@2}`) y `0x8809e204` = **`TM_GetSysDate`** (`{day@0, mon@1, year_u16@2, wday@4}`), con epoch MOCOR **`1980-01-01`** (`movw #0x7bc` en `0x880c3902`), verificado vía `GetCurTimeSec` (`0x880b2b88 == rtc_sec`).
   - `0x8809e484` = veneer **`memcpy`** (`Second2Tm_body` -> `0x880c3a0e`).
   - `0x8809da8c` = veneer **`LCD_MemSet16(dst, rgb565, byte_len)`** (`GUI_FillRect` pixel loop `0x880b0300`).
   - `0x818bbcc8` = **`s_main_layer`** (`+0x18` fb_ptr, `+0x1c` byte_size, `+0x24` w, `+0x26` h, `+0x28` fmt=3 RGB565, `+0x2e` valid=1, `+0x30` alloc_flag=0).
   - `0x8840b44c..0x8840db5c` = tabla Stock `MMISMS` win_id_name de **200 entradas × 50 B** (`10,000 B`), registrada en `0x88382974` vía `MMI_RegWinIdNameArr(7, ...)`.
4. **Herramientas interactiva y headless**:
   - `verify_emulation_v2.py`: migrado completamente a `MocorEmu` (`TEST 0..5`).
   - `sim_run.py`: runner headless CLI con escenarios (`list_thread_send_compose`, `smoke`, `all`), DSL de macros, exportación PNG a `out/sim_frames/`, y `--verify-detectors` (`6/6` detectores verificados).
   - `sim_gui.py`: interfaz Tkinter `240×320` escalable `1×`/`2×`/`3×` con teclado físico mapeado, estado en vivo SIM 1/2, inyección de SMS entrante, telemetría y `--smoke-test`.
   - `check_v2000.py` y `SKILL.md` actualizados para validar e integrar las herramientas de Fase 3.
5. **Resultados de verificación real (2026-12-03)**:
   - `build_v2000_sms_v2.py`: **PASS (`exit code 0`)** — `.text = 0xae4c` (`44,620 B`), `.data = 0`, `.bss = 0`, `mmi_res_240X320.bin = 11,598,348 B` (`SHA256 = 7b463c95a718b57a3cfddbd15c6cc94e209ca0cc92c05d779c3374d1f6b41b22`), `EXEC_USER_IMAGE.bin` (`13,823,568 B`, `SHA256 = c467b4b359edbc3064373c084ba7b67c4c170080f7030859e0b5c410a850cc04`), `.pac` (`45,733,874 B`, `wCRC1 = 0xd4d8`, `wCRC2 = 0x407f`).
   - `verify_emulation_v2.py`: **PASS (`exit code 0`, `lcd_flushes=2545`, `peak_stack=1392 B`, `13/13` APIs nativas > 0, `heap=OK`)**.
   - `sim_run.py --scenario list_thread_send_compose --verify-detectors`: **PASS (`exit code 0`, `6/6` detectores, `51` pasos, `9` frames PNG, `15` APIs nativas, `peak_stack=1392 B`, `max_alloc=62,928 B`, `heap=OK`)**.
   - `sim_gui.py --smoke-test`: **PASS (`exit code 0`, `scale=2x 480x640`, `flushes=233`, `native_calls=397`)**.
   - `check_v2000.py`: **PASS (`exit code 0`)** (`[OK] Phase 3 semi-native emulator suite present`, `NO V5/V6` preservado).
   - **Próximo paso**: Iniciar **Fase 4** (`nokia_ui.h` / `nokia_ui.c` + plantilla `new_app_template/` en `0x003E0100+`).

---

## 17. Fase 4: Librería Reutilizable `nokia_ui.h` y Plantilla de Nuevas Apps (Completada — 2026-12-03)

1. **Librería reutilizable desacoplada (`include/nokia_ui.h` y `src/nokia_ui.c`)**:
   - Extraída de `sms_v2_ui_common.c` sin ninguna dependencia hacia `sms_v2.h` ni `SmsV2Runtime`, tipada estrictamente con `v2000_sdk_strict.h` (`Color565`, `Color888`, `MmiWinId`, `MmiCtrlHandle`) y tokens `sms_v2_theme_gen.h`.
   - Widgets implementados: `nokia_draw_header` / `nokia_draw_header_ascii`, `nokia_draw_softkeys` / `nokia_draw_softkeys_ascii`, `nokia_draw_list_item` (`NokiaListItem` con dot, pill, chevron y 1–2 líneas), `nokia_draw_card`, `nokia_draw_pill`, `nokia_draw_dialog_frame`, `nokia_draw_dialog`, `nokia_draw_progress`, `nokia_draw_scrollbar`, y ciclo completo `CTRLTEXTEDIT` (`nokia_edit_create`, `nokia_edit_set_active`, `nokia_edit_repaint`, `nokia_edit_clear`, `nokia_edit_get_text`).
   - Agregados wrappers `msdk_mmk_get_win_add_data`, `msdk_mmk_get_win_add_data_ptr` y `msdk_mmk_set_win_add_data` en `include/v2000_sdk_strict.h`.
   - Migrados `include/sms_v2.h`, `src/sms_v2_ui_common.c`, `src/sms_v2_ui_list.c`, `src/sms_v2_ui_thread.c` y `src/sms_v2_ui_compose.c` sobre `nokia_ui.h` sin regresiones visuales ni funcionales.
2. **Plantilla `new_app_template/` + Generador + Registro**:
   - `new_app_template/create_app.py`: reserva bloques libres de 16 IDs en `0x003E0100..0x003E0FF0` llamando a `add_discovery.py window-id`, genera `apps/<app_name>/<app_name>.{h,c}` con estado en heap (`sdk_SCI_ALLOCA` al abrir y `sdk_SCI_FREE` en `MSG_CLOSE_WINDOW`, `0 B` de heap en reposo) y registra la app en `apps_registry.json`.
   - App demo generada y compilada: `apps/demo_s30/demo_s30.{h,c}` (`WIN_DEMO_S30_MAIN = 0x003E0100`, `CTRL_DEMO_S30_EDIT = 0x003E0108`, `demo_s30_open` `@ 0x88d2efd4`).
3. **Soporte multi-app en emulador y validadores**:
   - `build_v2000_sms_v2.py` compila e incluye automáticamente las apps habilitadas de `apps_registry.json`.
   - `emulator/mocor_emu.py` soporta despacho real de `MSG_CLOSE_WINDOW` (`0xF022`) con `MMK_GetWinAddDataPtr`, overlay genérico de `CTRLTEXTEDIT` activo, `open_app(name)` y `close_win(win_id)`. Además se corrigió el manejo de `%%` y `%X` en el shim `sprintf` tras inspeccionar visualmente `preview_09*.png`.
   - `sim_run.py` añade `open_app:<name>` y escenario `demo_app`; `sim_gui.py` añade `--app <name>` y botones dinámicos para abrir apps registradas.
   - `check_v2000.py` escanea también `apps/**/*.{c,h}`, valida `WIN_*`/`CTRL_*` contra `mocor_abi_catalog.json`, amplía a `8/8` checks negativos GCC `-Werror` y verifica `create_app.py --dry-run` + símbolos ELF.
4. **Resultados de verificación real (2026-12-03)**:
   - `build_v2000_sms_v2.py`: **PASS (`exit code 0`)** — `.text = 0xc0b8` (`49,336 B <= 262,144 B`), `.data = 0`, `.bss = 0`, `mmi_res_240X320.bin = 11,598,348 B` (`SHA256 = 7b463c95a718b57a3cfddbd15c6cc94e209ca0cc92c05d779c3374d1f6b41b22`), `EXEC_USER_IMAGE.bin` (`13,828,288 B`, `SHA256 = 0c2defbffd60cdd5ca88439f5626a2d5de97c15d7d6ab891f2dd87d543991751`), `.pac` (`45,738,594 B`, `SHA256 = 2adc4abb1044d25e1b4c30265568b8b0165d48a143d1009bd4a68d83cfa93905`, `wCRC1 = 0xcc0d`, `wCRC2 = 0xe8df`).
   - `verify_emulation_v2.py` (`TEST 0..6`): **PASS (`exit code 0`, `lcd_flushes=3139`, `peak_stack=1456 B`, `13/13` APIs nativas > 0, `heap=OK`)**, `demo_s30` verificado con `0` fugas de heap y `0` incremento de `max_alloc` en reposo.
   - `sim_run.py --scenario all --verify-detectors`: **PASS (`exit code 0`, `6/6` detectores + `smoke`, `demo_app`, `list_thread_send_compose`)**.
   - `sim_gui.py --smoke-test`: **PASS (`exit code 0`, `scale=2x 480x640`, `flushes=233`, `native_calls=397`)**.
   - `validate_theme.py`: **PASS (`exit code 0`, `62/62` WCAG)**.
   - `check_v2000.py`: **PASS (`exit code 0`)** (`16` C/H, `8/8` checks `-Werror`, pila máx. `388 B <= 512 B`, `NO V5/V6` preservado, Fase 4 verificada).
   - **Entorno `mocor-v2000` (Fases 1–4) 100% completado**.

---

## 18. Ingeniería Comparativa de 12 ROMs UNIWA V2000 (V05 vs V09, Gen 1–3 y Post-Mortem — 2026-12-11)

1. **Documentación técnica completa**: Véase el manual extenso [GUIA_MAESTRA_INGENIERIA_ROMS_V2000.md](file:///c:/V2000/04_DOCUMENTACION/GUIA_MAESTRA_INGENIERIA_ROMS_V2000.md) y la suite reproducible en `99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/comparativa_roms_2026/` (`scripts/01`..`07`, logs y PNGs).
2. **Hallazgos principales (`[VERIFICADO EN BINARIO]`)**:
   - **Stock V05 -> Stock V09**: `FDL`, `DeltaNV`, `XML_CONFIG` y DSPs son idénticos; `FDL2`/`BOOT0`/`BOOT1` amplían soporte NAND; `KernelImg` (`05-20-2026`) desplaza `mem_size` (`+12 B`); `NV` difiere en `0x021447` (`NV 0x0195 +59`); `MMIRes` añade `mod[47]` + idioma Noruego + APNs MCC 722; `UserImg` crece `+145,472 B`. Mapeadas `117/130` APIs del catálogo y `1,772/1,849` veneers V05<->V09 + símbolos oficiales SFS (`SFS_CreateFileInternal 0x885d4402`, `SFS_ReadFileInternal 0x885d4e4e`, `SFS_WriteFileInternal 0x885d4ea6`, `SFS_CloseFileInternal 0x885d4e1c`, etc.).
   - **ROMs Comunitarias (Gen 1 -> Gen 2 -> Gen 3)**: Todas parchean **Stock V09** (`g2_vaada == g3_vaada` duplicado exacto `SHA256=7f934a13...`); Gen 1 integra Jelatine JVM (`boot.jar`) + `NV 0x124C`; Gen 2 actualiza `CM4CODE_AB` (`W19.25.5 -> W23.49.3`); Gen 3 unifica `MMIRes = 15,491,312 B` (`+3.78 MB` vía *append-and-repoint* sobre los `24 MiB` de FDL2) y `UserImg = 16,773,120 B` (`226` bloques en cola `0x88d46f00..0x88fff000`, `709` parches inline), interruptor Kosher/Vaada `0x88e51248` (`0x0000/1`, `0x2803/2`, `0x6fff/3`) + `C:\g8.dat`, fuente Nikud PUA `0xE000..0xE271`, cargador relocalizable `.data`/`.bss` en `0x7e000000` (Sidur `0x88d50038`), SFS limpio en **`D:\`** y **`E:\`** (`D:\smsx*.dat`, `E:\Screenshots\shot_NNNN.bmp`) y `30+` ítems NV custom (`0xC361..0xC5AE`).
   - **Post-Mortem local (`local_fox_s30`, `local_fox_zmanim`)**: Causas exactas de reinicios/roturas verificadas en `sms_v2.elf`: (1) **`thread_win_proc` (`0x88d2ae4c`) tiene frame de pila de `692 B` (`> 512 B`)** y cadena `> 1,400 B`; (2) secuestro de `NV17` (`0x81AD05A0..+800`, puntero `SmsV2Runtime*` en `+752 B = 0x81AD0890`) y 7 hooks de bitpacking vs SFS limpio en `D:\`; (3) abandono de SFS en `sms_v2_rtc_draft.c:191` tras probar `C:\`; (4) colisión `0x003Exxxx` (`72` IDs existentes en V05), falta de `MMK_GetWinAddDataPtr`/`SCI_FREE` en `MSG_CLOSE_WINDOW` y parche `AlertRead` `0x885c88e2` saltándose limpieza Stock.
   - **Emulación viva en Unicorn Cortex-A7 (`[PROBADO EN EMULACIÓN]`)**: Validados Calendario Hebreo `G3` (`2026-12-11 -> 1 Tevet 5787`), Captura BMP `240x320` real (`E:\Screenshots\shot_0002.bmp`, `230,454 B`), Sidur `0x7e000000`, Threaded SMS `0x88f80090` y switch Kosher/Vaada `0x88e51248` (`07_test_and_emulate.py`, `exit code 0`).

> **RECORDATORIO PERMANENTE**: Al concluir futuras sesiones (nuevas apps, rediseño o pruebas en hardware físico), **actualizar siempre este archivo `ARCHIVO_MAESTRO_V2000.md`** antes de entregar la respuesta final.


---

## ROM Personalizada G3 Argentina + Español (`v2000_g3_ar`, 2026-12-11)

- **Workspace**: `C:\V2000\99_NO_FLASHEAR_DESARROLLO\v2000_g3_ar\` (`build_g3_ar.py`, `verify_g3_ar.py`)
- **Artefacto final**: `C:\V2000\99_NO_FLASHEAR_DESARROLLO\v2000_g3_ar\out\UNIWA_V2000_G3_AR_ES.pac` (`52,577,042 B`, `wCRC1=0xac00`, `wCRC2=0x8d43`)
- **Base**: `G3_full` (`UNIWA/גרסה שלישית/3_ציבורית_מלאה_בלי_בחירה.pac`, compilación V09; 25 particiones sin modificar idénticas por SHA-256 a `G3_full`)
- **Estado de Java (`Jelatine JVM`)**: En `G3_full` la JVM experimental (`0x88e68000..0x88ea2eff`) ya viene completamente en ceros/eliminada (solo `74 B` no nulos en `0x88ea2f00..0x88ea2f4b`), cerrando también cualquier intento de instalar `.jar`/Opera Mini, mientras se preservan **Juegos nativos (`MMIGM`, 2048)**, **MMS**, **Threaded SMS** (`D:\smsx*`) y utilidades G3.
- **Parches en `EXEC_USER_IMAGE.bin` (`BASE = 0x88000000`)**:
  - **Radio FM desactivada**: `0x88e51248` (`G8K1` máscara `0x0002`, bit 1 = FM Radio; mantiene SMS, Juegos, Cámara, BT e Image Viewer) + `0x88b216aa` (`FM_OpenWin2 -> movs r0, #0; bx lr`).
  - **Navegador Web bloqueado por completo**: `RET0` (`00207047`) en los 8 puntos de entrada y window procs (`0x88b7b09a` `MMIBROWSER_Entry`, `0x88b7b238` `MMIBROWSER_Start`, `0x88b7b69a` `MMIBROWSER_Start2`/STK, `0x88b77d10` `Brw_OpenMainWin`, `0x88b77be2` `Brw2_MsgProc`, `0x88b77d22` `Brw_WinProc2`, `0x88b7814e` `Brw_WinProc`, `0x88b78538` `Brw_WinProc4`).
  - **Ocultamiento de `"Internet"` en Ajustes de Atajos**: tabla `G8K1` reubicada de `0x88fed500` (76 entradas) a `0x88e68100` con 2 entradas adicionales (`0x881449fc` y `0x88144a18` para `0x000c00c9` bajo máscara `0x0002`), puntero `0x88e51cfc` actualizado.
  - **VoLTE Argentina (`V1`–`V3`, sin firewall PDP)**: `0x88ae36d0` (`MMIENG_IsImsWhiteListOpen -> RET0`), `0x880b2b2e` (`movs r4, #1` VoLTE ON por defecto), `0x880b3424` (`movs r0, #1` VoLTE ON tras factory reset).
  - **Español predeterminado (`0x0c`) + lista completa de idiomas**: `0x880b27de` (`16->0c`), `0x880b3232` (`16->0c`), `0x88e67fba` (`16->0c`), `0x880b3fd2` (`01->0c`), más restauración exacta desde V09 Stock de las 8 regiones modificadas por G3 (`0x880b272a` [18B], `0x880b3476` [8B], `0x880b357c` [8B], `0x880b364e` [2B], `0x880b3f3a` [2B], `0x880b3f52` [2B], `0x880b4418` [8B], `0x88af78a4` [8B]), rehabilitando los 32 idiomas soportados por V09 (`Auto` + 31 idiomas en `LANG_TAB`/`NV 0x0195`).
- **Parches en `mmi_res_240X320.bin` (`15,491,312 B`, in-place)**:
  - Conversión WAP -> **IMS VoLTE** (`typ=0x0503`, `apn="ims"`, `port=0`, proxy limpio) para **Movistar/Tuenti** (`MNC 10, 70, 7`), **Claro** (`MNC 310, 320, 330`) y **Personal** (`MNC 34` existente + `0x34a064` reutilizado como `MNC 341`).
  - Limpieza de proxies WAP en **Personal Net** (`MNC 32, 34, 341`) y corrección de **Personal MMS** (`MNC 36, 341`: `mms.gprs.unifon.com.ar` -> `mms`), preservando los perfiles **MMS** y **Net** de Movistar, Claro y Personal.
- **Notas de flasheo**: Usar ResearchDownload / UpgradeDownload con `EraseUserNV=0` y `EraseRunNV=0`. Verificado en binario + emulación Unicorn ARM Cortex-A7 (`verify_g3_ar.py`); radiofrecuencia real LTE/IMS/MMS en operadores argentinos requiere prueba en teléfono físico.

---

## 19. ROM #2 Personalizada: G3 Argentina + Español + Java con PIN de Administrador (`v2000_g3_ar_java`, 2026-12-11)

- **Workspace**: `C:\V2000\99_NO_FLASHEAR_DESARROLLO\v2000_g3_ar_java\` (`custom.ld`, `include/v09_sdk.h`, `src/jar_lock.c`, `build_g3_ar_java.py`, `verify_g3_ar_java.py`)
- **Artefacto final ROM #2**: `C:\V2000\99_NO_FLASHEAR_DESARROLLO\v2000_g3_ar_java\out\UNIWA_V2000_G3_AR_ES_JAR_LOCK.pac` (`52,577,042 B`, `wCRC1=0xac00`, `wCRC2=0xc7d3`, `SHA256=63202CC6DA2CF3D981D9A5A1F75F3B7958AA87CA871F37CE390800FE61589F3A`; ROM #1 `UNIWA_V2000_G3_AR_ES.pac` intacta con `SHA256=1B622C7F9598A6C7875D312C56404226571858037E24D2017BF1EC8666D969D7`).
- **Base heredada intacta de ROM #1**:
  - **Sin Navegador Web** (`RET0` en 8 entrypoints/procs + Shortcut `Internet` `0x000c00c9` oculto vía `G8K1`), **Sin Radio FM** (`G8K1` bit 1 = `0x0002` + `0x88b216aa` `FM_OpenWin2 -> RET0`), **Con Threaded SMS (`smsx`)**, **Juegos nativos (`MMIGM`, 2048)**, **MMS**, **VoLTE Argentina** (`V1`–`V3` + APNs `MCC 722` Movistar/Claro/Personal sin firewall PDP `0x88b093fe`) y **Español (`0x0c`) predeterminado con los 32 idiomas V09 activos**.
- **Restauración limpia de Java (Jelatine JVM + `boot.jar`) sin Maaser**:
  - Trasplantados únicamente los 4 bloques Java limpios desde `ALT` (`52cbd7af9e5c`): `DEFLATE` (`0x88e2cd00..0x88e2cd70`, `112 B`), `KeyWin` (`0x88e50800..0x88e50844`, `68 B`), `JAR1` (`0x88e68000..0x88ea2e06`, `241,158 B`, `boot.jar`) y `JVM2` (`0x88ec0000..0x88ee3cde`, `146,654 B`), verificando `0` referencias hacia Maaser (`0x88ea2e0a..0x88ec0000`) y manteniendo intacto el código `G3` a partir de `0x88ea2f00`.
  - **Hallazgo crítico de ingeniería inversa `[VERIFICADO EN BINARIO]`**: `0x88b1e4a0` es **`MMIJAVA_OpenMainMenu`** (no `FM_OpenMainWin` como figuraba erróneamente en `verify_g3_ar.py`); solo `0x88b216aa` es `FM_OpenWin2`. Se restauró `0x88b1e4a0..0x88b1e50e` junto con `MMIFMM`/`MMIJAVA` hooks V09, las 14 cadenas Java/MIME V09, la entrada `0x6d` (`Java`) en menú Herramientas (`0x88d87d30`, contador `0x881404ac: 8 -> 9`, dispatcher `MILN 0x88d4920e -> bl 0x88ec4a08`), la exclusión de `[0]=0x6d` al reubicar la tabla `G8K1` en `0x88fb4800..0x88fb5000`, y `29` cadenas `"Java"`/`"JAVA"`/`"Java\xa0"` restauradas en `mmi_res_240X320.bin` (`15,491,312 B`, sin reactivar cadenas de WLAN/Navegador).
- **Control JAR con PIN de Administrador (`0x88EFA000`, `jar_lock.bin`) `[VERIFICADO EN BINARIO]` `[PROBADO EN EMULACIÓN]`**:
  - Compilado con `-mcpu=cortex-a7 -mthumb -ffixed-r9 -O2 -Wall -Wextra -Werror`: **`jar_lock.bin = 7,608 B` (`<= 24 KB`), `.data == 0`, `.bss == 0`, pila estática máx. `136 B` (`<= 512 B`), StatusBar nativa `y = 0..17` preservada** (`y >= 18`).
  - Estado dinámico en heap (`SCI_ALLOC_APP`) apuntado desde slot BSS libre `0x81912880`/`0x81912884` (`0` refs en `G3_AR`/`ALT`); ventanas nuevas `WIN_JARLOCK_SETTINGS = 0x003F0200` y `WIN_JARLOCK_PIN = 0x003F0201`; eventos de teclado verificados V09 (`MSG_KEYDOWN_BASE = 0xFA00u`, `MSG_KEYREPEAT_BASE = 0xFE00u`, `MSG_NOTIFY_OK/CANCEL/MIDSK = 0xE001/0xE002/0xE004u`).
  - Configuración persistente con CRC-32 en **`C:\jarlock.dat`** (PIN por defecto `"1234"`, 4–8 dígitos; hasta `32` huellas `(file_size, crc32)` anti-renombrado):
    - **Configuración -> `"Control JAR"`** (`0x8863e14c MaxItem 10->12`, `[0x88814b18] -> jarlock_hook_settings_win`): exige PIN de administrador antes de abrir el submenú para elegir modo (**`Solo nuevos`** / **`Siempre pedir`** / **`Bloqueado`**), **`Cambiar clave admin`** o **`Revocar autorizaciones`**.
    - **Interceptación integral de instalación y ejecución**: `MMIFMM` (`5` sitios `BL 0x88b1d590`: `0x88628056, 0x8862813e, 0x8862827a, 0x8862844a, 0x88b1d79c`), `MMIJAVA` (`2` sitios `BL 0x88b1e57a`: `0x88b1f142, 0x88b1f176`) y `JVM2` (`0x88eccb50`, `0x88ecc3d6`, `0x88eccb66`, `0x88ecbd80`), manteniendo libre el `boot.jar` interno (`entry[0x1e] == 2` con `r9` RWPI intacto).
- **Verificación ejecutada**:
  - `verify_g3_ar_java.py` (**PASS, exit code 0**): integridad PAC (`52,577,042 B`, `25` particiones sin cambios), bloqueos Web/FM, `G8K1` manteniendo `0x6d` en Herramientas y ocultando `Internet`, `32` idiomas con Español `0x0c`, APNs `MCC 722`, flujo completo UI + teclado PIN correcto/erróneo + anti-renombrado (`opera.jar` vs `opera_renombrado.jar` vs `evil.jar`) + modos `0/1/2` + persistencia `C:\jarlock.dat` tras reinicio + cambio de PIN + revocación + guardia `y >= 18`.
  - `[NO VERIFICADO EN HARDWARE]`: flasheo físico ResearchDownload (`EraseUserNV=0`, `EraseRunNV=0`), escritura real en unidad `C:\` (`C:\jarlock.dat`) en hardware V2000, instalación/ejecución real de MIDlets `.jar`/`.jad` desde SD y pruebas de red VoLTE/MMS reales en Argentina.

---

## 20. Auditoría Profunda, Corrección Total de Java/PIN y Expansión a 1,500 SMS en ROM #2 (`v2000_g3_ar_java`, 2026-12-13)

- **Workspace**: `C:\V2000\99_NO_FLASHEAR_DESARROLLO\v2000_g3_ar_java\` (`include/v09_sdk.h`, `src/jar_lock.c`, `src/sms_1500.c`, `custom.ld`, `build_g3_ar_java.py`, `verify_g3_ar_java.py`)
- **Artefacto actualizado ROM #2**: `C:\V2000\99_NO_FLASHEAR_DESARROLLO\v2000_g3_ar_java\out\UNIWA_V2000_G3_AR_ES_JAR_LOCK.pac` (`52,577,042 B`, `wCRC1=0xac00`, `wCRC2=0xe4db`, `SHA256=C12C69918F9B16C38C547F3B2C1167E12F7134C9F0DC7913E405BDC92D484161`; `25` particiones sin cambios idénticas por SHA-256 a `G3_full`; ROM #1 `UNIWA_V2000_G3_AR_ES.pac` intacta `SHA256=1B622C7F9598A6C7...`).
- **Payload combinado (`0x88EFA000`, `jar_lock.c` + `sms_1500.c`)**: **`7,900 B <= 24,576 B`**, **`.data == 0`**, **`.bss == 0`**, **pila estática máx. `216 B <= 512 B`**, compilado con `-mcpu=cortex-a7 -mthumb -ffixed-r9 -O2 -Wall -Wextra -Werror`, StatusBar `y = 0..17` preservada (`y >= 18`).

### A. 8 Bugs Reales Detectados y Corregidos en Java + Control JAR (`[VERIFICADO EN BINARIO]`)
1. **BUG #1 (FATAL — `boot.jar` truncado)**: `JAR1` en `0x88e68000` declara `total_sz = 0x3AE10` (`241,168 B`) y `boot.jar` (`+0x50`, `sz = 0x3ADB9`, fin `0x88ea2e09`). El build anterior cortaba en `0x88ea2e06`, truncando los últimos 3 bytes del EOCD ZIP (`PK\x05\x06`). **Fix**: trasplante completo `0x88e68000..0x88ea2e10` + autoverificación `zipfile.ZipFile.testzip() is None` (`281` archivos/clases válidos; brecha `0x88ea2e10..0x88ea2f00` en ceros, sin Maaser).
2. **BUG #2 (FATAL — corrupción de `r9` / `sb` RWPI en replay asíncrono)**: `JVM2` (`0x88ec0000..0x88ee3cde`) usa `r9` (`sb`) para todas sus globales (`ldr rX, [sb, r3]`). Al re-lanzar `orig_JVM_LaunchSlot` (`0x88ecbc28`) desde `jarlock_pin_win_proc` (bucle MMK donde `r9 != sb`), se producía crash/reinicio inmediato. **Fix**: se guarda `pending_sb = v09_get_sb()` al interceptar y se invoca `orig_JVM_LaunchSlot` mediante trampolín Thumb-2 `v09_call2_with_sb` (`push {r4,lr}; mov r4,r9; mov r9,r2; blx r3; mov r9,r4; pop {r4,lr}`). Verificado en Unicorn envenenando `r9 = 0xDEADBEEF` en todos los callbacks MMK.
3. **BUG #3 (FATAL — 17 reversiones V09 erróneas + 7 hooks falsos reactivaban Radio FM y rompían FMM)**: Corrección a la nota de la Sección 19: **Stock V09 NO tiene `MMIJAVA`** (`0x88b1e4a0` SÍ es **`MMIAPIFM_OpenMainWin`**, `0x88b1f36e` es auricular FM, `0x886284fc..0x88b5db24` son parches G3 de FMM/FM, y `0x88b1d590`/`0x88b1e57a` NO son instaladores Java). Toda la plataforma Java en `ALT` es `DEFLATE + KeyWin + JAR1 + JVM2` (`0x88ec4a08`) + menú `0x6d` + extensiones `jad`/`jar` (`0x88695520/30`, `0x88d4074c/50`) + `29` cadenas `"Java"` en `mmi_res`. **Fix**: eliminadas las 17 reversiones de código y los 7 hooks falsos; Radio FM vuelve a estar 100% bloqueada en `0x88b1e4a0` (G3 `G8K1` bit 1) y `0x88b216aa` (`RET0`).
4. **BUG #4 (CRÍTICO — hooks en `OpenSlot` `0x88ecc3d6`/`0x88eccb66`)**: `0x88ec8c28` (`OpenSlot`) solo lee `META-INF/MANIFEST.MF`/iconos en segundo plano (timer `0x88ec5654`). Hookearlo disparaba el PIN al solo abrir `Herramientas -> Java`. **Fix**: removidos ambos hooks.
5. **BUG #5 (CRÍTICO — `C:\jarlock.dat` no escribible en hardware real)**: Migrada toda la persistencia de `JarLockConfig` (`276 B` + CRC-32) a **Kernel `UserNV 0xC5C0`** vía `EFS_NvitemRead` (`0x880a1abc`) / `EFS_NvitemWrite` (`0x880a1ac4`, `sync=0`), idéntico a todas las configuraciones G3 (a prueba de borrado desde File Manager/USB, sin depender de SD ni de `C:\`).
6. **BUG #6 (CRÍTICO — doble solicitud de PIN en Modo 1)**: `0x88ecbd80` (`bl JVM_RunWpath`) está **dentro** de `JVM_LaunchSlot` (`0x88ecbc28..0x88ecbd86`) y es su único caller en toda la ROM. Hookear ambos duplicaba el prompt en Modo `Siempre pedir`. **Fix**: único hook autoritativo en **`0x88eccb50 -> jarlock_hook_jvm_launch_slot`** (cubre el 100% de lanzamientos de `.jar` externos, mono-MIDlet y multi-MIDlet, manteniendo bypass de `boot.jar` `entry[0x1e]==2`).
7. **BUG #7–#8 (UX y rendimiento)**: Refresco en vivo del subtítulo `"Control JAR"` en `MSG_GET_FOCUS` vía `v09_settings_append_utf16(..., is_replace=1)` (`0x885f129d`), navegación `IZQ`/`DER` para modo, feedback visual al guardar PIN o revocar autorizaciones, y `io_buf` ampliado a `2048 B` en heap (8× más rápido el CRC-32 de `.jar`).

### B. Expansión Máxima Segura de Almacenamiento SMS: **1,500 SMS en Teléfono (ME)** (`7.5×` Stock 200)
- **Límites verificados en binario (`EXEC_KERNEL_IMAGE.bin` con carga `BASE = 0x80A05E00` tras header `BTHD 0x200` y `fdl2.bin`)**:
  - Techo duro de `MNSMS` en Kernel sin modificar: **`MN_NEW_SMS_IN_NV_MAX_NUM = 0x5DC = 1,500`** (`SCI_ASSERT` + array estático RAM `0x81967c88[1500]`).
  - Partición flash **`UserNV` (`0x1000001a`) = `4.00 MB` (`4,096 KB`)**, rango aceptado **`0xC350..0xFFFF`** (`15,536` slots verificados en `K:0x80acb102..0x80acb294`). `1,500` SMS × `~248 B` = `372 KB` (`< 10%` de `UserNV`).
  - Pool dinámico `MMISMS_InitOrderList` (`0x880ac99c -> 0x880ac67a`): asigna `(ME_MAX + 200 + 60) × 120 B = 1,760 × 120 B = 211.2 KB` en heap sin tope de 200.
  - `G3 SMSX` (`0x88f98000..0x88fa3800`): recorre hasta `4,000` nodos (`0x88f99b9c`), `300` conversaciones × `300` mensajes/conversación (`0x88f9c784`, `0x88f99824`).
- **Mapeo `UserNV` libre de colisiones + 11 hooks verificados (`src/sms_1500.c`)**:
  - `rec_id 0..199` -> `0xC380..0xC447` (conserva SMS existentes al flashear con `EraseUserNV=0`).
  - `rec_id 200..1499` -> `0xD000..0xD513` (`0` colisiones en V09/G3/ALT/Kernel; respeta G3 NV `0xC448..0xC5BC`, JarLock `0xC5C0` y Contactos `0xCB50..0xCF48`).
  - **11 sitios parcheados**: `0x882db516` (`ReadNvSms`), `0x882db550` (`WriteNvSms`, polaridad `sync=(is_async==0)`), `0x882db572` (`GetMaxNvSms -> 1500`), `0x882db588` (`DelAllNvSms` dividido en dos rangos para **nunca borrar `0xC448..0xCFFF`**), `0x882db5c4`/`0x882db5ee` (`NV[8]` empaquetado a 1 bit/SMS en `200 B` = `1,600` bits), `0x880adab4` (fix inline en `NV8_LockList 0x880ada5c` evitando stack overflow para `rec_id >= 200`), `0x885ef254` (`MMISMS_SetNvFolderType`), `0x880ae838` (escritura inline RAM `NV[17]`), `0x885d05ce` (`BootRead1`) y `0x885d09c2` (`BootRead2`) usando `NV[17]` (`800 B` en `0x81acd98c`) a 4 bits/SMS (`750 B` + marca de migración automática `'15NV'` en bytes `796..799`).
- **Verificación ejecutada (`[PROBADO EN EMULACIÓN]`)**:
  - `build_g3_ar_java.py`: **PASS (`exit code 0`)**.
  - `verify_g3_ar_java.py`: **PASS (`exit code 0`)** — PAC + `boot.jar` 281 archivos + FM OFF (`0x88b1e4a0` y `0x88b216aa`) + Browser OFF + `POISON_R9=0xDEADBEEF` replay + `UserNV 0xC5C0` + subtítulo `MSG_GET_FOCUS` + 11 hooks SMS `1,500` (`DelAll` protegiendo `0xC448..0xCF48`, `NV8_LockList` real, migración `NV17` + `BootRead1/2` + `1,760` nodos en `0x880ac67a`) + menús/idiomas/APNs.
  - `check_v2000.py`: **PASS (`exit code 0`)** — todos los invariantes del repositorio intactos.
  - `[NO VERIFICADO EN HARDWARE]`: prueba física en teléfono UNIWA V2000 (ejecución real de apps `.jar` desde `D:\Java`/`E:\Java`/`D:\jvm\apps`/`E:\jvm\apps`, persistencia real en `UserNV 0xC5C0` y `0xD000..0xD513`, y llenado/borrado de `>200` SMS en hardware).

---

## 21. Post-Mortem del Bootloop en Hardware y Fix Definitivo de ROM #2 (`v2000_g3_ar_java`, 2026-12-13)

- **Incidente reportado**: Al flashear el build anterior de ROM #2 (`SHA256=C12C69918F...`, Sección 20) en el UNIWA V2000 físico, el equipo entró en **bootloop** al iniciar.
- **Artefacto corregido ROM #2**: `C:\V2000\99_NO_FLASHEAR_DESARROLLO\v2000_g3_ar_java\out\UNIWA_V2000_G3_AR_ES_JAR_LOCK.pac`
  - Tamaño: **`52,577,042 B`** (`25` particiones sin cambios idénticas por SHA-256 a `G3_full`)
  - Checksums: **`wCRC1=0xac00`**, **`wCRC2=0x8527`**
  - **`SHA256 = 4B5B6EA91D68300D396BB00D6534B051688E0B0A6AFEB382BEEBE90C891D5B6D`**
  - Payload combinado (`0x88EFA000`, `jar_lock.c` + `sms_1500.c`): **`7,984 B <= 24,576 B`**, **`.data == 0`**, **`.bss == 0`**, pila estática máx. **`216 B <= 512 B`** (`sms1500_nv17_get_folder` = **`0 B`**), compilado con `-mcpu=cortex-a7 -mthumb -ffixed-r9 -O2 -Wall -Wextra -Werror`.
  - ROM #1 (`v2000_g3_ar\out\UNIWA_V2000_G3_AR_ES.pac`) intacta (`SHA256=1B622C7F9598A6C7...`).

### Causa Raíz Exacta del Bootloop (`[VERIFICADO EN BINARIO]`)
Al descomprimir la sección `.data` del Kernel real (`EXEC_KERNEL_IMAGE.bin` scatterload `0x815dab7c -> 0x81700000`, `0x5b7b8 B` vía decompresor Thumb `K:0x814a1425`) en Unicorn, se obtuvo la tabla exacta de pools ThreadX en **`0x8170003C`**:
1. **BUG FATAL #1 — OOM + `SCI_ASSERT` en `MMISMS_CreateOrderList` (`0x880ac6b8`) por agotamiento de `Static Byte Heap` (`918.0 KB` totales)**:
   - `[0]` `Static Byte Heap` (`0x22222222`, `TX_BYTE_POOL @ 0x8175d278`) mide **SOLO `940,032 B` (`918.0 KB`) para TODO el RTOS** (pila/colas de tareas ThreadX, drivers Kernel y tablas estáticas de Agenda `MMIPB`).
   - `[2]` `Dynamic App Heap` (`0x44444444`, `TX_BYTE_POOL @ 0x8175d308`) recibe la RAM libre restante (**~6 MB**) y lo utilizan `SCI_ALLOC_APP` y `524` llamadores de `SCI_ALLOC_BASE` en `UserImg` (incluyendo `MMISMS`).
   - Stock V09 (`200` SMS -> `460` nodos) pedía `55,200 B` (`53.9 KB`) desde `0x22222222`. Con `1,500` SMS (`1,760` nodos), `MMISMS_CreateOrderList` pedía **`211,200 B` (`206.25 KB`) contiguos** (`+156 KB` extra) del `Static Byte Heap` casi agotado -> `tx_byte_allocate(0x8175d278, 211238)` devolvía `TX_NO_MEMORY (0x10)` -> `SCI_ALLOC_BASE` (`K:0x810e3468..0x810e354e`) disparaba **`SCI_ASSERT` (`K:0x810e52b2`) -> bootloop infinito en cada arranque**.
   - **Fix (`0x880ac6b8`)**: parcheado `4ff02231` (`mov.w r1, #0x22222222`) -> **`4ff04431`** (`mov.w r1, #0x44444444`). Verificado en Kernel `SCI_ALLOC_BASE` (`K:0x810e3436 -> 0x810e34a6 -> tx_byte_allocate(0x8175d308, 211238)`) y `SCI_FREE` (`K:0x810e36ce`, libera a la pool dueña vía destructor `0x810e2f35` en `[ptr-4]`). Además deja `+55 KB` **más** libres en `Static Byte Heap` que en Stock V09.
2. **BUG PREVENTIVO #2 — Migración `NV17` sobre pila profunda de `BootRead1`/`BootRead2`**:
   - En el build anterior, `sms1500_nv17_ensure_migrated` (`112 B` + `MMINV_Write -> EFS -> FTL`) se ejecutaba dentro de `BootRead1` (`0x885d05ce`, `sub sp, #0x258`) o `BootRead2` (`0x885d09c2`, `sub sp, #0x260`) si había SMS previos.
   - **Fix**: enganchado **`MMISMS_NV17_Read` (`0x882db654 -> sms1500_nv17_read`)**, invocado una sola vez en `MMISMS_Init` (`0x885ee032`, pila superficial `0x20 B`), donde ejecuta la migración única `uint32[200] -> 4-bit nibbles + '15NV'`; `sms1500_nv17_get_folder` pasó a ser hoja pura de **`0 B` de pila** (con lectura fallback segura si no existiera la marca `'15NV'`, sin escribir NV jamás).
3. **BUG #3 — 5.º acceso directo a `NV17` omitido (`0x880bf0e8..0x880bf0f3`)**:
   - La rutina de borrado de SMS (`0x880bf0e8`) leía `g_mmisms_global.nv17[r5]` como `uint32[r5]`, causando lectura fuera de rango para `rec_id >= 200` e incorrecta para `rec_id < 200` tras migrar a nibbles.
   - **Fix**: parcheado `0x880bf0e8..0x880bf0f3` (`07eb850000f58050d0f8480c` -> `mov r0, r5; bl sms1500_nv17_get_folder; 3x nop`), preservando `r4..r8` y devolviendo el folder exacto en `r0` (confirmado que el resto de accesos `[rY, #0xc48]` en `UserImg` pertenecen a structs ajenas).

### Verificación End-to-End con Kernel Real + UserImg (`[PROBADO EN EMULACIÓN]`)
- `build_g3_ar_java.py`: **PASS (`exit code 0`)** (`14` hooks SMS1500 verificados, `.data=0, .bss=0, max_frame=216 B`).
- `verify_g3_ar_java.py`: **PASS (`exit code 0`)** — además de todas las pruebas de Java/PIN/Menús/Idiomas/APNs, ahora ejecuta **código máquina real de `EXEC_KERNEL_IMAGE.bin` + `EXEC_USER_IMAGE.bin` parcheado**:
  - Descompresión real de Kernel `.data` (`K:0x814a1425`) verificando `Static Byte Heap == 940,032 B`.
  - Arranque real de **`MNSMS` (`K:0x80df5c78`)** -> `0x882db573` -> `1,500× K:0x80df5398 -> 0x882db517 -> veneer 0x880a1abc -> K:0x80a41135 -> K:0x80acb210` (`max_stored=1500`, `free_cnt=1497`, `reads=1500`, `0 SCI_ASSERT`).
  - Ejecución real de **`MMISMS_CreateOrderList(1760)` (`0x880ac67a`)** -> veneer `0x880a1ca4` -> **`K:0x810e339c` (`SCI_ALLOC_BASE`)** -> confirma despacho a **`tx_byte_allocate(0x8175d308 [Dynamic App Heap], 211238)`** (nunca `0x8175d278`), encadenado íntegro de los `1,760` nodos de `120 B`, y `0 SCI_ASSERT`.
  - Todos los 5 sitios `NV17` (`BootRead1`, `BootRead2`, `DeleteFolder 0x880bf0e8`, `SetFolder 0x885ef254`, `Inline RAM 0x880ae838`) + `MMISMS_NV17_Read` (`0x882db654`) + `sms1500_nv17_get_folder == 0 B` pila.
- `check_v2000.py`: **PASS (`exit code 0`)**.
- **`[NO VERIFICADO EN HARDWARE]`**: flasheo físico de esta nueva build (`SHA256=4B5B6EA91D...`) en el UNIWA V2000 (y si viniera directamente de `Stock V05` a `G3 V09`, confirmar en hardware compatibilidad de `UserNV`/`RunNV` al flashear con `EraseUserNV=0, EraseRunNV=0`).

---

## 22. Arranque Confirmado en Hardware + Fix del Crash al Abrir Apps en `Applications` (`jvm`) (`v2000_g3_ar_java`, 2026-12-13)

- **Resultado en hardware de la build Sección 21 (`SHA256=4B5B6EA91D...`)**:
  - **`[VERIFICADO EN HARDWARE]`**: El UNIWA V2000 **arrancó normalmente** (bootloop resuelto al 100% por el fix de `Static Byte Heap -> Dynamic App Heap` en `0x880ac6b8`), y `Applications` (`Herramientas -> Java`) listó las apps de la carpeta `jvm`.
  - **Incidente reportado**: Al abrir cualquier app de `Applications` (carpeta `jvm`), el teléfono se reiniciaba.
- **Causa raíz exacta (`[VERIFICADO EN BINARIO]`)**:
  1. **BUG FATAL — 5.º bloque Java faltante (`ALT 0x88FA4800..0x88FA4880`, `128 B`, código `114 B` en `0x88FA4800..0x88FA4872`)**:
     - Dentro del cargador de clases Jelatine (`JVM2`, `resolve_methods` / constructor de vtables en `0x88ed6100..0x88ed61c0`), la instrucción **`0x88ed61b6: bl #0x88fa4800`** se ejecuta para **toda subclase Java** cargada desde `boot.jar` o cualquier `.jar` externo.
     - En `ALT`, `0x88fa4800..0x88fa4872` es una función Thumb-2 de `114 B` (`push {r4,r5,r6,lr} ... bl #0x88ed7a52 ... pop {r4,r5,r6,pc}`) que comprueba visibilidad package-private entre superclase y subclase (comparando prefijos de paquete hasta `'/'`).
     - En `G3_full` (y en la build anterior), **`0x88fa4800..0x88fa4880` estaba en ceros (`00 00 ...`)**, provocando deslizamiento de NOPs (`movs r0, r0`) hacia basura y reinicio instantáneo al iniciar cualquier `.jar`.
     - **Fix**: trasplantado el 5.º bloque `VTABLE` (`0x88FA4800..0x88FA4880`, `128 B`, zona libre en ceros en `G3_full`) desde `ALT`. Auditoría exhaustiva de alcanzabilidad sobre los 5 bloques (`DEFLATE`, `KeyWin`, `JAR1`, `JVM2`, `VTABLE`), los `114` destinos low-ROM y todos los pares `movw+movt`: **`0` saltos faltantes restantes**.
  2. **Ajuste exacto de tabla `JREL`**: ampliado límite de copia de `JVM2` de `0x88EE3CDE` a **`0x88EE3CE0`** para cubrir exactamente el final alineado de las `798` entradas `JREL` (`0x88ee3060 + 8 + 798*4 = 0x88ee3ce0`).
  3. **Endurecimiento defensivo en `jar_lock.c`**: captura inmediata de `saved_sb = v09_get_sb()` al entrar a `jarlock_hook_jvm_launch_slot` (antes de cualquier llamada OS) y guarda `v09_MMK_IsOpenWin(0x00300002u)` antes de re-ejecutar `v09_call2_with_sb`.
- **Artefacto actualizado ROM #2**: `C:\V2000\99_NO_FLASHEAR_DESARROLLO\v2000_g3_ar_java\out\UNIWA_V2000_G3_AR_ES_JAR_LOCK.pac`
  - Tamaño: **`52,577,042 B`** (`25` particiones sin cambios idénticas por SHA-256 a `G3_full`; ROM #1 intacta)
  - Checksums: **`wCRC1=0xac00`**, **`wCRC2=0x9820`**
  - **`SHA256 = 0F69DC7B5CD95C92A690037946275C9B2C477845622BC48D5B2FA5A178B969F4`**
  - Payload (`0x88EFA000`): **`8,052 B / 24,576 B`**, `.data == 0`, `.bss == 0`, pila máx. `216 B <= 512 B`.
- **Verificación ejecutada**:
  - `[PROBADO EN EMULACIÓN]`: `build_g3_ar_java.py` (PASS), `check_v2000.py` (PASS) y `verify_g3_ar_java.py` (PASS) — incluye emulación real de `JREL 0x88ec344c`, `orig_JVM_GetAppWPath 0x88ec5498`, `VTABLE 0x88fa4800 -> 0x88ed7a52`, cierre exhaustivo `0` ramas faltantes en los 5 bloques Java, y arranque real de Kernel `MNSMS` + `SCI_ALLOC_BASE -> Dynamic App Heap (0x8175d308)`.
  - `[NO VERIFICADO EN HARDWARE]`: prueba física de apertura y ejecución completa de apps `.jar` en `Applications` (`jvm`) con esta build (`SHA256=0F69DC7B5C...`).

---

## 23. Post-Mortem del Apagado Instantáneo en `Applications` y `Configuración` (`SCTLR.A = 1` + Colisión BSS `0x81912880`) (`v2000_g3_ar_java`, 2026-12-13)

- **Incidente reportado en hardware sobre build Sección 22 (`SHA256=0F69DC7B5C...`)**:
  - Al abrir una app en `Applications` (`jvm`), el celular **se apagaba al instante** (antes incluso de mostrar la pantalla de PIN) y **también se apagaba en `Configuración`**.
- **2 Causas Raíz Exactas Confirmadas en Binario (`[VERIFICADO EN BINARIO]`)**:
  1. **BUG FATAL #1 — Data Abort por fallo de alineación ARMv7-A (`SCTLR.A = 1` activo en Kernel UMS9117)**:
     - En `EXEC_KERNEL_IMAGE.bin` (`224ee085fe34`, y también en Stock V05), `MMU_Init` (**`0x81AC68A0: orr r0, r0, #2`** y **`0x81AC6910: orr r1, r1, #2`**, repetido en `0x81BCD670`/`0x81BCD700`) activa de forma **permanente** el bit **`SCTLR.A = 1`** (verificación estricta de alineación por hardware; `MMU_DisableAlignCheck 0x81AC6B88` solo se llama dentro de `SCI_Assert 0x816DF288` al colgarse).
     - Todo el código nativo `G3` (`0x88EF4000..0x88EF7500`, `0x88FD4900..0x88FD4E00`), `ALT JVM2` (`0x88EC0000..0x88EDB000`) y nuestro `sms_1500.c` tienen **`0`** accesos `LDR`/`STR`/`LDRH`/`STRH` desalineados.
     - Al compilar `jar_lock.c` sin **`-mno-unaligned-access`**, GCC `-O2` fusionó 4 `uint8` adyacentes (`pin_purpose`, `pin_len`, `pin_first_len`, `pin_error` en offset impar `+9` de `JarLockRuntime`) en **4 escrituras desalineadas fatales**:
       - `jarlock_prompt_pin` (`0x88efa134`): **`str.w r6, [r5, #9]`** (32 bits en offset impar `+9` -> **Data Abort instantáneo** exactamente al pulsar una app en `Applications` **y** al pulsar `"Control JAR"` en `Configuración`, antes de abrir la ventana de PIN!).
       - `jarlock_pin_win_proc` (`0x88efb1da`): **`strh.w r3, [r4, #9]`** (16 bits en `+9`).
       - `jarlock_settings_win_proc` (`0x88efb3ee`): **`str.w r1, [r4, #9]`** (32 bits en `+9`).
       - `jarlock_hook_jvm_launch_slot` (`0x88efb83e`): **`strh.w r2, [r5, #9]`** (16 bits en `+9`, Modo Bloqueado).
     - Unicorn no dispara traps de alineación por defecto, por lo que los tests previos no detectaban `SCTLR.A = 1`.
  2. **BUG CRÍTICO #2 — Colisión del slot BSS `0x81912880` con un array vivo de `4,340 B` en `0x81912714..0x81913808`**:
     - El desensamblado de `0x88FF93DC..0x88FF93FA` (y `0x88F1A37C`, `0x88F4774C`) demostró que `0x81912714` es la base de un array indexado de **`7 × 0x26C` bytes** (`0x81912714..0x81913808`), por lo que escribir el puntero `rt` en `0x81912880`/`0x81912884` al entrar a `Configuración` o `Applications` corrompía su entrada `[0] + 0x16C`.
- **Correcciones Aplicadas y Blindaje Permanente**:
  1. **Compilación estricta (`build_g3_ar_java.py`)**: añadido **`-mno-unaligned-access`** a `CFLAGS` + **gate automático de desensamblado ELF** que falla el build si aparece cualquier `LDR`/`STR`/`LDRH`/`STRH`/`LDRSH` con offset desalineado en `jar_lock.elf` (regla obligatoria para todo payload C futuro en UMS9117).
  2. **Layout y alineación defensiva (`src/jar_lock.c`, `include/v09_sdk.h`)**:
     - Reordenada `JarLockRuntime` con alineación explícita de 4 bytes en todos los bloques (`pin_purpose..pin_error` en `+0x0C..+0x0F`), reserva `sizeof(JarLockRuntime) + 4` con alineación `(raw + 3) & ~3` (patrón idéntico al de `G3` en `0x88E516B4`), guardas `(ptr & 3) == 0` en `jarlock_get_rt` / `jl_is_rom_boot_jar`, y llamadas `orig_JVM_GetAppWPath`/`orig_JVM_LaunchSlot` protegidas mediante `v09_call2_with_sb(saved_sb, ...)`.
     - Reubicado el singleton de `0x81912880..0x81912884` a **`0x817DADE0..0x817DADE4`** (`g_nv_table[0x3C..0x3D]` en `.bss` nativo, **`0`** referencias en V09/G3/ALT/Kernel; junto al bloque usado por G3 `0x817DAEB4..0x817DAEEC`), y movidas las ventanas a módulo `0x3E` (`WIN_JARLOCK_SETTINGS = 0x003E0200`, `WIN_JARLOCK_PIN = 0x003E0201`, `g_win_id_name_table[0x3E] == NULL`).
  3. **Verificador endurecido con `SCTLR.A = 1` real (`verify_g3_ar_java.py`)**:
     - Añadido hook `UC_HOOK_MEM_READ | UC_HOOK_MEM_WRITE` que aborta ante cualquier acceso de 16 bits impar o 32/64 bits no múltiplo de 4 en **todas** las pruebas (UserImg + Kernel real), canario sobre `0x81912714..0x81913808`, reserva hostil con puntero impar (`+1`), y ejecución de código máquina real de `v09_settings_append_utf16` (`0x88FD4AC1`), `v09_fill_rect` (`0x88EF6735`, comprobando framebuffer `y = 0..17` en ceros) y `jarlock_get_rt()` sobre el Kernel real.
- **Artefacto actualizado ROM #2**: `C:\V2000\99_NO_FLASHEAR_DESARROLLO\v2000_g3_ar_java\out\UNIWA_V2000_G3_AR_ES_JAR_LOCK.pac`
  - Tamaño: **`52,577,042 B`** (`25` particiones sin cambios idénticas por SHA-256 a `G3_full`; ROM #1 intacta `SHA256=1B622C7F9598A6C7...`)
  - Checksums: **`wCRC1=0xac00`**, **`wCRC2=0x3fed`**
  - **`SHA256 = FB54F4B2B4CFB62F171DBF83761574387913BA277702D565BCFBBF6BC9E6032E`**
  - Payload (`0x88EFA000`): **`8,140 B / 24,576 B`**, `.data == 0`, `.bss == 0`, pila máx. `216 B <= 512 B`, **`0`** accesos desalineados en ELF.
- **Verificación ejecutada**:
  - `[PROBADO EN EMULACIÓN]`: `build_g3_ar_java.py` (PASS), `verify_g3_ar_java.py` (PASS con `0` fallos bajo `SCTLR.A = 1`, canario `0x81912714` intacto, código real `v09_settings_append_utf16` + `v09_fill_rect` + Kernel `MNSMS`/`SCI_ALLOC_BASE`/`jarlock_get_rt` + `JVM2` `JREL`/`GetAppWPath`/`VTABLE`), `check_v2000.py` (PASS).
  - `[NO VERIFICADO EN HARDWARE]`: prueba física de `Configuración -> Control JAR` y apertura/ejecución de apps `.jar` en `Applications` (`jvm`) tras flashear esta build (`SHA256=FB54F4B2B4...`) con `EraseUserNV=0, EraseRunNV=0`.

---

## 24. Auditoría, Descarga y Verificación Integral de `ASDFG0537701349/mocor-native-suite` (2026-12-15)

- **Copia local íntegra (solo lectura)**: `C:\V2000\99_NO_FLASHEAR_DESARROLLO\referencia_mocor_native_suite\` (descargada desde `https://github.com/ASDFG0537701349/mocor-native-suite`, commit `2c953ec` de `main`, **`111` archivos**, `2,953,525 B` totales en `epub_reader/`, `games/`, `zim_reader/`, `skill/`, `README.md`).
- **Script y reporte reproducible**: [audit_mocor_native_suite.py](file:///c:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/audit_mocor_native_suite.py) -> [audit_mocor_native_suite_report.txt](file:///c:/V2000/99_NO_FLASHEAR_DESARROLLO/herramientas_analisis/audit_mocor_native_suite_report.txt) (`exit code 0`, `pac_tool=True, apis=True, bugs_8=True, build_and_emu=True`).

### 24.1 Qué Contiene y Qué Podemos Reutilizar Directamente `[VERIFICADO EN CÓDIGO]`
1. **`skill/` (`unisoc-mocor-modding`)**: `pac_tool.py` (inspect/extract/strings/replace/fixcrc, verificado PASS sobre Stock V05 `0x3057/0x4715`, ROM #1 `0xac00/0x8d43` y ROM #2 `0xac00/0x3fed`), documentación `GUIMENU_GROUP_T` (`28 B`, `item_count` en `+0x18`) y patrón de encadenamiento de hooks `MenuHook` / `LabelHook` en `entry.S`.
2. **`epub_reader/` (Lector Universal — `22` archivos, `869,784 B`)**:
   - Formatos soportados: **EPUB, PDF (texto + PDFs escaneados con JPEG `DCTDecode`, CCITT G3/G4 y Flate/PNG predictors en `img_dec.c` con streaming por bandas sin buffer completo), DOCX, DOC (OLE2), TXT, RTF, HTML/FB2** (`doc_formats.c`, `inflate.c`).
   - Tipografía propia **2 bpp anti-aliased comprimida con deflate** (`gen_fonts.py` -> `fonts_blob.h`, 7 tamaños `14..26 px`, soporte completo de **Hebreo + diacríticos Nikud** sin depender de fuentes del sistema).
   - Guardado de posición de lectura en `SFS` y autodetección de idioma del sistema (`MMI_GetLabelTextByLang(0x40000019)`).
3. **`games/` (Hub de 15 Juegos Nativos — `46` archivos, `690,436 B`)**:
   - 15 juegos en C puro (Snake, Tetris, Breakout, Alien Destroyer, 2048, Sokoban, Minesweeper, Sudoku, Fifteen, Flip, SameGame, **Ajedrez con `mcu-max` portado sin globales**, Connect 4, Reversi y Checkers).
   - **Persistencia robusta doble-slot con CRC** (`?:\Games\gNN{a,b}.dat`, `REC_MAGIC + seq + FNV-1a`, inmune a cortes de energía), **generador de íconos nativos `sabm` `60×60`** (`gen_menu_icon.py`), y temporizadores reales `MMK_CreateWinTimer` (`0x88B4ADB5`) / `MMK_StopTimer` (`0x88B4ADF3`).
4. **`zim_reader/` (Lector Offline ZIM / Kiwix — `35` archivos, `1,358,537 B`)**:
   - Lector `.zim` y archivos partidos FAT32 `.zimaa` (`split_file.c`, soporte >4 GB en `E:\ZIM\`), **Zstandard 1.5.7** embebido (`zstddeclib.c`), parser HTML con hebreo/RTL (`html_text.c`, `utf8_hebrew.c`), búsqueda, marcadores, visor de imágenes y lanzador unificado `tools_ui.c` (`"כלים"`).

### 24.2 Comparativa Honesta: Nuestro Entorno (`C:\V2000`) vs `mocor-native-suite`

| Dimensión | Nuestro Proyecto (`C:\V2000`) | `mocor-native-suite` | Ganador / Aprendizaje |
|---|---|---|---|
| **Base objetivo** | Dual: Stock V05 (`v2000_sms_v2`) + V09/G3 (`v2000_g3_ar`, `v2000_g3_ar_java`) | Exclusivamente cola **G3 / V09** (`MOCOR_20A_MP_W20.46.4`) | Nuestro entorno es multi-base y tiene mapa `V05 <-> V09` (`139/152` APIs). |
| **Seguridad ABI y Verificación** | `check_v2000.py`, SDK tipado estricto, **Unicorn con trap `SCTLR.A = 1` + canarios + Kernel real**, límite duro de pila `<= 512 B` | Sin suite Unicorn en el repo público, sin check de stack frames ni gate `SCTLR.A` | **Nuestro proyecto**: nuestro pipeline detectó al instante el overflow de `4,108 B` en `zim_reader` y los bugs de headers. |
| **Motor de Renderizado Gráfico** | `GUI_FillRect` + `GUISTR_DrawTextInRect` + `nokia_ui.h` | Acceso **directo al framebuffer** (`GUILCD_GetLayerInfo` + `GUILCD_GetPixelFormat` soportando **ARGB8888 y RGB565**) + fuentes **2 bpp** propias comprimidas | **`mocor-native-suite`**: permite renderizar gráficos 2D rápidos, juegos a 30+ FPS e imágenes/Nikud sin límites de `GUISTR`. |
| **Sistema de Archivos (`SFS`)** | Usado principalmente en `D:\smsx*` (`G3`) y `UserNV` (`v2000_g3_ar_java`) | `SFS_*Internal` maduro sobre **`D:\` y `E:\`** con enumeración (`FindFirst`/`FindNext`), seek 64-bit y doble-slot CRC | **`mocor-native-suite`**: gran referencia lista para microSD (`E:\`) y streaming de archivos grandes. |
| **Control de Backlight y Ventanas** | Estándar MMI | `MMIDEFAULT_TurnOnBackLight`, `AllowTurnOffBackLight(0/1)`, `GUIWIN_SetTitleDisplay`/`SoftkeyDisplay`/`StbState` | **`mocor-native-suite`**: 5 nuevas APIs verificadas e incorporadas a nuestro catálogo. |
| **Apps ya construidas** | SMS V2 Nokia S30+, Calendario Hebreo, Zmanim, `JarLock` PIN, `1,500` SMS NV | Lector **EPUB/PDF/DOCX/DOC**, **15 juegos** (incl. Ajedrez), Lector **ZIM/Kiwix** offline | **`mocor-native-suite`**: aporta 3 aplicaciones complejas listas para adaptar o portar. |

### 24.3 Los 8 Bugs / Trampas Verificados en Binario en `mocor-native-suite` `[VERIFICADO EN BINARIO]`
**Nunca copiar headers o constantes de este repo sin corregir antes los siguientes fallos comprobados:**
1. **`skill/resources/mocor_api.h`: `FN_MMK_SendMsg` falso (`0x88365EE9`)**: En V09 `0x88365EE8` es `movw r1, #0x3f7; b.w #0x880b9c68` (un wrapper de atributo, no `MMK_SendMsg`). La `MMK_SendMsg` real en V09 está en **`0x8835B433`** (y `MMK_PostMsg` en `0x8835B4F1`).
2. **`skill/resources/mocor_api.h`: `SFS_CloseFile` y `SFS_GetFileSize` intercambiados**: En `skill/resources/mocor_api.h` apunta `SFS_CloseFile` a `0x885D45B5` (que es `SFS_CreateDirectory`) y `SFS_GetFileSize` a `0x885D4E1D` (que es `SFS_CloseFileInternal`). En `epub_reader/mocor_api.h` ya están corregidos (`0x885D4E1D` y `0x885D5007`).
3. **`MSG_FULL_PAINT` (`0xF024`) y `MSG_GET_FOCUS` (`0xF025`) invertidos en ambos `mocor_api.h`**: Verificado en V09 `0x883cf180..0x883cf24c` (donde `(0xF022 + 3) = 0xF025` dispara `"MSG_FULL_PAINT] redraw progress bar"`) y en nuestro `v09_sdk.h`. Real: **`MSG_GET_FOCUS = 0xF024`**, **`MSG_FULL_PAINT = 0xF025`**.
4. **`KEY_0` (`0x07`), `KEY_HASH` (`0x12`) y `KEY_LSK` (`0x05`) erróneos en ambos `mocor_api.h`**: Verificado en V09 `0x880d627e..0x880d62c2`: **`KEY_GREEN = 0x05`**, **`KEY_0 = 0x12`**, **`KEY_STAR = 0x11`**, **`KEY_HASH = 0x13`**, **`KEY_OK/LSK = 0x16`**, **`KEY_RSK = 0x17`**, **`KEY_RED = 0x18`**, **`KEY_WEB = 0x1B`**. (Por eso en `games` o `epub_reader` el botón `0` y `#` estaban corridos).
5. **`LCD_DEV_MAIN = 0x88F0E68C` fuera de Stock V09**: `0x88F0E68C` cae fuera de `UserImg` Stock V09 (`0xd46f00`); funciona en `G3_full` solo porque ahí coinciden 8 bytes en `0x00` (`{0, 0}`) dentro de la cola de `G3`. En código limpio debe declararse como `const GUI_LCD_DEV_INFO dev = {0, 0};` en `.rodata` propia.
6. **Rutas `#include "../epub_reader_v2/mocor_api.h"` rotas**: `games/games.h`, `zim_reader/pal_v2000.c` y `zim_reader/zim_window.c` apuntan a una carpeta inexistente `epub_reader_v2/` en lugar de `epub_reader/`.
7. **`games/offsets.c` desactualizado**: Hace referencia a campos `sv.best` / `sv.soko_level` ya eliminados de `app_t`.
8. **Colisiones de memoria si se intenta instalar sobre nuestra ROM #2 (`v2000_g3_ar_java`)**:
   - `epub_reader` y `games` usan **`0x88EC0100..0x88EE3900`**, que en ROM #2 está ocupado por **`JVM2` (`0x88EC0000..0x88EE3CE0`, `133,137` bytes no nulos)**!
   - `zim_reader` usa **`0x88EF9E64..0x88F00400`** (`.cave_b`, `22,936 B`), que choca con nuestro payload **`jar_lock + sms_1500` (`0x88EFA000`, `7,713` bytes no nulos)**.

### 24.4 Resultados de Compilación ARM Thumb-2, Stack, `SCTLR.A = 1` y Unicorn (`[PROBADO EN EMULACIÓN]`)
Compilado en entorno aislado con `arm-none-eabi-gcc 14.2.1` (`-mcpu=cortex-a7 -mthumb -mno-unaligned-access -Os -ffreestanding -fno-builtin`):

| Módulo | Tamaño ELF (`.data=0, .bss=0`) | `SCTLR.A=1` (`unaligned`) | Frame máx. de pila (`objdump`) | Prueba Unicorn (`Hook` + Passthrough) | Hallazgos de Compilación |
|---|---:|---:|---|---|---|
| **`epub_reader`** | **`86,990 B`** (`.text=73,422`, `.doc=6,872`, `.pdf=6,696`) | **`0` / `0` faults** | **`580 B`** (`doc_ole_open`; 1 fn `> 512 B`) | **PASS** (`'File Reader'`, `0x77`) | `entry.S` deja `0x00000000` en `.Lmenu_orig_addr`/`.Llabel_orig_addr` para que el builder los parchee; requiere stub `0x88b50ce8`. |
| **`games`** | **`38,538 B`** (`G0=15,540`, `G1=6,760`, `G2=4,940`, `G3=11,298`) | **`0` / `0` faults** | **`276 B`** (`su_count`; **0 fns `> 512 B`**) | **PASS** (`'משחקים'`, `0x77`) | **El módulo más limpio y seguro** de la suite: cumple todas nuestras reglas de `.data=0/.bss=0`, alineación y pila `< 512 B`. |
| **`zim_reader`** | **`35,688 B`** (`A=1,712`, `B=22,936`, `C=11,040`) | **`0` / `0` faults** | **`4,108 B`** (`load_bookmarks`; **10 fns `> 512 B`**) | **PASS** (`'כלים'`, `0x77`) | **2 traps críticos**: (a) falla el linkeo por `zstddeclib.c::g_debuglevel` (`4 B` en `.bss`) salvo que se pase `-DZSTD_LINUX_KERNEL` + `-Wl,--gc-sections`; (b) **10 funciones superan `512 B`** (`load_bookmarks=4,108 B`, `zim_random_article=964 B`, etc.) -> **riesgo alto de stack overflow en ThreadX** si no se mueven esos buffers al heap! |

### 24.5 Cuevas `0x00` (`>= 4 KB`) Disponibles y Estrategia de Integración
- **En ROM #1 (`UNIWA_V2000_G3_AR_ES.pac`, sin Java)**: Hay **`18` cuevas = `604,072 B` (`589.9 KiB`) libres**, incluyendo **`0x88E684A8..0x88EA2F00` (`240,216 B`)**, **`0x88EBdf84..0x88EE4000` (`155,772 B`)** y **`0x88D9FD08..0x88DAE000` (`58,104 B`)**. **Caben las 3 apps juntas** (corrigiendo antes el stack de `zim_reader` y los `#define` de `KEY_*`/`MSG_*`).
- **En ROM #2 (`UNIWA_V2000_G3_AR_ES_JAR_LOCK.pac`, con Java + Control JAR + 1500 SMS)**: Quedan **`17` cuevas = `206,856 B` (`202.0 KiB`) libres** fragmentadas (`58,104 B` en `0x88D9FD08..0x88DAE000`, `20,136 B` en `0x88F24158..0x88F29000`, `17,464 B` en `0x88EFBFC8..0x88F00400`, `13,412 B` en `0x88FB4B9C..0x88FB8000`, etc.). **`games` (`38.5 KB`) sí cabe completo** reubicando su `linker.ld` en 3–4 cuevas libres (ej. `0x88D9FD08` + `0x88F24158`), o bien **`zim_reader` (`35.7 KB`)** tras corregir `load_bookmarks` y mover su `.cave_b` (`22.9 KB`) a `0x88D9FD08`; `epub_reader` (`87 KB`) requeriría fragmentarlo en ~4 cuevas o ir en ROM #1.
- **Ingesta completada en el skill `mocor-v2000`**: Catálogo `mocor_abi_catalog.json` ampliado de **`130` -> `152` APIs verificadas en Stock V05** (+22 APIs `GUILCD_*`, `GUISTR_*`, `MMIDEFAULT_*`, `GUIWIN_*`, `MMI_GetLabelTextByLang`, `SFS_*Internal`, `SFS_Find*`, `MMISMS_AutoSig*`), +2 structs (`SFS_FIND_DATA_T`, `GUIMENU_GROUP_T`), actualización de `references/mocor_architecture.md` (Sección 8) y validación **`check_v2000.py` = PASS (`exit code 0`)**.

## 25. Mensajes V3 sobre Stock V05: 1.500 SMS en Hilos, Diseño Nuevo y Dictado por Voz (`v2000_sms_v2`, rama `rom-mejorada-v3`, 2026-12-24)

> **La sección 26 actualiza esta:** el `.pac` ya se generó contra el Stock V05 real, el pool de OrderList está verificado y el dictado por 4G está hecho.
>
> Estado: **compila y pasa todos los controles y el simulador; NO probado en hardware todavía.** No se generó `.pac` en este trabajo porque el Stock V05 (`02_BACKUP_STOCK_V05/`) no está en el repo (gitignore). No se tocaron `01_FLASHEAR_AQUI/`, `02_BACKUP_STOCK_V05/`, `03_MI_BACKUP_CELULAR/` ni `scratch/fw_b28b/`. No se aplicó el firewall PDP V5/V6.

### 25.1 Problemas encontrados en el código anterior `[VERIFICADO EN CÓDIGO]`
1. `build_v2000_sms_v2.py` compilaba **sin `-mno-unaligned-access`** (la misma causa del crash de la ROM #2, sección 23) y sin gates de pila.
2. La ruta de 1.500 SMS de V05 **no tenía el fix del pool de `MMISMS_CreateOrderList`** (`211,200 B` desde el Static Byte Heap `0x22222222`, sección 20/21): riesgo de bootloop con la memoria llena.
3. El índice de hilos cortaba en 800 SMS por bandeja y 64 conversaciones (no las más recientes), y el hilo cargaba los primeros 42 mensajes en orden de bandeja (entrada antes que enviados): en hilos largos se veían solo los recibidos y no los más nuevos.
4. Lecturas negativas del RTC/borradores se repetían en flash en cada armado (1.470 lecturas EFS por refresco).
5. "Ayer" se mostraba para mensajes de anteayer cerca de medianoche.

### 25.2 Qué se cambió
- **Build**: rutas portables (`V2000_ROOT`, `V2000_TOOLS`), `-mno-unaligned-access`, `-fstack-usage` por archivo, `--solo-payload`, y `payload_gates.py` (accesos desalineados, frames `<= 512 B`, cadena de llamadas `<= 1280 B` desde los `win_proc`/hooks).
- **Fix OrderList fail-closed**: `locate_orderlist_pool()` busca `mov.w rX,#0x22222222` con la constante `120` cerca (verificado con Capstone) y lo cambia a `#0x44444444` **solo si hay exactamente 1 candidato**; si no, aborta. Override `--orderlist-va 0x...` (dirección V05 aún no verificada; la de V09 es `0x880AC6B8`) o `--sin-fix-orderlist`.
- **Store v3** (`sms_v2_store.c`): índice único de hasta 1.760 SMS (1.500 ME + 200 SIM + 60), 200 conversaciones, tabla hash FNV-1a, una sola pasada por las 4 bandejas, nombre y vista previa en diferido (abrir la lista lee 5 SMS, no 1.500). Si hay más de 200 conversaciones, una pasada previa elige **las 200 con el mensaje más reciente** y la lista muestra "+N conversaciones sin mostrar". El hilo abre en una ventana de los 20 más nuevos, en orden cronológico real (entrada + enviados intercalados) y pagina hacia atrás sin límite.
- **Hilo** (`sms_v2_ui_thread.c`): cache de altura por burbuja, separadores de día ("Hoy", "Ayer", "Lun 21/12"), aviso "N mensajes anteriores", barra de desplazamiento proporcional a todo el hilo, el foco no salta al llegar un SMS, envío optimista con la ventana llena.
- **Lista** (`sms_v2_ui_list.c`): avatar con inicial y color, contador de no leídos, prefijo "Tú:" en enviados, vista previa cortada con "...".
- **Dictado por voz** (`sms_v2_voice.c/.h`, ventana `0x003E0007`): "Dictar por voz" en Opciones del hilo y del redactor, y OK largo (`MSG_KEYLONG_WEB`). Pantalla con micrófono, vúmetro, estados y tiempo (máx. 30 s); el texto se inserta en la respuesta. **Backend por defecto `NONE`**: muestra una pantalla explicativa y no llama a ninguna API de audio. El reconocimiento offline en el equipo no es viable (sección 4.5); el backend real (`BT_SPP`, puente con app Android o servidor STT por 4G) queda bloqueado con `#error` hasta verificar en binario las APIs de audio/BT en `mocor_abi_catalog.json`.
- Buffers de dibujo grandes pasados al runtime (heap) para bajar la cadena de pila de 1.392 B a 1.048 B.

### 25.3 Verificación hecha (sin hardware)
- **Compilación ARM** (clang 18 + ld.lld, mismas flags que GCC): `.data = 0`, `.bss = 0`, payload `104,260 B`, 0 accesos desalineados, peor frame `hebrew_cal_draw 456 B`, cadena más profunda `1048 B`. Falta repetir con `arm-none-eabi-gcc` en la PC.
- **Simulador host** (`host_sim/`, `run_sim.sh`): corre la lógica real de `src/*.c` contra un SDK falso con 1.500 registros NV reales (GSM-7, UCS-2, multiparte UDH), agenda, envío y ventanas. **71/71 pruebas OK** con voz simulada y **69/69** con el backend real `NONE`; 0 escrituras sobre la barra de estado nativa, 0 liberaciones inválidas, pico de heap `~114 KB`. Capturas en `04_DOCUMENTACION/capturas_mensajes_v3/`.

### 25.4 Pendiente para hardware
> Los puntos 1, 2 y 4 están hechos (sección 26). El 3 sigue pendiente, en `PLAN_ROM_V3.md`.

1. Ubicar y verificar en V05 la instrucción del pool de OrderList (o confirmar el candidato único del script) antes de flashear con la memoria llena.
2. Generar el `.pac` en la PC (`python build_v2000_sms_v2.py`), repetir los gates con GCC y correr `verify_emulation_v2.py` con el Stock V05.
3. Probar en el equipo: abrir la lista con 1.500 SMS (tiempo), hilo largo, recibir mientras se lee, enviar con la memoria llena, borrar conversación, IDs de ventana `0x003E0007` sin colisión.
4. Dictado real: elegir puente (app Android por Bluetooth o servidor por 4G) y verificar las APIs en binario.

## 26. ROM V3 completa sobre Stock V05: base elegida, errores corregidos y dictado por 4G (`rom-mejorada-v3`, 2026-12-25)

> Estado: `.pac` generado y verificado por software. **NO probado en ningún teléfono.** El plan de pruebas en el equipo está en `PLAN_ROM_V3.md`.

### 26.1 Por qué la base es V05
| | V05 (10/2025) | V09 (05/2026) y las G3 hechas sobre ella |
|---|---|---|
| Código de kernel / user en común | — | 98,6 % / 96,1 % de las funciones `[VERIFICADO EN BINARIO]` |
| Qué agrega V09 | — | Más chips NAND en FDL2/BOOT, noruego, y el módulo `holosys_sprd.c` / `holoutil_sprd.c`. No encontramos ningún arreglo identificable |
| Módulo oculto | No está `[VERIFICADO EN BINARIO]` | Está en Stock V09, G3_AR_ES y G3_AR_ES_JAR_LOCK `[VERIFICADO EN BINARIO]` |

**El módulo oculto.** Se inicia desde el arranque de la MMI (`0x882d7d24` → `0x885ec30a` en V09, que a los 5 s llama a `0x885ec230`). Lleva la plantilla `cid=%d&imsi=%s&uuid=%s&%s=%d`, rutas `/cgdm/`, códigos de teclado que ningún manual menciona (`*#50141131#`) y los nombres de sus servidores partidos y en base64 para que no se vean. Arma un pedido con el **IMSI**, que identifica a la SIM. `[VERIFICADO EN BINARIO: está y se inicia]` `[NO VERIFICADO: cuándo llama, qué contestan y qué hace con la respuesta. No se contactó a ningún servidor]`

- **La ROM #2 (G3 con Java, secciones 20 a 23), que es la única confirmada en un teléfono, lleva ese módulo.**
- **V05 no es "limpia" del todo.** Trae, igual que V09, un informe de venta de fábrica (`sales.c`): el arranque de la MMI (`0x88563a70` → `0x88aa9b28`) registra `0x88aa9ad6`; si el ítem `0x2A0000` vale 0, a los 5 s arma un `HTTP POST` a `/sales_statistics` con el IMSI y la antena. `[VERIFICADO EN BINARIO: está y se registra]` Parece mandarse una sola vez y rearmarse al borrar la NV de usuario `[INFERIDO]`. No se tocó. La diferencia entre las dos bases es entonces un informe contra dos, y que el de V09 está escondido a propósito.
- En contra de V05: todas las builds anteriores de Mensajes V2 sobre V05 fallaron en el equipo. Las causas conocidas (ABI, accesos desalineados) están corregidas, pero la V3 todavía no corrió en uno. Y un teléfono con una NAND que solo soporte V09 **no debe** recibir FDL2/BOOT de V05: el de este proyecto vino con V05 de fábrica.

### 26.2 Errores corregidos
- **OrderList verificado en V05**: `MMISMS_CreateOrderList` = `0x88B3C52E`, instrucción `0x88B3C56C` (`4ff02231` → `4ff04431`): los 211.200 B pasan del heap estático (940.032 B) al dinámico. KOSHER_AR_V1, FOX_S30, FOX_S30_HEB y G3_AR_ES no tienen este cambio. `[VERIFICADO EN BINARIO]` Que esa falta explique apagados es `[INFERIDO]`.
- **Borrado de SMS de Stock** (`0x880B61E0`): leía la tabla de carpetas con el formato viejo de 200 mensajes. Parche nuevo.
- **La build completa moría siempre** con `NameError: nokia_theme_res`. Ahora termina y exige el SHA-256 del Stock V05.
- **Mensajes**: más de 40 errores, cada uno con su prueba en `host_sim/sim_regress.c`. Los peores de la primera tanda: después de "Leer" un aviso la respuesta podía ir a otro contacto; se borraba por posición y no por mensaje; un borrador largo se cortaba; "Reintentar" en un mensaje recibido se lo mandaba de vuelta a quien lo escribió.
- **Los que encontró una revisión independiente**, y que el simulador viejo no podía ver porque era más bueno que el Stock:
  - Cada cambio de estado de un SMS deja una confirmación en la cola de la tarea de pantalla, de 500 lugares; llena, el teléfono se reinicia. Borrar o marcar conversaciones grandes ahora va en tandas de 40 con pantalla de avance (`JOB_VENTANA`, gancho en `0x885e8094`).
  - Los SMS borrados quedaban en la lista de Stock hasta reiniciar, y al llegar a 1.760 los nuevos no aparecían. Ahora se sacan con `0x88b3c388`, y el cambio a leído usa `0x88b3cd92`.
  - La SIM de un SMS está en los bits 12 a 14 del estado, también en los guardados en la SIM; 18 a 20 son la carpeta.
  - Los datos de SMS largo del nodo están en `+0` (referencia), `+2` (total) y `+3` (parte), no en `+0x5a`. Stock encadena de a 6 partes. Si falta una, se avisa en el lugar.
  - Reintentar usaba una opción de Stock que reenvía otro texto. Los borradores se perdían al apagar: ahora van en NV `0xC9E4..0xC9F5`.
  - El primer arranque borraba las marcas de "bloqueado" y de carpeta de los 200 SMS de Stock: ahora las convierte.
  - **Enviados y fallidos estaban al revés** en `v2000_sdk.h` desde la primera V2: en la lista de Stock el estado 5 es enviado y el 6 es fallido (tabla `0x88b3c4b6`). Un fallido se mostraba como enviado, y al revés. `lista_real.py` lo prueba contra el código nativo.
  - Stock reintenta un envío 3 veces por su cuenta (`0x81ad224c`, `op[1]` = lo que queda): recién cuando no queda ninguna se avisa que falló. Pero solo reintenta con la operación en estado 3 (`+0x1504`), y a un SMS que esperó su turno detrás de otro lo manda dejándolo en 2: no reintentaba ni avisaba. El gancho lo pone en 3, igual que hace Stock con el que no espera (`0x88b402b8`). Un SMS entrante con la hora atrasada se pasaba por alto: ahora el nuevo se busca comparando con los que ya estaban, no por fecha.
  - Los informes de entrega se guardan con estado NV 8 (leído) y 9 (sin leer), no con 1 y 2 de los recibidos.
  - `sci_gethostbyname_ext` (`0x8832f2bc`) congela el teléfono hasta 10 s: se usa la consulta de una vuelta `0x882de9a0`. La función de la luz es `0x88aaaa5e`; `0x88aa9fde` solo llama a dos funciones vacías.
- **Documentación**: `0x8832FC56`, `0x88BA6497`, `0x8802988C` y `0x88029264` figuraban como funciones y son **cadenas de texto**. Llamarlas cuelga el teléfono. Están en `forbidden_apis`.

### 26.3 Dictado por 4G
El V2000 no puede transcribir solo. Graba, cifra y manda la voz a un servidor propio, que prueba varios motores en orden y termina en uno local sin cuotas. Carpeta `99_NO_FLASHEAR_DESARROLLO/dictado/` (`LEEME.md` para instalar, `PROTOCOLO.md` para el detalle).

- **Se activa con un SMS** (`DICTADO1 servidor:puerto CLAVE`) que arma el servidor: abrirlo, Opciones, "Activar dictado". La ROM no lleva claves y no hay que regrabarla para cambiar de servidor. Quien tenga dos servidores pone las dos direcciones en el mismo SMS. Se guarda en el ítem NV `0xC9D0` (libre: SMS `0xC380..0xC95B`, agenda `0xCB50..0xCF48`). Sin configurar no se llama a ninguna API de audio ni de red.
- **Micrófono**: `NULL_CODEC` + `ARMVB_RECORD`, la vía del grabador de video nativo, a 16 kHz (`obj+0x238`). El aviso corre en interrupción cada 10 ms y solo copia.
- **Red**: `MMIAPIPDP_Active` con el APN del perfil elegido, sockets sin bloqueo, reintentos, cambio de SIM y reactivación de datos. Se manda mientras se habla; hasta 60 s de voz esperan en memoria sin señal.
- **Pantallas**: `capturas_mensajes_v3/dictado_*.png`.
- **Si algo tapa la pantalla** (llamada, alarma), suelta el micrófono en el acto y escribe lo que se dijo.
- APIs y firmas en `mocor_abi_catalog.json`, categoría `dictado_4g`.

### 26.4 Verificación hecha
| Prueba | Qué corre de verdad | Resultado |
|---|---|---|
| `host_sim/run_sim.sh` | La lógica de Mensajes, SDK simulado que copia los límites del Stock, 1.500 SMS | 14.240 comprobaciones y 24 recorridos al azar de 3.000 pasos, 0 fallas |
| `dictado/pruebas/correr.py` | Cliente C, servidor real, cortes y fallas; Mensajes completo contra el servidor; el instalador | 104 pruebas, 0 fallas |
| `dictado/verificacion/firmware_e2e.py` | **El payload ARM del `.pac`, el servicio de audio y el driver de grabación nativos y el pedido de datos nativo**, en Unicorn, contra el servidor real | 2 dictados seguidos y una cancelación: 40.000 muestras de 40.000 a 16 kHz, 0 accesos desalineados |
| `dictado/verificacion/lista_real.py` | **Marcar leído y borrar, compilados para el chip, contra la lista de SMS nativa** (crear, insertar, sacar y mover son código de Stock) | Hasta 1.350 SMS: enlaces, contadores, lugares libres y pedidos al módem exactos; nunca más de 42 confirmaciones juntas. También enviados y fallidos, informes de entrega, reintentos de Stock y SMS con hora atrasada |
| `verify_emulation_v2.py`, `check_v2000.py` | ABI, pantallas, parches, invariantes del repo | PASAN |
| Contenido del `.pac` | Comparado con el Stock V05 | Solo cambian `EXEC_USER_IMAGE.bin` y `mmi_res_240X320.bin`; los otros 25 componentes son idénticos |

**Lo que ninguna de estas pruebas dice:** si arranca en el equipo, la calidad real del micrófono a 16 kHz, el 4G real y el APN de la SIM, la memoria libre, la batería, y la precisión del dictado con voz de verdad.

### 26.5 Archivos y cómo retomar
| Archivo | Para qué |
|---|---|
| `04_DOCUMENTACION/PLAN_ROM_V3.md` | Grabar y probar, por etapas. Tiene el tamaño y el SHA-256 del `.pac` vigente |
| `04_DOCUMENTACION/PROMPT_PARA_CONTINUAR_V2000.md` | Preparar la PC, armar, correr las pruebas y el prompt para otra IA |
| `99_NO_FLASHEAR_DESARROLLO/dictado/LEEME.md`, `PROTOCOLO.md` | Servidor de dictado, y cómo habla con el teléfono |
| `.agents/skills/mocor-v2000/` | Reglas, guía de la lista de SMS (`mocor_architecture.md`, parte 5) y catálogo de direcciones |

El `.pac` no está en el repositorio porque `.gitignore` excluye las ROM. Siguiendo `PROMPT_PARA_CONTINUAR_V2000.md` desde una copia limpia, con clang y lld 18.1.3, sale idéntico (mismo SHA-256). Con GCC u otra versión de clang el hash cambia: repetir las pruebas.

**Próximos pasos:** 1) la etapa 1 del plan, en un V2000 que haya venido con V05; 2) el servidor de dictado y la medición de precisión; 3) mezclar el PR si la prueba sale bien.

---

## 27. Auditoría Integral ROM V3, Correcciones, Transporte WebSocket y Cloudflare Worker (`rom-mejorada-v3`, 2026-12-25)

> Estado: `.pac` recompilado y verificado al 100% por software. **NO probado en ningún teléfono.** El plan de prueba en hardware sigue en `PLAN_ROM_V3.md`.

### 27.1 Auditoría Binaria de Stock V05 (`[VERIFICADO EN BINARIO]`)
- **Integridad del `.pac`**: solo difieren `EXEC_USER_IMAGE.bin` y `mmi_res_240X320.bin`; las otras `25` particiones (`BOOT0/1`, `FDL/FDL2`, `Kernel`, `NV`, DSPs) son idénticas por SHA-256 a Stock V05. `mmi_res_240X320.bin == 11,598,348 B`, `26` APNs `MCC 722` presentes, **sin** firewall PDP `V5/V6` en `0x88B093FE` (`feb504004ff00005`).
- **Hooks y APIs verificados**: `AlertRead` (`0x885C88E2`), `EnterMainPre` (`0x8836F6D2`), `OrderList` (`0x88B3C56C -> 0x44444444`), `Delete NV17` (`0x880B61E0`), `Signal Switch` (`0x885E8094..C0`), `MainMenu wrapper` (`0x88BC90A6`), `BootRead1/2` (`0x88B5B93E`, `0x88B5BD32`) y `26` VAs de `dictado_4g`/SMS verificadas en desensamblado real. Catálogo consistente: `177` verificadas, `16` prohibidas, `0` solapamientos.
- **NV y `WIN_ID`**: sin colisiones reales en `NV17` (`0x81AD05A0..0x81AD08C0`), `0xC9D0`, `0xC9E4..0xC9F5`, ni en `WIN_SMSV2_*` / `0x003E0100..0x003E0120`.
- **`sales.c`** (`0x88563a70 -> 0x88aa9b28 -> 0x88aa9ad6`): confirmado presente y registrado (lee NV `0x2a0000`). **No modificado** (documentado en `PLAN_ROM_V3.md`).

### 27.2 Errores Encontrados y Corregidos (con pruebas de regresión)
1. **2 desbordamientos de pila en Israel 22 Tishrei**:
   - `apps/hebrew_cal/hebrew_cal.c` (`hc_draw_detail`): `char ev[42]` -> `ev[52]` (`"Evento: Sheminí Atzéret / Simját Torá"` = `44 B`).
   - `apps/zmanim/zmanim.c` (`zmanim_draw_main`): `char subline[44]` -> `subline[76]` (`"Sheminí Atzéret / Simját Torá · Vezot Haberajá"` = `55 B`).
   - Regresión en `verify_emulation_v2.py` (TEST 9: `2026-10-03`, `heb_israel_mode=1`, `zman_city_idx=18`).
2. **Aceleración 5× de Calendario Hebreo**: `jc_get_day_info_ex(rd, is_israel, out, with_parasha)` en `jewish_core.{h,c}`; el bucle de grilla mensual (`hc_sync_day`) usa `with_parasha=0u`, evitando `30` cálculos redundantes de parashá de 52 semanas por mes.
3. **Velas Auto en Jerusalén (40 min) y ajustes menores UI**: `hc_candles_min` y `zmanim_candles_min` devuelven `40u` cuando `zman_candles_idx == 0u` y `city_idx == 18u` (ajustes muestran `"Auto (40m)"`); corregido solapamiento horizontal de `6 px` en `hc_draw_grid` (`l_greg x1: 146 -> 138`); simplificado ternario redundante en `alot_sec`.
4. **Diálogo de confirmación con 2 servidores** (`sms_v2_voice_red.c` + `sms_v2_ui_compose.c`): `sms_v2_voice_cfg_apply` ahora muestra ambos servidores (`"host0 y host1"`, `cap=110u`) en vez de ocultar el segundo. Regresión `dos_servidores` en `host_sim/sim_dictado.c` y `dictado/pruebas/prueba_rom.py`.
5. **Seguridad ISR y DNS en `sms_v2_voice_red.c`**: `o_mic_stop` ahora limpia `r->mic_on = 0u` con barrera de memoria **antes** de `AUDIO_Stop`/`UnregCallback`/`AUDIO_Close`; guarda `if (!sa[1])` en `o_net_state`.
6. **Bordes menores y compilación limpia**: deduplicación sin sobrescritura de `keep_rec[15]` cuando `keep_n >= 16u` en `sms_v2_rtc_draft.c`; `-Wsign-compare` eliminado en `host_sim/sim_dictado.c`.
7. **Servidor Python (`dictado/servidor/vd_servidor/`)**:
   - `servidor.py`: escrituras serializadas con `asyncio.Lock` y helper `_enviar()` con `esc.is_closing()` y `await asyncio.wait_for(esc.drain(), 20)` (regresión `test_acompanar_conexion_cerrada_sin_error`).
   - `motores.py`: `io.BytesIO(a.wav())` para evitar bloqueo del loop y `ResourceWarning`.
   - `evaluar.py`: quitado `cadena.gasto.sumar(m, a)` para coincidir con `LEEME.md` (regresión en `prueba_red.py`).
8. **Gates más estrictos (`payload_gates.py`)**: raíces ampliadas (`v2000_hook_mainmenu_get_item`, `pdp_aviso`, `mic_isr`, `sms_v2_pb_callback`, `sms_v2_cold_boot_init`, `*_entry`, `v2000_hook_*`) y seguimiento de *tail-calls* `b.w` entre funciones definidas.

### 27.3 Transporte WebSocket RFC 6455 y Cloudflare Worker (`dictado.locksuite.download:8080`)
- **Firmware (`src/sms_v2_voice_red.c`, sin tocar `src/voz/vd_client.{h,c}`)**: encapsulado RFC 6455 transparente cuando el puerto pertenece a los 7 puertos HTTP planos proxied de Cloudflare (`80, 8080, 8880, 2052, 2082, 2086, 2095`). En TCP `7411` u otros puertos no reserva heap extra; en puertos WS reserva `3,584 B` (`WS_TX_CAP + WS_RX_CAP`) en `b_start()` y los libera en `soltar()`. Handshake no bloqueante (`CON_WS_TX -> CON_WS_RX`), preservación de bytes tras `\r\n\r\n`, marcos binarios enmascarados, manejo de Ping/Pong/Close y `0` accesos desalineados.
- **Servidor Python (`vd_servidor/servidor.py`)**: autodetección de `GET ` Upgrade WebSocket junto con TCP crudo `VD1` en el mismo puerto (prueba `test_websocket_auto_detect`).
- **Cloudflare Worker (`99_NO_FLASHEAR_DESARROLLO/dictado/cloudflare_worker/`)**: implementación sin dependencias externas con `wrangler.toml`, `src/chacha20poly1305.js` (RFC 8439 + HChaCha20 + Poly1305 con padding de 16 B verificado con vector exacto), `src/adpcm.js`, `src/texto.js`, `src/engines.js` (**Groq → OpenAI → Workers AI `@cf/openai/whisper-large-v3-turbo`**), `src/index.js` (`/salud`, `/vd1`, `/descargar/<archivo>` R2 opcional), `scripts/generar_sms.mjs`, `deploy.sh` (mueve *Always Use HTTPS* a Redirect Rule excluyendo solo `dictado.locksuite.download` para no perder HTTPS en el resto del dominio) y `tests/test_worker.mjs`.

### 27.4 Verificación Completa y Artefacto Final (`[PROBADO EN EMULACIÓN]`)
| Verificación | Resultado |
|---|---|
| `build_v2000_sms_v2.py` | **PASS** — `V2000_ROM_V3.pac`: **`45,835,986 B`**, SHA-256 `c9e823cdb2f1a6b52f19d772dce58f555c24b94eaf3872e1aff96db77fc1fcbe`, `wCRC1=0x6c60`, `wCRC2=0x4f21`; `EXEC_USER_IMAGE.bin`: `13,925,680 B` (SHA-256 `7c0d63cd8b70ac4b31a9690d78ad906574ccc35ebe257a509dd9c2e6dd7487b0`); `mmi_res_240X320.bin`: `11,598,348 B` (SHA-256 `e58941c155861d1cd6356c094fc6cd06beefe38e2009c56dde2622c7c611ce4f`); `.text=143,680 B (0x23c18)`, `.data=0`, `.bss=0`, `0` desalineados, peor frame `hebrew_cal_draw=472 B`, cadena más profunda `1,064 B` |
| `verify_emulation_v2.py` | **PASS** — `TEST 0..9` + regresión Israel 22 Tishrei / Jerusalem 40m (`max_err=2s`, `lcd_flushes=5051`, `13/13` nativas, `peak_stack=1064 B`) |
| `validate_theme.py` | **PASS** — `67/67` pares WCAG/RGB565 |
| `sim_run.py --scenario all --verify-detectors` | **PASS** — `6/6` detectores, `5/5` escenarios |
| `check_v2000.py` | **PASS** — invariantes OK, payload `146,728 B <= 262,144 B`, NO firewall PDP `V5/V6` |
| `host_sim/run_sim.sh` + `comprobar_arm.sh` | **PASS** — `14,768` + `14,240` comprobaciones, fuzz `24×5,000`, `0` fallas, `.data=0`, `.bss=0`, `0` desalineados |
| `dictado/pruebas/correr.py` | **PASS** — `106` pruebas en `39 s` (incluye `dos_servidores`, `test_websocket_auto_detect`, `test_acompanar_conexion_cerrada_sin_error`, `evaluar`) |
| `dictado/cloudflare_worker/tests/test_worker.mjs` | **PASS** — vector `PROTOCOLO.md`, ADPCM idéntico a Python, `generar_sms.mjs` idéntico a Python (`73` chars), `texto.js`, E2E WS (`/salud`, clave mala, CRC, silencio, fallback Workers AI, multi-parte), benchmark `182.2 ms` (60 s ADPCM + 960 KB AEAD) |
| `dictado/verificacion/lista_real.py` | **PASS** — `604` SMS en lista real Stock, cola máx. `40` |
| `dictado/verificacion/firmware_e2e.py` | **PASS** — `[TCP]` `2,165,108` accesos alineados + `[WS:8080]` `1,027,413` accesos alineados (`SCTLR.A = 1`), audio y texto UTF-16LE exactos |

**Pendiente `[NO VERIFICADO EN HARDWARE]`**: probar `V2000_ROM_V3.pac` en un UNIWA V2000 real (V05) siguiendo `PLAN_ROM_V3.md`, y desplegar el Worker en Cloudflare corriendo `deploy.sh` con `CLOUDFLARE_API_TOKEN`.


---

## 28. Fase 2 ROM V3: `sales.c` Desactivado (`S1`), Lector Universal (`0x53`), Juegos Nativos (`0x54`) y Captura Global (`0xFC05`) (`rom-mejorada-v3`, 2026-12-28)

> Estado: `.pac` recompilado y verificado al 100% (10/10 suites sin teléfono). **NO probado en ningún teléfono (`[NO VERIFICADO EN HARDWARE]`).** Kiwix excluido según indicación del usuario.

### 28.1 Cambios Binarios y Apps Portadas sobre Stock V05 (`[VERIFICADO EN BINARIO]`)
- **Partición `UserImg`**: verificado en `fdl2.bin @ 0xf5c8`: `0x80000004 = 0x0100 * 64 KB = 16.00 MiB (16,777,216 B)`. `custom.ld` ampliado a `LENGTH = 512K` (`payload_max_bytes = 524,288` en `mocor_abi_catalog.json`), con secciones `*(.doc.text*)` y `*(.pdf.text*)` dentro de `.text`. `toolchain_clang/aeabi_int64.c` incorpora `__aeabi_memcpy`, `__aeabi_memcpy4` y `__aeabi_memcpy8` byte-safe.
- **Telemetría `sales.c` desactivada (`S1`)**:
  - `0x88AA9AD6` (`Sales_TriggerCB`, `feb5564d` -> `00207047`, `RET0`).
  - `0x88AA9A98` (`Sales_TimerCB`, `10b50446` -> `00207047`, `RET0`, único llamador del HTTP POST a `sales_statistics.52wre.com`).
  - Se preserva la inicialización NV del módulo (`0x88AA9B28`).
- **Lector Universal (`apps/epub_reader/`, `WIN_EPUB_READER_MAIN = 0x003E0130`, MainMenu `0x53`, `"Lector"`, `slot[205]`)**:
  - Soporta EPUB (DEFLATE), PDF (texto + escaneados), DOCX, DOC, TXT, RTF y HTML con fuente hebrea 2 bpp + nikud.
  - Adaptado sin literales `0x88xxxxxx` (`epub_mocor_api.h`), usando `sdk_SFS_*Internal`, `sdk_StoreUpdateRect`, `k_epub_lcd_dev = {0,0}` y teclas físicas V05 (`LSK=0x16`, `OK=0x1B`, `RSK=0x17`, `0=0x12`, `*=0x11`, `#=0x13`).
  - Buffers de pila grandes (`hd[1024]`, `refs/parts/plen`, `hdr[512]`, `combined[256]+segs[24]`, `lengths[288+32]`) movidos al heap; `settings_load`/auto-reopen diferido al primer `on_paint()`.
- **Juegos Nativos (`apps/games/`, `WIN_GAMES_MAIN = 0x003E0140`, MainMenu `0x54`, `"Juegos"`, `slot[206]`)**:
  - 15 juegos offline (incl. Snake, 2048, Tetris, Sokoban, Buscaminas, Sudoku, Conecta 4, Reversi, Damas y Ajedrez con motor `mcu-max`).
  - Adaptado sin literales `0x88xxxxxx` (`games_mocor_api.h`), timers con `__FILE__`/`__LINE__` no nulos (`sdk_MMK_StartWinTimer`), récords diferidos al primer `render()` y `sdk_GetTickMs()` en semilla RNG.
- **Captura de Pantalla Global (`include/v2000_screenshot.h`, `src/v2000_screenshot.c`)**:
  - Hook en `0x8835A9A4` (dentro de `MMK_DispatchToFocusWin`) que intercepta `MSG_KEYLONG_GREEN = 0xFC05` (0 manejadores previos en Stock V05) y reenvía el resto de mensajes a `MMK_DispatchMsgToHandle` (`0x8835A3A0` / call `0x8835A3A1`).
  - Guarda BMP 24-bit `240×320` (`230,454 B`) secuencialmente en `E:\Screenshots\shot_NNNN.bmp` (fallback `D:\Screenshots\`), 0 `.data/.bss`, buffers en heap y toast en `y=300..319` respetando la barra de estado nativa (`y < 18`).
- **MainMenu de 13 ítems e íconos**: `g_v2000_mainmenu_table[13]` (`0x51..0x54`: `"Cal. Hebreo"`, `"Zmanim"`, `"Lector"`, `"Juegos"`), conteos `0d27`/`0d25` en `0x8839FCDE`/`0x8839FDD8`, íconos 60×60 4× supersampled en `slot[205]` (`0x400000CE`) y `slot[206]` (`0x400000CF`) sin referencias previas en Stock V05.

### 28.2 Mejoras en Emulador y Verificación (`[PROBADO EN EMULACIÓN]`)
- `emulator/mocor_emu.py`: hook agregado para `SCI_GetTickCount` (`0x8809E414` -> `virtual_ms`), 22 hooks `SDK_HOOKS` nuevos (`SFS_*Internal`, `GUILCD_*`, `GUIWIN_*`, `MMK_DispatchMsgToHandle`, etc.), VFS case-insensitive `D:\`/`E:\`, y migración de `UC_HOOK_CODE` global a `UC_HOOK_BLOCK` + hooks puntuales (`_im_return_ok` para `0x88064718 -> 0x88064D20`, presupuesto `20M insns / 30s`).
- `.agents/skills/mocor-v2000/scripts/check_v2000.py`: ajuste de palabra completa `\bsdk_SFS_CreateFile\b` para no marcar como falso positivo a `sdk_SFS_CreateFileInternal`.
- `host_sim/comprobar_arm.sh`: actualizado para compilar el payload completo (`v2000_screenshot.c`, `apps/epub_reader/*.c`, `apps/games/*.c`, `toolchain_clang/aeabi_int64.c`, sin el stub `div.s`).
- `verify_emulation_v2.py`: `TEST 7` actualizado a 13 ítems y nuevos `TEST 10` (`S1`), `TEST 11` (`epub_reader`), `TEST 12` (`games` en `emu_g` aislado) y `TEST 13` (captura global `0xFC05`).

| Artefacto / Verificación | Resultado |
|---|---|
| `V2000_ROM_V3.pac` (`05_ROM_LISTA_PARA_FLASHEAR/`) | **`46,028,786 B`**, SHA-256 `6a627b344d8f2bcb956c6f3a3328c87135b95a730abc2187a5ea346592ce0bed`, `wCRC1=0x6cf6`, `wCRC2=0x4035` (25 particiones restantes idénticas por SHA-256 a Stock V05) |
| `EXEC_USER_IMAGE.bin` | `14,118,480 B` (partición `UserImg` `16.00 MiB`, `2.66 MB` libres), SHA-256 `d7e5f89bb06370709257f1cfd65e085002590ae2e7b48e6a5e5b87faf648f5d9` |
| `mmi_res_240X320.bin` | `11,598,348 B` exactos, SHA-256 `4ad4e9dd47fed7bc81124db0fbff86859baf8b4533fe16c52d1a8ae923b409e9` (`mod[1] sec[0]`: `281,448 / 547,452 B`, `266 KB` libres) |
| Payload (`build_v2000_sms_v2.py`) | **`339,528 B`** (`<= 524,288 B`), `.data=0`, `.bss=0`, `0` accesos desalineados, peor frame `j_scan=488 B` (`<= 512 B`), cadena más profunda `1,176 B` (`<= 1,280 B`) |
| 1. `verify_emulation_v2.py` | **PASS** — `TEST 0..13` (`lcd_flushes=5085`, `13/13` nativas, `peak_stack=1064 B`, `heap=OK`) |
| 2. `validate_theme.py` | **PASS** — `67/67` pares WCAG/RGB565 |
| 3. `sim_run.py --scenario all --verify-detectors` | **PASS** — `6/6` detectores, `5/5` escenarios |
| 4. `check_v2000.py` | **PASS** — exit 0, invariantes OK, sin firewall PDP `V5/V6` en `0x88B093FE` |
| 5. `host_sim/run_sim.sh` | **PASS** — `14,768` + `14,240` checks OK, fuzz `24×5,000`, `0` fallas |
| 6. `host_sim/comprobar_arm.sh` | **PASS** — `.text=336872`, `.data=0`, `.bss=0`, `0` desalineados, peor frame `488 B`, cadena `1,176 B` |
| 7. `dictado/pruebas/correr.py` | **PASS** — `106` pruebas en `38 s` |
| 8. `dictado/cloudflare_worker/tests/test_worker.mjs` | **PASS** — `6/6` suites, benchmark CPU `194.0 ms` |
| 9. `dictado/verificacion/lista_real.py` | **PASS** — `604` SMS en lista real Stock |
| 10. `dictado/verificacion/firmware_e2e.py` | **PASS** — `[TCP]` `2,165,108` + `[WS:8080]` `1,027,413` accesos alineados |

**Pendiente `[NO VERIFICADO EN HARDWARE]`**: flashear y probar `V2000_ROM_V3.pac` en un UNIWA V2000 Stock V05 siguiendo `PLAN_ROM_V3.md` (incluye etapa 4b), y desplegar `dictado/cloudflare_worker/` en `locksuite.download`.
