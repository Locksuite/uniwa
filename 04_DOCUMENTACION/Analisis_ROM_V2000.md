# Análisis de la ROM del Uniwa V2000 (UMS9117 / MOCOR)

> **Documento histórico**, del 20/11/2026, anterior a la V2. Lo vigente es la ROM V3: `ARCHIVO_MAESTRO_V2000.md`, sección 26.

Fecha del análisis: 2026-11-20 · Objetivo: entender cómo funciona la ROM para crear una versión mejorada
(conversaciones en hilo, más lugar para mensajes, calendario hebreo y más).

**Cómo leer este documento.** Cada afirmación importante lleva una etiqueta:

- **[VERIFICADO]** lo comprobé yo mismo en los binarios (hashes, desensamblado, parseo).
- **[INFERIDO]** es coherente con lo que vi en el código, pero no está probado de punta a punta.
- **[NO VERIFICADO]** es una hipótesis o algo que solo se puede probar en el teléfono.

Los scripts con los que verifiqué todo están en `99_NO_FLASHEAR_DESARROLLO\herramientas_analisis\`.

---

## 0. Resumen

1. **Qué es el teléfono.** Unisoc UMS9117 (T117), 4G Cat-1, sistema operativo MOCOR 20A (build `W20.46.4`),
   pantalla 240x320, NAND flash, banda 28B. El código de usuario es ARM Thumb-2. [VERIFICADO]
2. **Qué hay en la carpeta.** Tres ROMs: el **stock V05** (base original), la **kosher V09** de terceros
   (Machane Yedidim / "Holo", solo referencia) y **KOSHER_AR_V1**, que es un *parche binario sobre el stock V05*
   hecho por tu amigo. Esta última es la que está en `01_FLASHEAR_AQUI`. [VERIFICADO]
3. **Qué corría tu teléfono al hacer el backup.** El stock V05: kernel, `userimg` y `mmires` del dump son idénticos
   byte a byte a los del PAC stock, seguidos de relleno `0xFF`. Según me contaste, ahora corre la V1. [VERIFICADO]
4. **Qué hace V1.** Cambia solo dos imágenes (`EXEC_USER_IMAGE` y `mmi_res`): 237 bytes modificados más 6.272 bytes
   de código nuevo, 153 KB de logo y 3,8 KB de APNs. No toca kernel, bootloaders, FDL, NV ni DSP. [VERIFICADO]
5. **Por qué no ves conversaciones.** Lo más probable es que no haya mensajes guardados que agrupar (ver sección 5.8).
   La "pantalla previa" que describís coincide con la lista de conversaciones de V1 cuando está vacía. [INFERIDO]
6. **Hallazgos que hacen viable el proyecto:**
   - No hay firma ni hash en las imágenes (solo magia `DHTB` y tamaño). Por eso un parche arranca. [VERIFICADO]
   - El kernel ya soporta **hasta 1500 SMS** en el teléfono. El stock pide solo 200 desde el código de usuario. [VERIFICADO]
   - El idioma **hebreo ya viene en el stock**, con soporte bidi. Hay glifos y RTL disponibles. [VERIFICADO]
   - El calendario, el idle y el módulo de mensajes están en el código de usuario, que sí podemos parchear. [VERIFICADO]
7. **Límites a tener en cuenta:**
   - Las particiones del teléfono tienen poco margen libre (sección 2.3).
   - La capacidad real del almacenamiento de SMS (UserNV) no está medida (sección 5.2).
   - La V09 no sirve como base de código: es otra compilación, no un parche del stock (sección 7.4).

---

## 1. Inventario de la carpeta

| Carpeta / archivo | Qué es | Notas |
|---|---|---|
| `01_FLASHEAR_AQUI\CT16S_V2000_B28B_KOSHER_AR_V1.pac` | Build de tu amigo, 45,8 MB | Stock + parches. Los CRC del PAC son válidos. |
| `02_BACKUP_STOCK_V05\...V05_10222025.pac` | Firmware original, 45,7 MB | Es tu ruta de vuelta a stock. Guardalo. |
| `03_MI_BACKUP_CELULAR\*.bin` | Dump de tu teléfono (15:18-15:51 del 20/11) | `kernel`, `userimg`, `mmires`, `nv_full`, `nv_imei_cali`, `phasecheck`. `nv_backup` salió vacío (0 bytes). |
| `04_DOCUMENTACION\` | PDF comparativo previo, logo, este análisis | Ver la nota sobre el PDF en la sección 9. |
| `99_NO_FLASHEAR_DESARROLLO\kosher_referencia\` | PAC kosher V09 de terceros, 52 MB | Solo referencia. Es otra compilación. |
| `99_NO_FLASHEAR_DESARROLLO\scratch\` | Imágenes extraídas (`fw_b28b`, `fw_kosher`), toolchain `arm-gcc`, `old_scripts` | `old_scripts` son ~60 scripts de ingeniería inversa previos. |
| `99_NO_FLASHEAR_DESARROLLO\v2000_kosher_build\` | Fuente C (`kosher_ar.c`), linker, `build_v2000_kosher_ar.py`, `verify_emulation.py` | Es todo el pipeline de V1. |

**Privacidad.** `nv_full` y `nv_imei_cali` contienen IMEI y calibración de radio de TU teléfono, y `phasecheck`
contiene datos de serie. No los compartas (ni con tu amigo) y guardalos bien.

---

## 2. Arquitectura del firmware

### 2.1 Cadena de arranque y flasheo

```
BROM (en el chip) -> FDL1 (carga en RAM) -> FDL2 (escribe la NAND) -> particiones
Arranque normal:  boot0 (SPL) -> boot1 -> kernel RTOS -> imagen de usuario (MMI) + recursos
```

- `boot1` valida de la imagen del kernel solo la **magia `DHTB`** y el **tamaño** (strings `DHTBinvalid kernel img magic`
  y `kernel img size`). No hay verificación de hash ni de firma. [VERIFICADO]
- Como V1 no toca `boot0`, `boot1` ni `fdl1/fdl2`, el teléfono **siempre se puede recuperar** con ResearchDownload
  (modo BROM) y el PAC stock. Esta es la regla de oro del proyecto: nunca tocar esas cuatro piezas. [INFERIDO]

### 2.2 Las imágenes

| Imagen (en el PAC) | Rol | Notas |
|---|---|---|
| `fdl1.bin`, `fdl2.bin` | Cargadores de descarga | Idénticos en stock y V1. |
| `boot0.bin`, `boot1.bin` | Bootloaders | Idénticos en stock y V1. |
| `EXEC_KERNEL_IMAGE.bin` (12,6 MB) | Kernel RTOS, pila de módem, drivers, `mnsms_*`, FTL de NAND | Cabecera `DHTB` de 0x200 bytes. Base de carga `0x80A05E00`. |
| `EXEC_USER_IMAGE.bin` (13,8 MB) | Aplicación MMI: UI, mensajes, calendario, agenda | Cabecera `DHTB` de 0x200 bytes. Base `0x88000000` (offset de archivo = VA - `0x88000000`). |
| `mmi_res_240X320.bin` (11,6 MB) | Recursos: textos, imágenes, fuentes, logo, APNs | Contenedor `sres0001` (ver 2.4). |
| `NEMOL_CAT1_EVS_DM_DSP.bin`, `T117_CAT1_LTEA_DSP.bin` | DSP de audio (EVS, AMR-WB) y de módem LTE | No se tocan. |
| `PM_nemol_cm4*.bin` | Coprocesador Cortex-M4 (energía) | No se tocan. |
| `..._nvitem.bin` (717 KB) | NV de fábrica: calibración RF, red, IMS | 243 ítems, IDs 0x1..0xAF1. Formato en 2.5. |
| `..._deltanv.bin`, `UMS9117.xml` | Delta de NV y mapa de flasheo (BMA) | Sin cambios. |

**Formato `DHTB`.** Solo tres campos no nulos: magia `DHTB`, versión 1 y *tamaño del payload* en el offset `0x30`.
No hay ningún SHA-256 dentro de los 0x200 bytes (lo comprobé contra el payload). Cambiar una imagen solo exige
actualizar ese tamaño. [VERIFICADO]

### 2.3 Particiones del teléfono y espacio libre

La tabla de particiones **vive en la NAND del propio teléfono**. `fdl2` y `boot1` la imprimen
(`PARTITION INFO: part num = ...`) y `fdl2` avisa si la tabla del PAC no coincide con la del dispositivo
(`The Download partition table is inconsistent...`). El PAC no define tamaños. Los tamaños salen de tu dump:

| Partición | Tamaño | Stock V05 | Libre | V1 | Libre con V1 |
|---|---|---|---|---|---|
| `userimg` | 13,5 MiB (14.155.776) | 13.776.576 | 379.200 B | 13.785.216 | 370.560 B (~362 KB) |
| `mmires` | 12 MiB (12.582.912) | 11.598.348 | 984.564 B | 11.752.018 | 830.894 B (~811 KB) |
| `kernel` | 12,5 MiB (13.107.200) | 12.603.760 | 503.440 B | igual | 503.440 B |

[VERIFICADO] (los tamaños de partición salen del dump; el relleno final de cada uno es `0xFF`).

- **No se dumpearon** las particiones `usernv`/`runnv`/`fs`, que es donde viven los SMS y los contactos. Si tu
  herramienta de backup las lista, necesitamos sus tamaños (ver sección 8).
- La V09 trae `userimg` de 16,77 MB y `mmires` de 15,08 MB: **no entran** en estas particiones. Por eso la V09
  modifica `fdl2`, `boot0`, `boot1` y `cm4_AB` (otra tabla de particiones). Re-particionar es la operación más
  riesgosa de todas. Para V2 hay que **quedarse dentro del layout stock** (~360 KB de código nuevo disponibles). [INFERIDO]

### 2.4 Contenedor de recursos (`mmi_res`)

- Cabecera `sres0001`, directorio de entradas de 12 bytes (`nombre[4]`, `offset`, `tamaño`):
  `logo` (logo de arranque), `lang` (tabla de 31 idiomas) y `cscs` (tabla nombre-ID de recursos).
- Siguen las secciones `tres0001` (textos) y bitmaps `ABMP`/`ABMR`. [VERIFICADO] (estructura general)
- La tabla de idiomas del stock incluye: English, SimpleChinese, TraditionalChinese, Arabic, French, Hindi,
  Indonesian, Malay, Portuguese, Russian, Spanish, Thai, Vietnamese, Italian, Farsi, Turkish, German, Greece,
  **Hebrew**, Czech, Slovenian, Romanian, Croatian, Danish, Dutch, Finnish, Polish, Slovak, Swedish, Ukrainian... [VERIFICADO]
- Los recursos del stock contienen ~26.600 letras hebreas en UTF-16 (traducción de la interfaz).
  **[NO VERIFICADO]** falta comprobar en el teléfono que "עברית" aparezca en Ajustes -> Idioma.

### 2.5 Formato del NV

Contenedor: 4 bytes de cabecera (checksum) y luego ítems `{id:u16, len:u16, datos[len]}` alineados a 4 bytes.
`nv_full` de tu teléfono tiene los mismos 243 ítems que el `nvitem.bin` del PAC. **No contiene ningún ítem de SMS**
(IDs `0xC380+`): los mensajes viven en otra área de NV de usuario que el backup no incluyó. [VERIFICADO]

### 2.6 Qué borra el flasheo

El PAC (stock y V1 por igual) incluye entradas `EraseRunNV`, `EraseUserNV`, `Erase FS`, `EraseDU`,
`ERASE HIDDEN_DISK_C` y `PhaseCheck`, todas con `CheckFlag=1` ("obligatoria"). **Cada flasheo con estos PAC borra
SMS y contactos.** El XML lista ítems de NV de calibración/IMEI que la herramienta respalda y restaura, por eso el
IMEI sobrevive. Para desarrollar conviene un **PAC de desarrollo** sin entradas de borrado y solo con las particiones
que cambiaron (ver sección 8, fase 0). [VERIFICADO] (contenido del PAC) / [INFERIDO] (comportamiento de la herramienta)

---

## 3. Cómo se parchea esta ROM (técnica de V1)

1. Se parte de la imagen stock extraída (`scratch\fw_b28b`).
2. Cada parche **verifica los bytes originales esperados** en una dirección fija (`patch_exact`) y los reemplaza.
   Si el stock no coincide, el build aborta. Es una buena práctica que hay que conservar.
3. Los parches grandes son un `b.w`/`bl` de 4 bytes hacia **código nuevo** compilado en C con `arm-none-eabi-gcc`
   (`custom.ld`) y **anexado al final de la imagen de usuario** en `0x88D24000` (offset de archivo `0xD24000`).
4. Se actualiza el tamaño en la cabecera `DHTB` (offset `0x30`).
5. Se reempaqueta el PAC recalculando offsets y los dos CRC16 (`wCRC1` sobre los primeros 2120 bytes de la cabecera,
   `wCRC2` sobre todo lo que sigue). Reproduje ambos CRC sobre el PAC stock original y coinciden. [VERIFICADO]
6. Los recursos se tocan en el mismo lugar (APNs) o se anexan al final y se actualiza el directorio (logo).

El código nuevo no puede tener `.data`/`.bss`. Todo el estado va en pila, heap (`SCI_ALLOCA`) o NV.
Las funciones del firmware se llaman por dirección fija (ver apéndice).

---

## 4. Estado real de la V1

### 4.1 Parches (todos verificados contra el diff binario)

| Dirección (VA) | Qué toca | Efecto |
|---|---|---|
| `0x88AAE3A6` | `SetMaxNVSmsNum` (stock: `movs r3,#0xC8`) | Devuelve 1500 al kernel |
| `0x88AAE3F8`, `0x88AAE422`, `0x88B3D96E` | NV `0x70008` (200 B), lectura, escritura y escritor masivo | 1 bit por SMS (hasta 1592) |
| `0x885E8F2C`, `0x88B3E6EC`, `0x88B5B93E`, `0x88B5BD32` | NV `0x70011` (800 B) | 1 nibble por SMS (hasta 1500) |
| `0x8801BD34` | `GUI_ConvertSize` | Escala de fuente: Normal 76 %, Chica 64 %, Grande 100 % |
| `0x882FF3BC` | Manejador de códigos secretos del marcador | `*#3668#` abre el selector de fuente |
| `0x88AC7254/68`, `0x8833EC62`, `0x8833F540` | Lista blanca IMS, VoLTE por defecto | VoLTE activado por defecto |
| `0x88B093FE` | Activación de PDP | Solo permite los APN `ims` y `sos` (**sin datos móviles**) |
| `0x88BE9F8C`, `0x88BEA13C` | Tabla de un grupo de menú | Quita "Juegos" |
| `0x885D19DE`, `0x885CF32A`, `0x8836E4B2`, `0x88B58E14`, `0x88B5823E`, `0x88B79AA0` | Entradas de Navegador y Juegos | `return 0` (Cámara/DV se conservan) |
| `0x8833E90A`, `0x8833E912` | Idioma por defecto | Valor `0x0C` (Español) |
| `0x885944C8`, `0x8859470C`, `0x88594698` | Arranque/apagado | Sin sonido y sin animación |
| `0x882FF00A` | Ventana de marcado en llamada | Teclas de volumen durante DTMF |
| `0x883E53B0` | Ítem 5 "Mensajes" del menú principal | Salta a `custom_enter_sms_chat` |
| `mmi_res` `0x120` y `0x33C0C4...` | Directorio (`logo`) y 26 APN con MCC 722 | Logo FOX; APN IMS de Argentina; datos bloqueados |

