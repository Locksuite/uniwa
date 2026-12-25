"""Mide que motor entiende mejor TU voz: por cada audio.wav hace falta un audio.txt con lo que dijiste."""
import asyncio
import re
import sys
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


def leer_caso(w: Path) -> tuple[Audio, str] | None:
    """El Bloc de notas guarda a veces en ANSI: probar las dos formas. Un archivo malo se saltea con un aviso."""
    try:
        crudo = w.with_suffix(".txt").read_bytes()
        try:
            dicho = crudo.decode("utf-8-sig")
        except UnicodeDecodeError:
            dicho = crudo.decode("cp1252", "replace")
        a = leer_wav(w)
        return Audio(a.a_16k(), 16000), dicho
    except (OSError, ValueError, EOFError, wave.Error) as e:
        print(f"{w.name}: lo salteo ({e})", file=sys.stderr)
        return None


async def _pedir(m, a: Audio, cfg) -> tuple[str, float]:
    """(texto, segundos). Un "limite alcanzado" no es un error del motor: esperar lo que pide y seguir."""
    for intento in range(4):
        t = time.monotonic()
        try:
            return await asyncio.wait_for(m.transcribir(a, cfg.idioma, cfg.pista), m.plazo_para(a)), time.monotonic() - t
        except asyncio.TimeoutError as e:
            raise MotorError("no contesto a tiempo") from e
        except MotorError as e:
            if not e.cuota or intento == 3 or (e.espera or 0) > 90:
                raise
            print(f"{m.nombre}: limite del servicio, espero {e.espera:.0f} s", file=sys.stderr)
            await asyncio.sleep(e.espera)
    raise MotorError("inalcanzable")


async def evaluar(ruta_cfg: Path, carpeta: Path) -> int:
    cfg, cadena = leer(ruta_cfg)
    casos = [c for w in sorted(carpeta.glob("*.wav")) if w.with_suffix(".txt").exists() and (c := leer_caso(w))]
    if not casos:
        print("No encontre pares audio.wav + audio.txt")
        return 2
    print(f"{len(casos)} audios. Error = palabras mal de cada 100 (menos es mejor)\n")
    for m in cadena.motores:
        mal = total = 0
        seg: list[float] = []
        corte = ""
        try:
            await m.iniciar()
            for a, dicho in casos:
                crudo, t = await _pedir(m, a, cfg)
                cadena.gasto.sumar(m, a)
                seg.append(t)
                ref = palabras(dicho)
                mal += errores(ref, palabras(limpiar(crudo))); total += len(ref)
        except MotorError as e:
            corte = str(e)
        if seg:
            print(f"{m.nombre:22s} error {100 * mal / max(total, 1):5.1f} %   demora media {sum(seg) / len(seg):.1f} s"
                  + (f"   (solo {len(seg)} de {len(casos)} audios: {corte})" if corte else ""))
        else:
            print(f"{m.nombre:22s} no se pudo probar: {corte}")
        await m.cerrar()
    return 0
