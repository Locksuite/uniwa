# Servidor de dictado del V2000

El teléfono graba, manda la voz cifrada a este servidor y recibe el texto. El servidor prueba varios motores de transcripción en orden y termina en uno local, que no tiene cuotas ni depende de otra empresa. El protocolo está en [PROTOCOLO.md](PROTOCOLO.md).

## Qué hace para no parar

| Si pasa esto | Hace esto |
|---|---|
| Un motor falla | Pasa al siguiente en el acto |
| Un motor tarda más de 2,5 s | Larga el siguiente en paralelo y usa al que conteste |
| Un motor se cuelga o viene lento | A la tercera vez seguida lo saltea un rato |
| Un motor avisa "límite alcanzado" | Lo saltea el tiempo que pidió |
| Un motor viene fallando | Lo saltea cada vez más tiempo y lo vuelve a probar solo |
| Un motor inventa texto, repite o devuelve casi nada | Descarta esa respuesta y prueba otro |
| Se cae el modelo local | Lo carga de nuevo; mientras tanto atienden los otros |
| Se cae o se cuelga el servidor | systemd o Docker lo levantan de nuevo |
| Se corta el 4G | El teléfono sigue desde donde quedó |
| Se cae el servidor entero | El teléfono usa el segundo servidor, si hay uno |

La última fila importa: **con un solo servidor, ese servidor es el punto débil.** Para que de verdad no pare hacen falta dos, en empresas distintas.

## Instalación, paso a paso

> **Alternativa sin VPS (Cloudflare Workers):** si ya tenés un dominio en Cloudflare (por ejemplo `locksuite.download`), podés desplegar el Worker de [`cloudflare_worker/`](cloudflare_worker/README.md) con un solo comando (`CLOUDFLARE_API_TOKEN=... sh cloudflare_worker/deploy.sh`). Usa WebSocket sobre HTTP plano en el puerto `8080` con el mismo cifrado extremo a extremo ChaCha20-Poly1305 y la cadena Groq → OpenAI → Workers AI.

Hace falta alquilar un servidor chico (un "VPS") con **Ubuntu 24.04** e IP fija, que queda siempre prendido. Con el motor local, que es el que no depende de nadie, conviene 4 núcleos, 8 GB de RAM y 40 GB de disco (es una estimación: falta medirla).

1. Crear el VPS y anotar su IP. Si la empresa tiene un firewall en su página, abrir ahí el puerto **TCP 7411**. El 7412 no se abre.
2. Entrar por SSH desde la PC (en Windows, abrir **PowerShell**): `ssh root@LA_IP`. En algunas empresas el usuario es `ubuntu`.
3. Copiar y pegar esto:

```bash
sudo apt update && sudo apt install -y git
git clone --depth 1 --filter=blob:none --sparse -b rom-mejorada-v3 https://github.com/Locksuite/uniwa
cd uniwa && git sparse-checkout set 99_NO_FLASHEAR_DESARROLLO/dictado/servidor
cd 99_NO_FLASHEAR_DESARROLLO/dictado/servidor && sudo sh instalar.sh
```

(Cuando el PR ya esté mezclado, la segunda línea va sin `-b rom-mejorada-v3`.) El instalador pone Docker, pregunta la IP y las claves de Groq y OpenAI (se pueden dejar vacías), arranca todo y muestra un texto que empieza con `DICTADO1`. La primera vez el modelo local tarda en bajar: si se corta la conexión, no pasa nada, el servidor sigue solo.

4. Mandar ese texto por SMS al V2000, tal cual. En el V2000: abrir ese mensaje, **Opciones**, **Activar dictado**, **Aceptar**. Después conviene borrarlo.

### Con dos servidores (lo recomendado)

Crear los dos VPS primero. En el primero, el último paso es:

```bash
sudo sh instalar.sh --direccion IP_DEL_PRIMERO:7411,IP_DEL_SEGUNDO:7411
```

Y en el segundo, con el SMS que mostró el primero, entre comillas:

```bash
sudo sh instalar.sh --sms "DICTADO1 IP_DEL_PRIMERO:7411,IP_DEL_SEGUNDO:7411 CLAVE"
```

Al teléfono va un solo SMS: ese mismo. Si ya habías instalado uno solo, corré los mismos dos comandos: el SMS nuevo reemplaza al anterior en el teléfono.

### Después

Todo desde la carpeta `servidor`:

| Para | Comando |
|---|---|
| Ver qué pasa | `sudo docker compose logs --tail 50` |
| Cambiar una clave o `config.toml` | editar `.env` o `config.toml` con `sudo nano` y después `sudo docker compose up -d --force-recreate` |
| Actualizar | `git pull` y `sudo docker compose up -d --build`. Si `git pull` dice que la rama no existe, es que el PR ya se mezcló: `git remote set-branches origin main && git fetch --depth 1 && git checkout -B main origin/main`, y de nuevo |
| Otro teléfono | `sudo docker compose run --rm -T dictado clave --archivo /datos/telefonos.json --nombre OTRO --direccion LA_IP:7411` y `sudo docker compose restart`. Con dos servidores, poner las dos direcciones y cargar ese SMS en el segundo con `sudo sh instalar.sh --sms "..."` |
| Estado | `sudo sh instalar.sh --estado` (solo mira, no toca nada) |

`bien` quiere decir que andan el motor principal y el local. `degradado`: hay dictado, pero falta uno de los dos; abajo dice cuál y por qué.

### Sin Docker (systemd, Python 3.11 o más nuevo)

Ubuntu 22.04 trae Python 3.10 y no alcanza. Desde la carpeta `dictado`:

```bash
sudo apt update && sudo apt install -y ffmpeg python3-venv
sudo useradd --system --home /opt/dictado dictado
sudo mkdir -p /opt/dictado && sudo cp -r servidor/. /opt/dictado/
cd /opt/dictado
sudo python3 -m venv venv && sudo venv/bin/pip install -r requirements-local.txt
sudo cp config.ejemplo.toml config.toml
sudo sh -c "umask 077; printf 'GROQ_API_KEY=\nOPENAI_API_KEY=\n' > .env"      # completar con sudo nano .env
sudo venv/bin/python -m vd_servidor clave --archivo telefonos.json --nombre V2000 --direccion LA_IP:7411
sudo chown -R dictado: /opt/dictado
sudo cp dictado.service /etc/systemd/system/ && sudo systemctl enable --now dictado
```

> **Ese SMS es la llave.** Quien lo lea puede usar tu servidor. Si se filtra, corré `sudo sh instalar.sh --nueva-clave` y mandá el SMS nuevo. Con dos servidores: en el primero, `--nueva-clave --direccion IP_DEL_PRIMERO:7411,IP_DEL_SEGUNDO:7411`; en el segundo, `--nueva-clave --sms "el SMS nuevo"`. Hay que hacerlo en los dos, porque la clave vieja sigue sirviendo donde no se borre. La ROM no lleva ninguna clave: no hace falta regrabarla.

## Medir la precisión con tu voz

Es la única forma seria de elegir el orden de los motores. Grabá 20 o 30 mensajes como los que dictás, en una carpeta: `01.wav` con el audio y `01.txt` con lo que dijiste, y así.

Desde la PC, copiarla al servidor (adentro de la carpeta `servidor`): `scp -r grabaciones root@LA_IP:uniwa/99_NO_FLASHEAR_DESARROLLO/dictado/servidor/`. Después, en el servidor:

```bash
sudo docker compose run --rm -T -v "$PWD/grabaciones:/grabaciones:ro" dictado evaluar --config /datos/config.toml /grabaciones
```

Sin Docker: `sudo -u dictado venv/bin/python -m vd_servidor evaluar --config config.toml grabaciones/`. Los WAV pueden tener cualquier frecuencia; se llevan a 16 kHz igual que en un dictado. Si un servicio avisa "límite alcanzado", espera y sigue. Carga otra copia del modelo local: hacen falta unos 2 GB de RAM libres. Lo que gasta en los servicios es aparte del tope.

Muestra, para cada motor, cuántas palabras de cada 100 salieron mal y cuánto tardó. Dejá primero al mejor. Sumar a `pista` los nombres propios que uses seguido suele ayudar en los motores que la aceptan (Parakeet no la usa). Que sean palabras sueltas, no frases enteras: si un motor devuelve la pista en vez de lo dicho, el servidor lo descarta.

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
- **Tope de gasto:** `presupuesto_usd_mes` en cada motor; el ejemplo trae USD 5 por mes en cada uno. Al llegar se saltea ese motor hasta el mes siguiente y el dictado sigue con los otros. El tope se respeta aunque no quede otro. Es una estimación propia; conviene poner también un tope en la cuenta del servicio.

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