El resultado de los parches de capacidad y de la escala de fuente comparte espacio: la **fuente se guarda en el byte
199 de NV `0x70008`** y se cachea en RAM en `0x81AD08BC`. Por eso el máximo es 1592 bits y no 1600. Funciona, pero es
un reuso poco limpio. Un V2 debería tener un lugar de configuración propio.

### 4.2 Qué se probó y qué no

- `verify_emulation.py` emula con Unicorn **solo el código nuevo**. Las funciones de SMS del firmware
  (`GetBoxCount`, `GetOrderByBox`, etc.) están **simuladas con stubs** (`attach_api_stubs`). Prueba la lógica de
  agrupar y ordenar con 250 SMS falsos, no el firmware real. [VERIFICADO]
- Tu experiencia: la ROM arranca y "funciona perfecto". Eso valida el pipeline (PAC, CRC, DHTB, código anexado). [VERIFICADO]
- Sin probar en el teléfono: capacidad real de 1500, lista de conversaciones con datos reales, selector `*#3668#`.

---

## 5. Cómo funcionan los SMS (núcleo del proyecto)

### 5.1 Dos capas

- **Kernel (`mnsms_*`)**: guarda y recupera los SMS (SIM y memoria del teléfono "ME") y habla con la red.
- **MMI (`mmisms_*`)**: lista de órdenes en RAM, interfaz, ventanas, envío y lectura. Está en la imagen de usuario.

