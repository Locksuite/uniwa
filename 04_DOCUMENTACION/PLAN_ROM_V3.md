# Plan para terminar la ROM V3 del V2000

Escrito el 25/12/2026. Los detalles técnicos están en la sección 26 del Archivo Maestro.

**Dónde estamos:** la ROM está armada y pasa todas las pruebas que se pueden hacer sin teléfono. **Todavía no corrió en ningún teléfono**, así que no está lista para usar todos los días. Lo que falta es probarla en uno, por etapas, de lo menos a lo más riesgoso.

## Decisiones tomadas

| Tema | Decisión | Por qué | Seguridad |
|---|---|---|---|
| Base | Stock V05 | Es la de fábrica de tu teléfono y calza con su memoria. V09 no trae ningún arreglo identificable y suma un módulo oculto que arma pedidos a internet con el identificador de la SIM (detalle en 26.1) | Alta en lo que se ve en los archivos. En contra: las ROM de Mensajes anteriores sobre V05 fallaron en el teléfono, y la única que arrancó era sobre V09 |
| Mensajes | 1.500 en hilos, código propio | El Stock guarda 200 y separa recibidos de enviados | Alta en el simulador |
| Dictado | Servidor propio con tres motores, el último adentro del servidor | Los servicios gratis cortan por límite. Con uno local al final siempre hay quien conteste | Alta en el funcionamiento. La precisión con tu voz está sin medir |
| Activar el dictado | Con un SMS | La ROM se graba una sola vez y no lleva claves | Alta |

## Etapas

### 0. Antes de tocar el teléfono
1. **Usar un teléfono que haya venido con V05.** Uno que vino con V09 no: puede tener una memoria que V05 no conoce.
2. **Copia de la calibración y el IMEI.** Es lo único que no se puede volver a bajar de ningún lado. Hace falta el volcado completo de la NV, de 768 KB, de **ese mismo teléfono** (`nv_full_COM11.bin` en `03_MI_BACKUP_CELULAR`). El de 256 KB está cortado y no sirve. Guardarla también fuera de la PC.
3. Tener a mano el `.pac` del **Stock V05 original**: es la vuelta atrás.
4. Pasar a la SIM o anotar los contactos y mensajes que importen. Batería arriba de 60 %.
5. Comprobar el archivo. En PowerShell: `Get-FileHash V2000_ROM_V3.pac`

| Archivo | Tamaño | SHA-256 |
|---|---|---|
| `V2000_ROM_V3.pac` | 46.028.786 B | `6a627b344d8f2bcb956c6f3a3328c87135b95a730abc2187a5ea346592ce0bed` |

(`wCRC1 = 0x6cf6`, `wCRC2 = 0x4035`. Para el dictado, además del VPS Python por TCP `7411`, ahora soporta **Cloudflare Worker** sin VPS en `dictado.locksuite.download:8080` por WebSocket sobre HTTP con el mismo cifrado ChaCha20-Poly1305: ver `99_NO_FLASHEAR_DESARROLLO/dictado/cloudflare_worker/README.md`.)

Las ROM viejas `CT16S_V2000_B28B_FOX_S30_HEB_ZMANIM.pac` y `..._SMS_V2.pac` **no** son esta: se reiniciaban.

### 1. Grabar y que arranque (30 minutos)

**Qué casillas marcar en ResearchDownload** (engranaje, *Main Page*, con el `.pac` ya abierto). El archivo viene con todo marcado, incluso borrar la memoria: hay que desmarcar.

