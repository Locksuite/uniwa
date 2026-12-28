"""Decodificacion de lo que manda el telefono y medicion de voz. Todo termina en PCM mono 16 bits."""
import asyncio
import io
import wave
from dataclasses import dataclass
from math import gcd

import numpy as np

PCM8K, PCM16K, ADPCM8K, ADPCM16K = 1, 2, 3, 4
AMR, WAV = 16, 17
CODECS = {PCM8K: 8000, PCM16K: 16000, ADPCM8K: 8000, ADPCM16K: 16000, AMR: 16000, WAV: 16000}

_PASO = [7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97,
         107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796,
         876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871,
         5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623,
         27086, 29794, 32767]
_IDX = [-1, -1, -1, -1, 2, 4, 6, 8]


def _tabla():
    t = []
    for i, p in enumerate(_PASO):
        fila = []
        for n in range(16):
            d = p >> 3
            if n & 1: d += p >> 2
            if n & 2: d += p >> 1
            if n & 4: d += p
            fila.append((-d if n & 8 else d, max(0, min(88, i + _IDX[n & 7]))))
        t.append(fila)
    return t


_TABLA = _tabla()


class AudioInvalido(Exception):
    pass


@dataclass
class Audio:
    pcm: np.ndarray          # int16 mono
    rate: int

    @property
    def segundos(self) -> float:
        return len(self.pcm) / self.rate

    def wav(self) -> bytes:
        b = io.BytesIO()
        with wave.open(b, "wb") as w:
            w.setnchannels(1); w.setsampwidth(2); w.setframerate(self.rate)
            w.writeframes(self.pcm.astype("<i2").tobytes())
        return b.getvalue()

    def a_16k(self) -> np.ndarray:
        return self.pcm if self.rate == 16000 else remuestrear(self.pcm, self.rate, 16000)


def remuestrear(x: np.ndarray, de: int, a: int) -> np.ndarray:
    """Sinc con ventana: al bajar corta lo que no entra en la nueva frecuencia (sin eso los agudos se
    vuelven ruido encima de la voz) y al subir no inventa ecos en los agudos."""
    g = gcd(de, a)
    fases, paso = a // g, de // g
    corte = min(1.0, a / de) * 0.95
    medio = int(np.ceil(16 / corte))
    k = np.arange(-medio + 1, medio + 1)
    t = k[None, :] - np.arange(fases)[:, None] / fases
    h = corte * np.sinc(corte * t) * np.cos(np.pi * t / (2 * medio + 1)) ** 2
    h = (h / h.sum(axis=1, keepdims=True)).astype(np.float32)
    n = len(x) * fases // paso
    y = np.concatenate([np.zeros(medio, np.float32), x.astype(np.float32), np.zeros(medio + 1, np.float32)])
    out = np.empty(n, np.int16)
    for i in range(0, n, 16384):
        m = np.arange(i, min(i + 16384, n), dtype=np.int64) * paso
        v = np.einsum("ij,ij->i", y[(m // fases)[:, None] + medio + k[None, :]], h[m % fases])
        out[i:i + len(m)] = np.clip(np.round(v), -32768, 32767)
    return out


def adpcm_a_pcm(datos: bytes, muestras: int | None = None) -> np.ndarray:
    pred, fila = 0, _TABLA[0]
    out = []
    pon = out.append
    for b in datos:
        for n in (b & 15, b >> 4):
            d, i = fila[n]
            pred += d
            if pred > 32767: pred = 32767
            elif pred < -32768: pred = -32768
            fila = _TABLA[i]
            pon(pred)
    a = np.array(out, dtype=np.int16)
    return a if muestras is None else a[:muestras]


async def _ffmpeg(datos: bytes, plazo: float = 20.0) -> np.ndarray:
    try:
        p = await asyncio.create_subprocess_exec(
            "ffmpeg", "-hide_banner", "-loglevel", "error", "-nostdin", "-protocol_whitelist", "pipe",
            "-i", "pipe:0", "-ac", "1", "-ar", "16000", "-f", "s16le", "pipe:1",
            stdin=asyncio.subprocess.PIPE, stdout=asyncio.subprocess.PIPE, stderr=asyncio.subprocess.DEVNULL)
    except FileNotFoundError as e:
        raise AudioInvalido("falta ffmpeg para este formato") from e
    try:
        out, _ = await asyncio.wait_for(p.communicate(datos), plazo)
    except asyncio.TimeoutError as e:
        p.kill()
        await p.wait()
        raise AudioInvalido("ffmpeg no termino") from e
    if p.returncode != 0 or not out:
        raise AudioInvalido("formato de audio no reconocido")
    return np.frombuffer(out[:len(out) & ~1], dtype="<i2").astype(np.int16)


async def decodificar(codec: int, datos: bytes, muestras: int) -> Audio:
    if codec in (PCM8K, PCM16K):
        return Audio(np.frombuffer(datos[:len(datos) & ~1], dtype="<i2").astype(np.int16), CODECS[codec])
    if codec in (ADPCM8K, ADPCM16K):
        n = muestras if 0 < muestras <= 2 * len(datos) else None
        return Audio(await asyncio.to_thread(adpcm_a_pcm, datos, n), CODECS[codec])
    if codec in (AMR, WAV):
        return Audio(await _ffmpeg(datos), 16000)
    raise AudioInvalido("codec desconocido")


def segundos_de_voz(a: Audio) -> float:
    """Voz por energia, adaptada al ruido de fondo. No recorta el audio: solo sirve para decidir
    si hubo voz (los modelos tipo Whisper inventan frases cuando se les da silencio)."""
    n = a.rate // 50
    k = len(a.pcm) // n
    if k == 0:
        return 0.0
    f = a.pcm[:k * n].astype(np.float32).reshape(k, n)
    f = f - f.mean(axis=1, keepdims=True)
    rms = np.sqrt((f * f).mean(axis=1))
    piso, fuerte = (float(v) for v in np.percentile(rms, (10, 95)))
    # Ante la duda cuenta como voz: el error caro es callar a alguien que hablo.
    umbral = max(60.0, min(piso * 2.5, fuerte * 0.5))
    return float((rms > umbral).sum()) * 0.02