### 5.2 Almacenamiento

- **En el teléfono (ME).** Cada SMS es un **registro NV de 232 bytes (0xE8)** con ID `0xC380 + id`
  (`mmisms_nv.c`: lectura en `0x88AAE34A`, escritura en `0x88AAE384`). [VERIFICADO]
- **Límite de usuario.** Al iniciar, el kernel llama a un callback de la capa de usuario (`user_set_nv_sms_max_num`).
  En el stock devuelve **200** (`0x88AAE3A6`). El kernel lo acota con `MN_NEW_SMS_IN_NV_MAX_NUM`. [VERIFICADO]
- **Límite duro del kernel: 1500 (`0x5DC`).** Aparece en tres asserts: `storage_indx < MIN(user_set, MAX)`
  (`0x80DF59EC`), el inicio de `mnsms_module.c` (`0x80DF5D94`) y `record_id <= MIN(...)` en `mnsms_api.c`
  (`0x80E74ED2`). Por lo tanto **V1 no necesita tocar el kernel**. En la SIM el máximo es 254 (`0xFE`). [VERIFICADO]
- **Metadatos en la capa MMI.** Dos ítems de NV indexados por id de SMS: `0x70008` (200 B) y `0x70011` (800 B).
  Con ellos el tope práctico del stock es 200 aunque el kernel admita 1500. V1 los reempaqueta (bits y nibbles). [VERIFICADO]
