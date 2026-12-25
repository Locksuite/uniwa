# VD1: protocolo de dictado entre el teléfono y el servidor

El teléfono manda la voz cifrada por TCP mientras se habla y recibe el texto. Está pensado para 4G que se corta: todo se puede reanudar y nada se cobra ni se transcribe dos veces.

- Cliente: `../v2000_sms_v2/src/voz/` (C sin libc, cero `.data`/`.bss`).
- Servidor: `servidor/vd_servidor/` (`sesion.py` es el protocolo solo, sin red) y `cloudflare_worker/` (Worker serverless por WebSocket).
- Todos los números van en little endian. Puerto por defecto: TCP 7411.
- **Transporte WebSocket (RFC 6455):** en los 7 puertos HTTP planos proxied de Cloudflare (`80`, `8080`, `8880`, `2052`, `2082`, `2086`, `2095`), `sms_v2_voice_red.c` encapsula automáticamente el flujo cifrado `VD1` en marcos binarios WebSocket (`GET /vd1`, enmascarado cliente→servidor). El servidor Python autodetecciona `GET ` en el mismo puerto que TCP `7411`.

## 1. Saludo y claves

Cada teléfono tiene un secreto de 16 bytes al azar. De ahí salen su `device_id` de 8 bytes y su clave (`psk`) de 32. En las conexiones la clave nunca viaja.

```
device_id = primeros 8 bytes de HChaCha20(secreto + secreto, "VD1\0id" + 10 ceros)
psk       = HChaCha20(secreto + secreto, "VD1\0k" + 11 ceros)
```

El secreto llega al teléfono una sola vez, en el SMS de configuración (sección 7).

| Quién | Bytes |
|---|---|
| Teléfono → servidor (28 B) | `"VD1"` `0x01`, `device_id` (8), `nonce_c` (16 al azar) |
| Servidor → teléfono (20 B) | `"VD1"` `0x01`, `nonce_s` (16 al azar), y enseguida el registro READY |

```
k     = HChaCha20(psk, "VD1\x01" + 4 ceros + device_id)
k     = HChaCha20(k, nonce_c)
k     = HChaCha20(k, nonce_s)
k_c2s = HChaCha20(k, "c2s" + 13 ceros)
k_s2c = HChaCha20(k, "s2c" + 13 ceros)
```

Los dos aportan azar, así que cada conexión usa claves nuevas y una grabación vieja de la red no sirve para nada. Si el teléfono es desconocido, el servidor sigue con una clave al azar: desde afuera se ve igual que una clave equivocada.

Vector de prueba: con `psk` = `00 01 … 1f`, `device_id` = `a0 … a7`, `nonce_c` = `10 … 1f`, `nonce_s` = `30 … 3f`:

```
k_c2s = e01c5231505856c790442eec741c8e819f76a92534d1fe0a44e61ff1510e643f
k_s2c = 00ec030d7659dda607fb130b735af46d074e92c434fd1818ce3e652ebba3f799
primer registro del teléfono con el mensaje PING (06):
        1100 f6 266fd9294033506a292a2fd5b5c1f480
```

## 2. Registros

```
largo u16 | cifrado (largo - 16 bytes) | sello de 16 bytes
```

- ChaCha20-Poly1305 (RFC 8439). `largo` va de 17 a 1416, o sea hasta 1400 bytes en claro.
- Datos adicionales sellados: los 2 bytes de `largo`.
- Nonce: 4 ceros + contador u64. Arranca en 0 y sube de a uno, por separado en cada sentido.
- Un registro que no abre corta la conexión. No se contesta el motivo.

## 3. Mensajes

El primer byte dice el tipo. Los bytes que sobren al final se ignoran (salvo en AUDIO, donde todo es audio), y un tipo desconocido después de START también, para versiones futuras.

Del teléfono:

| Tipo | Nombre | Contenido |
|---|---|---|
| `01` | START | `id_dictado` (16), `codec` u8, `forzar` u8, `idioma` (2 letras) |
| `02` | AUDIO | `posicion` u32, hasta 1024 bytes |
| `03` | FIN | `total` u32, `crc32` u32 de todo el audio, `muestras` u32 |
| `04` | CANCEL | borra el dictado del servidor |
| `05` | GOT | ya tengo el texto, se puede borrar |
| `06` | PING | |

Del servidor:

| Tipo | Nombre | Contenido |
|---|---|---|
| `81` | READY | `version` u8, `hora_unix` u32, `max_audio` u32 |
| `82` | START_OK | `tengo` u32, `estado` u8 (0 = recibiendo, 1 = ya está completo) |
| `83` | ACK | `tengo` u32 |
| `84` | ESTADO | `1` = transcribiendo. Se repite cada 2 s para que el teléfono sepa que sigue vivo |
| `85` | RESULT | `parte` u8 (desde 0), `partes` u8, `n` u16, texto UTF-16LE (n ≤ 640) |
| `86` | ERROR | `codigo` u8, `reintentable` u8 |
| `87` | PONG | |

Un texto de más de 640 letras va en varios RESULT seguidos, en orden, hasta 2600 letras en total. Si se corta a la mitad, en la conexión siguiente se manda de nuevo desde la parte 0.