| Qué tiene hoy el teléfono | Pasos |
|---|---|
| Stock V05, o una ROM hecha sobre V05 (FOX_S30, KOSHER) | Con `V2000_ROM_V3.pac`, marcar **solo `UserImg` y `MMIRes`** (`FDL` y `FDL2` van solas). Todo lo demás **sin marcar**, en especial `NV`, `EraseUserNV`, `EraseRunNV`, `Erase FS`, `BOOT0`, `BOOT1` |
| G3 o la ROM #2 con Java (hechas sobre V09) | Primero el Stock V05 original **completo**, con `NV` marcada para que el programa conserve la calibración. Eso borra mensajes y contactos. Prender, ver que tenga señal y que el IMEI (`*#06#`) sea el de la etiqueta. Recién después, el paso de arriba |

Prender, esperar 5 minutos sin tocar, apagar y prender dos veces.

**Bien si:** arranca siempre, tiene señal, hace y recibe una llamada, la hora está bien.
**Si falla:** volver al Stock V05 y anotar en qué pantalla quedó. Con eso se sigue desde los archivos.

### 2. Mensajes sin dictado (un día de uso)
Es la etapa que falló en versiones anteriores, por eso va sola. Con pocos mensajes primero:
1. Entrar y salir de Mensajes 20 veces.
2. Recibir un SMS con la lista abierta, con el hilo abierto y con el teléfono bloqueado.
3. Responder, reenviar, borrar un mensaje y una conversación. Mandar uno largo con ñ y tildes.
4. Mandar uno de más de 200 letras y ver que llegue entero y quede como un solo mensaje enviado.
5. Escribir algo, salir sin mandar, apagar, prender y volver: tiene que seguir ahí.
6. Apagar y prender: los mensajes siguen, en orden, y los que estaban bloqueados siguen bloqueados.

**Bien si:** ningún reinicio en un día.

### 3. Mensajes llenos (2 horas)
Pasar los 200 mensajes, que es el límite viejo, y después acercarse a 1.500. Medir cuánto tarda en abrir y mirar que el teléfono arranque con la memoria llena. Marcar como leída y después borrar una conversación de más de 100: tiene que mostrar el avance y no trabarse.
**Riesgo:** el arranque con muchos mensajes ya hizo que una ROM vieja se reiniciara sola. La causa conocida está corregida; el teléfono lo confirma.

### 4. Micrófono y 4G (1 hora, con el servidor andando)
1. Mandar el SMS de configuración y activar el dictado.
2. Dictar 3 segundos en un lugar con buena señal.
3. Dictar 30 segundos y 2 minutos.
4. Dictar y que entre una llamada en el medio. Dictar mientras suena una alarma.
5. Dictar en movimiento y en un lugar sin señal, y volver a tener señal.
6. Diez dictados seguidos, y después una llamada: que el micrófono ande normal.

**Bien si:** el texto llega o avisa por qué no, y nunca se reinicia.
**Riesgo:** es la parte más nueva. Si algo falla, el resto de la ROM funciona igual con el dictado sin activar.