- Al iniciar, el kernel recorre los registros (hasta el máximo) leyendo cada uno. Con 1500 puede sumar tiempo de arranque. [INFERIDO]
- **[NO VERIFICADO]** La capacidad del área de NV de usuario (`usernv`): 1500 x 232 B = ~348 KB más sobrecarga.
  Si esa área es más chica, los SMS fallarían antes del tope de software. Hay que medirlo (sección 8).

### 5.3 Lista de órdenes en RAM

Global en `0x81ACE798`. Los SMS se organizan en **listas enlazadas por buzón**. Nodo de 0x74 (116) bytes,
puntero `next` en `+0x60`. [VERIFICADO]

| Función (stock) | Dirección | Comportamiento |
|---|---|---|
| `GetBoxCount(box)` | `0x88B3CDC0` | box 1 -> u16 en `+0x8A`; 2 -> `+0xA6`; 3 -> `+0xB4`; 4 -> `+0xC2`; 5 -> `+0x16A + +0x15C`; 6 -> suma de todos |
| `GetOrderByBox(box, idx)` | `0x88B3BE1A` | box 1: tres sublistas (`+0xC4/+0xC8/+0xCC`); 2 -> `+0xD0`; 3 -> `+0xD4`; 4 -> `+0xD8`; 5 -> `+0x198/+0x19C/+0x1A0` |
| `GetInfoByOrder` | `0x88B3C362` | Copia 0x74 bytes del nodo |
| `GetAddrByOrder` | `0x88388FFC` | Devuelve el número como ASCII. `+0xC` flags: bits 12-14 = SIM, bits 9-11 != 0 = dirección alfanumérica. Si no, `+0x10` largo, `+0x11` tipo, `+0x12` dígitos BCD |
| `IsInit` / `IsOrderReady` | `0x885E7DCE` / `0x885E8A6E` | Flags del módulo en `0x81ACE958` (byte `+5` = lista de órdenes ya construida) |