Errores: 1 no se escuchó voz, 2 ningún motor contestó, 3 pedido inválido, 4 el CRC no coincide.

Códecs:

| Código | Formato | Peso |
|---|---|---|
| 1 | PCM 16 bits, 8 kHz | 16 KB/s |
| 2 | PCM 16 bits, 16 kHz | 32 KB/s |
| 3 | IMA ADPCM, 8 kHz | 4 KB/s |
| **4** | **IMA ADPCM, 16 kHz (el que se usa)** | **8 KB/s** |
| 16 / 17 | archivo AMR / WAV entero (el servidor lo abre con ffmpeg) | según el archivo |

El ADPCM no lleva encabezado: predictor e índice arrancan en 0 y la primera muestra de cada byte va en los 4 bits bajos.

## 4. Un dictado normal

```
teléfono                              servidor
saludo ─────────────────────────────▶
       ◀───────────────────────────── saludo + READY
START(id, codec) ───────────────────▶
       ◀───────────────────────────── START_OK(tengo=0)
AUDIO(0) AUDIO(1024) … ─────────────▶      (mientras se habla)
       ◀───────────────────────────── ACK(tengo)
FIN(total, crc, muestras) ──────────▶
       ◀───────────────────────────── ESTADO … ESTADO
       ◀───────────────────────────── RESULT(texto)
GOT ────────────────────────────────▶
```

## 5. Qué pasa cuando algo falla

- **Se corta la conexión.** El teléfono abre otra y manda START con el mismo `id_dictado`. El servidor contesta cuánto tiene y se sigue desde ahí. Lo repetido se ignora; un hueco corta la conexión.
- **Se corta mientras se transcribe.** El servidor termina igual y guarda el texto. Al volver, START + FIN lo devuelven en el acto, sin transcribir de nuevo.
- **Se cae un servidor.** El teléfono guarda todo el audio hasta tener el texto, así que pasa al siguiente (hasta 8) y se lo manda completo.
- **Fallan todos los motores.** ERROR 2 con `reintentable` = 1. El audio queda en los dos lados y `vd_retry` lo pide de nuevo.
- **"No se escuchó voz" y sí se habló.** `vd_retry` manda `forzar` = 1 y se saltea ese control.
- **CRC distinto.** ERROR 4: el servidor descarta su copia y el teléfono manda todo otra vez.

Esperas del teléfono: 10 s para conectar, 10 s para el saludo, 15 s de silencio total (con PING cada 5 s) y 3 s sin datos del micrófono. Entre vueltas completas de servidores espera 0,5 s, 1, 2, 4 y hasta 8 s, con algo de azar. Al terminar de hablar hay 45 s **sin ningún avance** antes de insistir con una conexión nueva; recién al tercer intento muestra el error. El error no borra el audio.

El servidor guarda audio y textos solo en memoria: hasta GOT, CANCEL o 15 minutos sin uso.

## 6. Cómo se conecta a la ROM

`vd_client.h` tiene la API. La ROM pone:

1. Un `VdOps` con red, micrófono, reloj y azar. Ninguna función puede bloquear. En el V2000 es `../v2000_sms_v2/src/sms_v2_voice_red.c`.
2. Un `VdClient` (unos 6,9 KB) y un `ring` del heap. Cada segundo de voz ocupa 8 KB: con 480 KB entra un minuto hablado sin señal.
3. Una llamada a `vd_step()` cada 50 a 100 ms mientras `vd_state()` no sea `VD_IDLE`, `VD_LISTO` o `VD_ERROR`.
4. `vd_stop()` al soltar, `vd_text()` al llegar a `VD_LISTO`, `vd_retry()` si el usuario reintenta y `vd_cancel()` si se arrepiente.

Compilar con `-mno-unaligned-access`. El azar de `entropy` tiene que ser distinto en cada arranque: mezclar varias fuentes (contador de ciclos, hora, ruido del micrófono) y no solo el reloj. Aunque el azar del teléfono fuera malo, el del servidor alcanza para que las claves de sesión no se repitan.

`pruebas/ops_posix.c` es un `VdOps` completo para PC: sirve de ejemplo y para el simulador.

## 7. SMS de configuración

```
DICTADO1 servidor:puerto[,servidor2:puerto2] CLAVE
```

- `servidor`: nombre o IPv4, hasta 47 letras. Todo entra en un solo SMS de 160.
- `CLAVE`: 32 letras base32 = secreto de 16 bytes + CRC-32 (little endian) de `servidor:puerto[,...]`, como está escrito, seguido del secreto. Si el SMS llegó cortado o cambiado, el teléfono lo rechaza.
- Se activa a mano: abrir el mensaje, Opciones, "Activar dictado". El teléfono muestra a qué servidor va a ir la voz y pide confirmar.

**Quien pueda leer ese SMS puede usar el servidor como si fuera ese teléfono**, y la operadora puede leerlo. Con el secreto y la red intervenida también podría escuchar los dictados. Si importa, conviene borrar el SMS después de activarlo y, ante la duda, generar una clave nueva.
