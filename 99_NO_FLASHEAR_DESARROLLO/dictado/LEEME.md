# Servidor de dictado del V2000

El teléfono graba, manda la voz cifrada a este servidor y recibe el texto. El servidor prueba varios motores de transcripción en orden y termina en uno local, que no tiene cuotas ni depende de otra empresa. El protocolo está en [PROTOCOLO.md](PROTOCOLO.md).

## Qué hace para no parar

| Si pasa esto | Hace esto |
|---|---|
| Un motor falla | Pasa al siguiente en el acto |
| Un motor tarda más de 2,5 s | Larga el siguiente en paralelo y usa al que conteste |
| Un motor avisa "límite alcanzado" | Lo saltea el tiempo que pidió |
| Un motor viene fallando | Lo saltea cada vez más tiempo y lo vuelve a probar solo |
| Un motor inventa texto o se traba repitiendo | Descarta esa respuesta y prueba otro |
| Se cae el modelo local | Lo reinicia y repite el pedido |
| Se cuelga el servidor | systemd o Docker lo levantan de nuevo |
| Se corta el 4G | El teléfono sigue desde donde quedó |
| Se cae el servidor entero | El teléfono usa el segundo servidor, si hay uno |

La última fila importa: **con un solo servidor, ese servidor es el punto débil.** Para que de verdad no pare hacen falta dos, en empresas distintas, con el mismo `telefonos.json`.

## Instalación

Hace falta un servidor Linux siempre prendido, con IP o nombre fijo. Con el motor local conviene 4 núcleos, 4 GB de RAM y 10 GB de disco (estimado: no lo medimos, ver "Medir la precisión"). Sin él alcanza con 1 GB de RAM, pero el dictado pasa a depender de otras empresas.

### Con Docker

```bash
cd servidor
cp config.ejemplo.toml config.toml
printf 'GROQ_API_KEY=\nOPENAI_API_KEY=\n' > .env && chmod 600 .env    # completar las que se usen
docker compose run --rm -T dictado clave --archivo /datos/telefonos.json --nombre V2000 --direccion IP_DEL_SERVIDOR:7411
docker compose up -d
docker compose logs -f        # tiene que decir "motor local local listo"
```

### Sin Docker (systemd, Python 3.11 o más nuevo)

```bash
sudo apt install ffmpeg python3-venv
sudo useradd --system --home /opt/dictado dictado
sudo mkdir -p /opt/dictado && sudo cp -r servidor/. /opt/dictado/
cd /opt/dictado
sudo python3 -m venv venv && sudo venv/bin/pip install -r requirements-local.txt
sudo cp config.ejemplo.toml config.toml
sudo sh -c "printf 'GROQ_API_KEY=\nOPENAI_API_KEY=\n' > .env" && sudo chmod 600 .env
sudo venv/bin/python -m vd_servidor clave --archivo telefonos.json --nombre V2000 --direccion IP_DEL_SERVIDOR:7411
sudo chown -R dictado: /opt/dictado
sudo cp dictado.service /etc/systemd/system/ && sudo systemctl enable --now dictado
```

### Después, en los dos casos

1. Abrir el puerto **TCP 7411** en el firewall. El 7412 no se abre.
2. El comando `clave` muestra un texto que empieza con `DICTADO1`. Mandarlo por SMS al V2000, tal cual. En el V2000: abrir ese mensaje, **Opciones**, **Activar dictado**, **Aceptar**. Después conviene borrarlo.
3. Revisar `curl http://127.0.0.1:7412/salud` (con Docker: `docker compose exec dictado python -c "import urllib.request as u;print(u.urlopen('http://127.0.0.1:7412/salud').read().decode())"`). `"estado": "bien"` quiere decir que el motor local está listo. Con `"degradado"` funciona, pero sin el piso local.

La primera vez el motor local baja el modelo desde Hugging Face. Mientras tanto ya atienden los otros.