Nombres de buzón (inferidos de MOCOR): 1 = entrantes, 2 = enviados OK, 3 = envío fallido, 4 = borradores.
Esto coincide con lo que usa el código de V1. Campos útiles del nodo: `+0x04` hora, `+0x0C` flags,
`+0x3A` largo de vista previa, `+0x3C` vista previa en UTF-16 (28 caracteres). [INFERIDO] (campos de vista previa)

### 5.4 Ventanas y entradas (stock)

- Menú principal: tabla de saltos `b.w` por ítem desde `0x883E53AC`. El ítem 5 salta a `0x8836F6D2`
  (`MMIAPISMS_EnterSmsMainMenu`). [VERIFICADO]
- `MMISMS_EnterSMSMainMenuWin` (`0x88B72CE6`) tiene 1 llamador directo. `EnterMessageBoxWin` (`0x8838B124`) tiene 6.
  Un hilo completo debería cubrir todas las entradas (menú principal, tecla de mensajes del idle, popup de SMS nuevo,
  "enviar mensaje" desde contactos). V1 solo cubre el menú principal. [VERIFICADO]

### 5.5 El "chat" nativo del stock

Existen los nombres `MMISMS_CHATBOX_CHILD_WIN_ID`, `MMISMS_SHOW_CHAT_SMS_WIN_ID` y la función
`MMISMS_OpenShowChatSmsWin` (`0x883909AC`, un solo llamador en `0x885C71D8`). Recibe el buffer de lectura de **un**
mensaje (0x728 bytes) y crea una ventana. Es un visor estilo chat de un mensaje, **no una lista de conversaciones**. [INFERIDO]
Estos nombres también están en el stock, así que no son una prueba de que otra ROM tenga hilos.