### 4b. Lector, Juegos y Captura de pantalla (15 minutos)
1. **Lector** (menú principal `0x53`, ícono libro): abrir un `.txt` y un `.epub` desde `E:\Books\` (y un `.pdf`/`.docx` si tenés), probar fuente con `*`/`#` y marcador con `0`. Salir y verificar que la pantalla vuelve a apagarse normalmente (backlight).
2. **Juegos** (menú principal `0x54`, ícono gamepad): abrir Snake, 2048 y Ajedrez (`mcu-max`), jugar unas movidas, pausar/salir y confirmar que los récords se guardan en `E:\Games\` o `D:\Games\` y que no se cuelga.
3. **Captura de pantalla global**: desde cualquier pantalla (menú, Mensajes, Lector, Juegos), mantener pulsada la tecla **Verde** (~1 s). Debe aparecer el aviso abajo (`Captura: E:shot_0001.bmp`, o `D:` si no hay microSD) y guardarse un BMP 24-bit de `240×320` (`230.454 B`) en `E:\Screenshots\`. Verificar que una llamada corta con Verde sigue funcionando normal.
4. **Telemetría `sales.c` desactivada (`S1`)**: en los primeros minutos con datos activos no debería dispararse tráfico hacia `sales_statistics.52wre.com`.

### 5. Precisión (1 hora)
Grabar 20 o 30 mensajes tuyos y correr `evaluar` en el servidor (está en `dictado/LEEME.md`). Dice cuántas palabras de cada 100 salen mal con cada motor. Se deja primero al mejor y se cargan los nombres propios que usás.

### 6. Una semana de uso
Usarla como teléfono principal, con el Stock V05 a mano. Mirar batería, reinicios y mensajes perdidos. Recién ahí se puede decir que está terminada.

## Qué está probado y cómo

| Parte | Probado sin teléfono | Solo se sabe en el teléfono |
|---|---|---|
| Arranque | El `.pac` está bien armado y solo cambian 2 de sus 27 piezas | Que arranque |
| Mensajes | Pantallas, envíos, 1.500 SMS, pasos al azar en el simulador. Marcar leído y borrar, contra la lista de SMS **original** del teléfono en un emulador | Velocidad, memoria libre |
| Micrófono | La grabación con el programa de audio original, en un emulador | Cómo suena, si alcanza el volumen |
| 4G | El pedido de datos original, cortes, cambio de SIM, servidor caído | La señal, el APN de tu SIM, la batería |
| Dictado | Que el texto llegue siempre, con motores de prueba | Precisión con tu voz |
| `sales.c` (`S1`) | Callbacks `0x88AA9AD6` y `0x88AA9A98` verificados devolviendo `0` sin NV/timer/HTTP | Ausencia de tráfico real |
| Lector (`0x53`) | TXT + EPUB comprimido + hebreo con nikud en emulador, 0 leaks, backlight restaurado | Rendimiento en PDF escaneados/grandes en microSD |
| Juegos (`0x54`) | Snake + 2048 + Ajedrez (`mcu-max`), récord `.dat` en VFS, 0 leaks, backlight restaurado | Fluidez real en teclado y pantalla |
| Captura (`0xFC05`) | BMP `230.454 B` pixel-exacto (`shot_0001.bmp`, `shot_0002.bmp`) + passthrough de otras teclas | Escritura en microSD física y duración de pulsación larga |

## Riesgos que quedan

1. **Que no arranque o se reinicie.** Se vuelve con el Stock V05, también marcando solo `UserImg` y `MMIRes`. Los cargadores de arranque no se tocan, así que el modo de grabación sigue disponible.
2. **Memoria.** Al dictar pide hasta 550 KB. Si no hay, prueba con menos y, si tampoco, avisa en pantalla.
3. **El servidor.** Con uno solo, si se cae no hay dictado hasta que vuelva: el audio queda guardado mientras la pantalla siga abierta. Para que no pare nunca hacen falta dos, en empresas distintas. El teléfono ya acepta dos.
4. **Volver a V05 después de usar la V3:** el Stock muestra solo los primeros 200 lugares de mensajes, y algunos pueden aparecer bloqueados o en otra carpeta. Los demás no se borran, pero no se ven.
5. **Mensajes muy largos:** se mandan de a 319 letras. Lo que sobra de un dictado queda esperando y se carga después de mandar lo anterior.
6. **La SIM que se usa.** El dictado empieza por la SIM que tuvo datos la última vez (la primera vez, la SIM 1). Si falla tres veces seguidas, o no contesta en 40 segundos, prueba con la otra. Puede gastar datos de esa línea.
7. **Lo que la V3 no tiene** y el Stock sí: radio FM, navegador, MMS y 29 idiomas. Además corrige los APN argentinos, suma Lector universal, 15 juegos nativos y captura de pantalla global.
8. **Aviso de venta de fábrica (`sales.c`).** Anulado en V05 con el parche `S1` (`0x88AA9AD6` y `0x88AA9A98` -> `RET0`, conservando el init del módulo `0x88AA9B28`). Falta confirmarlo en hardware.
