"""Mide que motor entiende mejor TU voz: por cada audio.wav hace falta un audio.txt con lo que dijiste."""
import re
import time
import unicodedata
import wave
from pathlib import Path

import numpy as np

from .audio import Audio
from .config import leer
from .motores import MotorError
from .texto import limpiar


def palabras(t: str) -> list[str]:
    t = "".join(c for c in unicodedata.normalize("NFD", t.lower()) if not unicodedata.combining(c) or c == "\u0303")
    return re.sub(r"[^\w\s]", " ", unicodedata.normalize("NFC", t)).split()


def errores(ref: list[str], hip: list[str]) -> int:
    """Palabras cambiadas + faltantes + sobrantes (distancia de edicion)."""
    f = list(range(len(hip) + 1))
    for i, r in enumerate(ref, 1):
        ant, f[0] = f[0], i
        for j, h in enumerate(hip, 1):
            ant, f[j] = f[j], min(f[j] + 1, f[j - 1] + 1, ant + (r != h))
    return f[-1]


def leer_wav(p: Path) -> Audio:
    with wave.open(str(p)) as w:
        if w.getsampwidth() != 2:
            raise ValueError(f"{p.name}: tiene que ser WAV de 16 bits")
        x = np.frombuffer(w.readframes(w.getnframes()), dtype="<i2").reshape(-1, w.getnchannels())
        return Audio(x.mean(axis=1).astype(np.int16), w.getframerate())


async def evaluar(ruta_cfg: Path, carpeta: Path) -> int:
    cfg, cadena = leer(ruta_cfg)
    casos = [(w, w.with_suffix(".txt").read_text(encoding="utf-8")) for w in sorted(carpeta.glob("*.wav"))
             if w.with_suffix(".txt").exists()]
    if not casos:
        print("No encontre pares audio.wav + audio.txt")
        return 2
    print(f"{len(casos)} audios. Error = palabras mal de cada 100 (menos es mejor)\n")
    for m in cadena.motores:
        mal = total = 0
        seg: list[float] = []
        try:
            await m.iniciar()
            for w, dicho in casos:
                a = leer_wav(w)
                a = Audio(a.a_16k(), 16000)
                t = time.monotonic()
                r = limpiar(await m.transcribir(a, cfg.idioma, cfg.pista))
                seg.append(time.monotonic() - t)
                ref = palabras(dicho)
                mal += errores(ref, palabras(r)); total += len(ref)
            print(f"{m.nombre:22s} error {100 * mal / max(total, 1):5.1f} %   demora media {sum(seg) / len(seg):.1f} s")
        except MotorError as e:
            print(f"{m.nombre:22s} no se pudo probar: {e}")
        finally:
            await m.cerrar()
    return 0