### 5.6 Cómo lo resuelve V1

1. `custom_enter_sms_chat` abre una ventana propia. Si SMS no está inicializado, cae a la pantalla clásica.
2. **Lista de conversaciones**: fila 0 = "+ Nuevo SMS / Escribir o ver carpetas" (abre la pantalla clásica).
   Debajo, una fila por número, ordenada por último mensaje: `* ` si hay no leídos, nombre de la agenda o número,
   `(cantidad)`, y en la segunda línea fecha/hora y vista previa.
3. **Hilo**: lista de mensajes del número, del más viejo al más nuevo, `Recibido`/`Yo`/`! Error`, hora y 38
   caracteres. Tecla central = abrir el mensaje completo en el visor clásico. OK = responder.
4. **Normalización de números argentinos**: quita `+54`, `9`, `0` y el `15`, para agrupar `+54 9 11 xxxx xxxx`
   con `011 15 xxxx xxxx`.

Límites del diseño (importantes para V2): 160 conversaciones, 128 mensajes por hilo (se descartan los más viejos),
solo vista previa corta (no hay texto completo en el hilo), sin burbujas, punteros a nodos vivos de la lista de
órdenes entre refrescos y una sola entrada (menú principal). [VERIFICADO] (por lectura del código)

### 5.7 Verificación del acceso a datos

Desensamblé las funciones reales del firmware (`GetBoxCount`, `GetOrderByBox`, `GetAddrByOrder`) y los buzones 1, 2 y
3 que usa V1 corresponden a entrantes, enviados y fallidos. Es decir, **la capa de acceso que usa la lista de V1
es la misma que usa la bandeja de entrada del stock**: si el stock muestra mensajes, V1 los ve. [VERIFICADO]

### 5.8 Por qué no ves conversaciones

Con la V1 recién flasheada la memoria de usuario está **vacía** (el PAC borra NV y FS). Con 0 mensajes la lista tiene
una sola fila ("+ Nuevo SMS"), que lleva a la pantalla clásica. Eso es exactamente "una pantalla antes de los mensajes
normales". [INFERIDO]

**Prueba rápida:** hacete enviar un SMS (o enviátelo a vos), volvé a abrir Mensajes. Tiene que aparecer una fila nueva
con el número y `(1)`. Si no aparece, hay un fallo real y necesito saber qué dice exactamente la pantalla.

---

## 6. Calendario hebreo y "más"

### 6.1 Lo que ya hay en el stock

- Módulos: `mmicalendar_main.c` (calendario), `mmischedule.c` (agenda), `mmialarm*.c`, `mmiidle_*.c` (pantalla de
  inicio), `spml_bidi.c` (bidi), `spml_font*.c` (fuentes), `language.c`. [VERIFICADO]
- Hebreo como idioma completo (sección 2.4). Calendario con ventanas `MMICALENDAR_WIN`, `_OPTION`, `_WEEKLY`, `_QUERY`,
  `_DAILY`. El nombre `MMICALENDAR_LUNAR_DETAIL_WIN_ID` existe, pero no confirmé si el código lunar está compilado.
- Hay un conversor de segundos a fecha usado por V1: `Second2Tm` (`0x880C37C6`). Falta ubicar la función que
  devuelve la fecha actual (la usa el calendario). [NO VERIFICADO]

### 6.2 Propuesta por fases (de menor a mayor riesgo)

| Fase | Qué | Cómo | Riesgo |
|---|---|---|---|
| A | Ventana propia "Fecha hebrea" (hoy, mes, festividades, Rosh Jodesh, parashá) | Misma técnica que el chat de V1: tabla de ventana y callbacks. Sin editar recursos | Bajo |
| B | Fecha hebrea en la pantalla de inicio | Parche en el armado del texto de fecha de `mmiidle_*` (por ubicar) | Medio |
| C | Fecha hebrea en la grilla del calendario | Parche en el dibujado de celdas de `mmicalendar_main.c` | Medio-alto |
| D | Zmanim (jalat, hadlakat nerot, etc.) | Algoritmo solar (requiere trigonometría y ubicación). Se puede hacer en punto fijo | Medio |

