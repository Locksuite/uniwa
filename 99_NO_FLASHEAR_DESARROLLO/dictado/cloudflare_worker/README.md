# Dictado VD1 en Cloudflare Worker (`dictado.locksuite.download:8080`)

Alternativa sin servidor VPS al `servidor/` de Python. El UNIWA V2000 (que no tiene TLS) se conecta por **WebSocket sobre HTTP plano** en cualquiera de los 7 puertos que reenvía Cloudflare (`80`, `8080`, `8880`, `2052`, `2082`, `2086`, `2095`). La voz viaja **cifrada de punta a punta con ChaCha20-Poly1305** (`VD1`), exactamente igual que por TCP `7411`.

## Qué incluye

- `src/chacha20poly1305.js`: RFC 8439 ChaCha20-Poly1305 + HChaCha20 + IEEE CRC-32 en JS puro (sin dependencias).
- `src/adpcm.js`: decodificador IMA ADPCM (idéntico bit a bit a `audio.py` y `vd_adpcm.c`), VAD y codificador WAV.
- `src/texto.js`: limpieza y detección de inventos (portado de `vd_servidor/texto.py`).
- `src/engines.js`: cadena de motores **Groq (`whisper-large-v3`) → OpenAI (`gpt-transcribe`) → Workers AI (`@cf/openai/whisper-large-v3-turbo`)**.
- `src/index.js`: `/salud`, `/vd1` (WebSocket VD1) y `/descargar/<archivo>` (R2 opcional).
- `scripts/generar_sms.mjs`: genera el SMS `DICTADO1` y el secreto `TELEFONOS_JSON` (idéntico a `python -m vd_servidor clave`).
- `deploy.sh`: despliegue completo en **un solo comando**.
- `tests/test_worker.mjs`: pruebas unitarias, vector `PROTOCOLO.md`, E2E WebSocket en memoria y benchmark de CPU.

## Diferencia con el servidor Python (`cloudflared` + `vd_servidor`)

- **Worker (serverless)**: sin VPS ni mantenimiento; usa Workers AI de respaldo si no cargás `GROQ_API_KEY` ni `OPENAI_API_KEY`. Cada conexión vive en su isolate de Cloudflare, así que si se corta 4G a mitad de la transcripción el teléfono reintenta enviando el audio guardado en RAM (sin perderlo).
- **`vd_servidor` en VPS + `cloudflared`**: conserva transcripciones en curso entre reconexiones y permite motor local (`parakeet_onnx`/`faster_whisper`). El servidor Python también auto-detecta WebSocket (`GET /vd1`) en el mismo puerto que TCP `7411`.

## Despliegue en 1 comando

Necesitás un token de Cloudflare (`CLOUDFLARE_API_TOKEN`) con permisos:
- `Workers Scripts: Edit`
- `Workers Routes: Edit`
- `DNS: Edit` (zona `locksuite.download`)
- `Zone Settings: Edit` y `Single Redirect: Edit` (si `Always Use HTTPS` está activo en la zona, lo reemplaza por una Redirect Rule que fuerza HTTPS en todo **excepto** `dictado.locksuite.download`)
- `Zone Configuration Rules: Edit` (desactiva `automatic_https_rewrites` solo en `dictado.locksuite.download`)

```bash
export CLOUDFLARE_API_TOKEN="..."
# Opcionales (si no están, usa Cloudflare Workers AI):
# export GROQ_API_KEY="..."
# export OPENAI_API_KEY="..."
sh 99_NO_FLASHEAR_DESARROLLO/dictado/cloudflare_worker/deploy.sh
```

El script crea el registro DNS, desactiva la redirección HTTPS **solo** en `dictado.locksuite.download`, despliega el Worker, genera la clave del teléfono, carga `TELEFONOS_JSON`, verifica `http://dictado.locksuite.download:8080/salud` e imprime el SMS `DICTADO1 dictado.locksuite.download:8080 <CLAVE>`.

> **Seguridad**: el SMS contiene la llave de tu servidor. No lo compartas ni lo subas al repo. Después de activarlo en el teléfono (abrir el SMS → Opciones → Activar dictado → Aceptar), conviene borrar el mensaje.

## Probar localmente (sin token ni red)

```bash
node 99_NO_FLASHEAR_DESARROLLO/dictado/cloudflare_worker/tests/test_worker.mjs
```