> **Ese SMS es la llave.** Quien lo lea puede usar tu servidor. Si se filtra, borrá ese teléfono de `telefonos.json`, generá otra clave, reiniciá el servicio y mandá el SMS nuevo. La ROM no lleva ninguna clave: no hace falta regrabarla.

## Medir la precisión con tu voz

Es la única forma seria de elegir el orden de los motores. Grabá 20 o 30 mensajes como los que dictás, en una carpeta: `01.wav` con el audio y `01.txt` con lo que dijiste, y así.

```bash
python -m vd_servidor evaluar --config config.toml grabaciones/
```

Muestra, para cada motor, cuántas palabras de cada 100 salieron mal y cuánto tardó. Dejá primero al mejor. Sumar a `pista` los nombres propios que uses seguido suele ayudar en los motores que la aceptan (Parakeet no la usa).

## Costos y límites

Leídos en las páginas oficiales el 24/12/2026. Cambian: confirmarlos antes de contratar.

| Motor | Precio | Mínimo | 100 dictados de 10 s por día |
|---|---|---|---|
| Groq `whisper-large-v3` | USD 0,111 por hora | 10 s por pedido | unos USD 0,93 por mes |
| Groq `whisper-large-v3-turbo` | USD 0,04 por hora | 10 s por pedido | unos USD 0,33 por mes |
| OpenAI `gpt-transcribe` | USD 0,0045 por minuto | no indica | unos USD 2,25 por mes |
| Local | solo el servidor | — | — |

- **Groq, límites:** 10 pedidos por minuto, 100 por día, 1.800 s de audio por hora y 7.200 s por día. La página los muestra bajo un título común a los planes gratis y pago, así que no queda claro si el pago tiene más. Al llegar contesta 429 y el servidor sigue con el próximo motor. Fuentes: [límites](https://console.groq.com/docs/rate-limits), [precios y formatos](https://console.groq.com/docs/speech-to-text).
- **OpenAI:** no tiene plan gratis para esto. `whisper-1`, `gpt-4o-transcribe` y `gpt-4o-mini-transcribe` dejan de andar el 26/02/2027, por eso el ejemplo usa `gpt-transcribe`. Fuentes: [precios](https://developers.openai.com/api/docs/pricing.md), [transcripción](https://developers.openai.com/api/docs/guides/speech-to-text).
- **Tope de gasto:** `presupuesto_usd_mes` en cada motor. Al llegar se saltea ese motor hasta el mes siguiente y el dictado sigue. Es una estimación propia; conviene poner también un tope en la cuenta del servicio.

## Privacidad

- La voz viaja cifrada hasta el servidor. Si se usan Groq u OpenAI, ellos reciben el audio (sin nombre ni número de teléfono). Para que nada salga del servidor, dejar solo el motor local.
- Audio y texto viven solo en memoria: se borran al entregarlos, o a los 15 minutos.
- Los registros guardan demora, motor y cantidad de letras. Nunca el texto, el audio ni las claves.

## Pruebas

```bash
cd pruebas && pip install -r requirements.txt && python3 correr.py
```

Usan el cliente C real contra el servidor real por TCP, con cortes y fallas a propósito, el mismo código compilado para el chip del teléfono en un emulador, y la aplicación Mensajes completa en el simulador (`prueba_rom.py`). No hace falta internet y tardan alrededor de un minuto. Los motores de esas pruebas son de mentira: prueban que el sistema no se caiga, **no la precisión**. Para eso está `evaluar`.

### Con el código original del teléfono

`verificacion/firmware_e2e.py` corre la imagen del `.pac` (nuestro código y el audio nativo del V05) en un emulador ARM y dicta contra el servidor real. Necesita los archivos de la ROM, que no están en el repositorio:

```bash
python3 verificacion/firmware_e2e.py STOCK_V05.pac ../v2000_sms_v2/out/EXEC_USER_IMAGE.bin ../v2000_sms_v2/out/sms_v2.elf
```