- La conversión gregoriana a hebrea es aritmética entera (molad y dehiyot). Son ~2-4 KB de código. No hace falta
  ningún recurso extra: los nombres en hebreo se pueden poner como literales UTF-16 en el código nuevo.
- La **orientación RTL** de textos hebreos hay que probarla en el teléfono. El motor bidi existe, pero no sé si
  invierte textos arbitrarios dibujados desde código propio.
- **Configuración** (ciudad, latitud/longitud para zmanim): hoy V1 reutiliza un byte de NV de SMS. Para V2 conviene
  un ítem NV propio o un archivo en la FS. Hay que investigar la forma más segura.

### 6.3 Sobre V09

La V09 incluye zmanim y calendario (strings como "Midday (chatzot)", "Shemini Atzeret/Simchat Torah") en módulos
propios. **No hay forma de portarlo ni conviene copiarlo**:
es trabajo de terceros y además es otra compilación (ver 7.4).

> **Corrección (25/12/2026).** `holosys_sprd.c` y `holoutil_sprd.c` **no son de zmanim**: ya vienen en el Stock V09, que
> no tiene zmanim, y arman un pedido a internet con el identificador de la SIM. Ver la sección 26.1 del Archivo Maestro.

---

## 7. Riesgos y reglas

1. **Nunca tocar** `fdl1`, `fdl2`, `boot0`, `boot1`. Mientras queden intactos, el teléfono es recuperable por BROM.
2. **Cada cambio de formato de NV de SMS exige borrar NV de usuario.** V1 cambió la semántica de `0x70008`
   (de un byte por SMS a un bit por SMS) y de `0x70011`. Un flasheo que conserve NV con otra semántica puede leer
   basura. No mezclar versiones sin borrar.
3. **Backups:** conservar el PAC stock, `nv_imei_cali` y `nv_full`. No hay backup de `usernv`/`fs`.
4. **Direcciones fijas:** todos los parches dependen de que la base sea exactamente el stock V05 (`10222025`). Otra
   revisión del stock invalida las direcciones (los `assert` del build lo detectan).
5. **V09 no es base:** el diff `V05 -> V09` es una recompilación entera. Solo sirve como referencia de qué es posible.
6. **El PDF previo mezcla datos verificables con afirmaciones que no pude confirmar** (sección 9).
7. **Sin datos móviles:** V1 bloquea PDP salvo `ims`/`sos` (diseño "kosher"). Si V2 debe hacer MMS o internet,
   hay que revertir ese parche.

---

## 8. Plan para la versión mejorada (V2)

**Fase 0: preparación (poco esfuerzo, mucho valor)**
- Confirmar con vos: ¿qué muestra exactamente la pantalla previa?, ¿hay mensajes?, y si "más lugar para los
  mensajes" significa **capacidad** (V1 ya sube a 1500) o **más texto por pantalla** (V1 ya trae la escala de fuente).
- Armar un **PAC de desarrollo** (solo `UserImg` y `MMIRes`, sin entradas de borrado) para iterar sin perder SMS.
- Si tu herramienta de dump lo permite, respaldar `usernv`/`runnv`/`fs` y anotar sus tamaños.
- Revisar en el teléfono: si Mensajes -> Configuración tiene una pantalla de estado de memoria, debería mostrar
  X/1500 para el teléfono (y X/200 en el stock). También Ajustes -> Idioma (¿aparece עברית?).

**Fase 1: banco de pruebas más real**
- Emular con Unicorn las **funciones reales** del firmware (no stubs) sobre un estado de RAM sintético
  (lista de órdenes con nodos de 0x74 bytes).
- Probar capacidad enviando mensajes con comandos AT al teléfono, si la interfaz lo permite. [NO VERIFICADO]

**Fase 2: hilos v2**
- Texto completo por mensaje, con ajuste de línea (no solo vista previa), y respuesta en la misma pantalla.
- Sin límites de 160/128: asignación dinámica y paginado.
- Cubrir todas las entradas (sección 5.4) y borrar/marcar leído por conversación.
- Evitar punteros colgantes: guardar identificadores, no punteros al nodo.

**Fase 3: capacidad**
- Medir la capacidad de `usernv` y el costo de arranque con 1500 registros. Si hace falta más de 1500, requiere
  parchear el kernel (más riesgo) y no es necesario salvo que lo pidas.
- Alternativa: política de limpieza automática de mensajes viejos.

**Fase 4: calendario hebreo** (fases A-D de la sección 6.2)

**Decisiones que necesito de vos**
- ¿Cuál es la prioridad: hilos, capacidad, calendario hebreo?
- ¿Zmanim sí o no? ¿Qué ciudad?
- ¿Idioma de la interfaz: español, hebreo o selector?
- ¿Mantener el bloqueo de datos y juegos?

---

## 9. Sobre el PDF "Informe comparativo" previo

- Coincide con lo que verifiqué: tamaños de partición, qué imágenes cambian entre V05 y V09, NV con 243 vs 244 ítems.
- **No pude confirmar** que la V09 traiga "hilos de conversación": los nombres `MMISMS_*CHAT*` que cita también están
  en el stock V05, y no encontré en el código nuevo de V09 una lista de conversaciones por número.
- Las secciones de metodología (ResEditor, NV Editor, etc.) son teóricas y genéricas. El método real de V1 es
  el parcheo binario descrito en la sección 3.
- "VoLTE totalmente comprobado" no se puede comprobar sin red: solo sé que hay perfiles IMS para MCC 722 en los recursos.

---

## 10. Lo que no está verificado

- Que V1 muestre conversaciones con mensajes reales en el teléfono.
- Capacidad real del almacenamiento de SMS (`usernv`) y de la sublista de NV de ids >= 200.
- Que hebreo aparezca en Ajustes y que el bidi invierta textos propios.
- Dónde se obtiene la fecha actual desde código propio y dónde dibuja el idle su línea de fecha.
- Que el tiempo de arranque no empeore con muchos mensajes.
- Qué flasheaste exactamente (asumo `01_FLASHEAR_AQUI\...V1.pac`).

---

## Apéndice A: direcciones y estructuras clave (stock V05)

| Elemento | Valor |
|---|---|
| Base imagen de usuario / kernel | `0x88000000` / `0x80A05E00` (incluyen la cabecera DHTB de 0x200) |
| Código nuevo de V1 | `0x88D24000` (6.272 bytes) |
| Global de órdenes SMS / estado SMS | `0x81ACE798` / `0x81ACE958` |
| RAM de NV `0x70011` (800 B) | `0x81AD05A0` |
| Caché de fuente de V1 | `0x81AD08BC` |
| NV de SMS | `0xC380 + id` (232 B), metadatos en `0x70008` (200 B) y `0x70011` (800 B) |
| SDK | `SCI_ALLOCA 0x8809E1FC`, `SCI_FREE 0x8809E444`, `MMINV_READ 0x885FAC34`, `MMINV_WRITE 0x885FAD18` |
| Ventanas | `MMK_CreateWin 0x88B2745C`, `MMK_CloseWin 0x885FA242` |
| SMS | `EnterClassic 0x8836F6D2`, `ReadByOrder 0x880B84E8`, `OpenShowMsg 0x88390930`, `Reply 0x88389410` |
| Kernel SMS | init `0x80DF5D94`, escritura de registro `0x80DF59EC`, API `0x80E74ED2` |

## Apéndice B: herramientas

En `99_NO_FLASHEAR_DESARROLLO\herramientas_analisis\` (correr con `python -I script.py`; necesitan `capstone`, `numpy`):

| Script | Para qué |
|---|---|
| `fwlib.py` | Biblioteca: carga imágenes, desensambla Thumb-2, referencias cruzadas, llamadores |
| `pac_info.py` | Parsea PAC, verifica CRC16, lista entradas |
| `dump_compare.py` | Compara el dump del teléfono con stock/V1/V09 |
| `verify_v1.py` | DHTB, diff V1 vs stock, integridad del PAC |
| `nv_parse.py` | Parseo de contenedores NV |
| `sms_apis.py`, `boxcount.py`, `sms_nv.py` | Desensamblado de las funciones de SMS y NV |
| `kernel_sms2.py` | Límite de SMS en el kernel |
| `chat_native.py`, `chat_native2.py` | Código de chat nativo del stock |
| `cal_scan.py`, `res_struct.py`, `res_lang.py` | Calendario, recursos e idiomas |

Intérprete usado: el de `C:\Users\israe\AppData\Local\hermes\hermes-agent\venv` (Python 3.11 con capstone, numpy,
unicorn y keystone).
