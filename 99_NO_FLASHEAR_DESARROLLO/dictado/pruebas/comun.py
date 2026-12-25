"""Compila el cliente C y arma los servidores de mentira para las pruebas."""
import asyncio
import ctypes
import json
import os
import socket
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

import numpy as np
from aiohttp import web

AQUI = Path(__file__).resolve().parent


def puerto_libre() -> int:
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]

VOZ = AQUI.parent.parent / "v2000_sms_v2" / "src" / "voz"
sys.path.insert(0, str(AQUI.parent / "servidor"))
CFLAGS = ["-std=c11", "-O2", "-Wall", "-Wextra", "-Werror", f"-I{VOZ}", f"-I{AQUI}"]
FUENTES = [str(VOZ / f) for f in ("vd_client.c", "vd_crypto.c", "vd_adpcm.c", "vd_conf.c")]
_dir = None


def carpeta() -> Path:
    global _dir
    if _dir is None:
        _dir = tempfile.TemporaryDirectory(prefix="vd1_")
    return Path(_dir.name)


def cc() -> list[str]:
    for c in ("clang", "gcc", "cc"):
        if shutil.which(c):
            return [c]
    return [sys.executable, "-m", "ziglang", "cc"]


def biblioteca() -> ctypes.CDLL:
    so = carpeta() / "libvd.so"
    if not so.exists():
        subprocess.run([*cc(), *CFLAGS, "-shared", "-fPIC", *FUENTES, str(AQUI / "puente.c"), "-o", str(so)], check=True)
    return ctypes.CDLL(str(so))


def binario(asan: bool = False) -> Path:
    b = carpeta() / ("cliente_asan" if asan else "cliente")
    if not b.exists():
        extra = ["-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-g"] if asan else []
        r = subprocess.run([*cc(), *CFLAGS, *extra, *FUENTES, str(AQUI / "ops_posix.c"), str(AQUI / "cliente_prueba.c"), "-o", str(b)])
        if r.returncode and asan:
            return binario(False)
        r.check_returncode()
    return b


def voz_falsa(segundos: float, rate: int = 16000, semilla: int = 1, impar: bool = False) -> np.ndarray:
    """No es voz, pero tiene lo que importa aca: silabas, pausas y ruido de fondo."""
    r = np.random.default_rng(semilla)
    n = int(segundos * rate) | int(impar)
    t = np.arange(n) / rate
    env = np.clip(np.sin(2 * np.pi * 3.1 * t) + 0.3, 0, 1) * (np.sin(2 * np.pi * 0.4 * t) > -0.6)
    x = env * (9000 * np.sin(2 * np.pi * 170 * t) + 4000 * np.sin(2 * np.pi * 910 * t) + 1500 * r.standard_normal(n))
    return np.clip(x + 40 * r.standard_normal(n), -32768, 32767).astype(np.int16)


class MotorFalso:
    """Imita POST /audio/transcriptions. `plan` = lista de respuestas; la ultima se repite.
    ("ok", texto) ("http", codigo, cabeceras) ("tarda", s, texto) ("basura",) ("corta",)"""

    def __init__(self, *plan):
        self.plan, self.pedidos = list(plan), []

    async def __aenter__(self):
        app = web.Application(client_max_size=64 << 20)
        app.router.add_post("/v1/audio/transcriptions", self._post)
        self._r = web.AppRunner(app, access_log=None, shutdown_timeout=0.1)
        await self._r.setup()
        s = web.TCPSite(self._r, "127.0.0.1", 0)
        await s.start()
        self.url = f"http://127.0.0.1:{s._server.sockets[0].getsockname()[1]}/v1"
        return self

    async def __aexit__(self, *_):
        await self._r.cleanup()

    async def _post(self, req):
        d = await req.post()
        campos = {k: v for k, v in d.items() if k != "file"}
        self.pedidos.append({"wav": d["file"].file.read(), "campos": campos, "aut": req.headers.get("Authorization")})
        que = self.plan.pop(0) if len(self.plan) > 1 else self.plan[0]
        if que[0] == "tarda":
            await asyncio.sleep(que[1])
            que = ("ok", que[2])
        if que[0] == "ok":
            return web.json_response({"text": que[1]})
        if que[0] == "http":
            return web.Response(status=que[1], headers=que[2] if len(que) > 2 else {}, text="{}")
        if que[0] == "corta":
            req.transport.close()
            return web.Response()
        return web.Response(text="<html>no soy json", content_type="text/html")


class Proxy:
    """Se mete entre el telefono y el servidor para romper la red de todas las formas utiles.
    fallas: lista, una por conexion (la ultima se repite). Claves: cortar_sube=N, cortar_baja=N (corta tras N bytes), cortar_texto=N (corta tras N bytes del texto),
    negro_baja=N (tras N bytes las respuestas no llegan pero la conexion sigue viva), rechazar, trozo=N, demora=s."""

    def __init__(self, puerto: int, *fallas: dict):
        self.puerto, self.fallas, self.n = puerto, list(fallas) or [{}], 0
        self.subio = 0

    async def __aenter__(self):
        self._s = await asyncio.start_server(self._con, "127.0.0.1", 0)
        self.mio = self._s.sockets[0].getsockname()[1]
        self._t = set()
        return self

    async def __aexit__(self, *_):
        self._s.close()
        for t in list(self._t):
            t.cancel()
        await asyncio.gather(*self._t, return_exceptions=True)

    async def _con(self, r, w):
        f = self.fallas[min(self.n, len(self.fallas) - 1)]
        self.n += 1
        yo = asyncio.current_task()
        self._t.add(yo)
        w2 = None
        try:
            if f.get("rechazar"):
                return
            r2, w2 = await asyncio.open_connection("127.0.0.1", self.puerto)
            a = asyncio.create_task(self._pasar(r, w2, f, "sube"))
            b = asyncio.create_task(self._pasar(r2, w, f, "baja"))
            await asyncio.wait({a, b}, return_when=asyncio.FIRST_COMPLETED)
            a.cancel(); b.cancel()
            await asyncio.gather(a, b, return_exceptions=True)
        except (OSError, asyncio.CancelledError):
            pass
        finally:
            for x in (w, w2):
                if x:
                    x.transport.abort() if f.get("rst") else x.close()
            self._t.discard(yo)

    async def _pasar(self, r, w, f, lado):
        total, corte, negro = 0, f.get("cortar_" + lado), f.get("negro_" + lado)
        while True:
            b = await r.read(f.get("trozo", 4096))
            if not b:
                return
            if f.get("demora"):
                await asyncio.sleep(f["demora"])
            if lado == "baja" and "cortar_texto" in f and len(b) > 1000:      # solo el texto pesa tanto
                w.write(b[:f["cortar_texto"]])
                await w.drain()
                return
            if corte is not None and total + len(b) >= corte:
                w.write(b[:corte - total])
                await w.drain()
                return
            total += len(b)
            if lado == "sube":
                self.subio += len(b)
            if negro is not None and total > negro:
                continue
            w.write(b)
            await w.drain()


ID, PSK = bytes.fromhex("0102030405060708"), bytes(range(100, 132))


async def dictar(pcm: np.ndarray, *puertos: int, asan: bool = False, psk: bytes = PSK, **op) -> dict:
    f = tempfile.NamedTemporaryFile(dir=carpeta(), delete=False)
    f.write(pcm.astype("<i2").tobytes()); f.close()
    args = ["--id", ID.hex(), "--psk", psk.hex(), "--pcm", f.name]
    for p in puertos:
        args += ["--ep", f"127.0.0.1:{p}"]
    for k, v in op.items():
        args += [f"--{k}", str(v)]
    p = await asyncio.create_subprocess_exec(str(await asyncio.to_thread(binario, asan)), *args,
                                             stdout=asyncio.subprocess.PIPE, stderr=asyncio.subprocess.PIPE)
    out, err = await asyncio.wait_for(p.communicate(), 50)
    os.unlink(f.name)
    if p.returncode:
        raise AssertionError(f"el cliente termino con {p.returncode}: {err.decode()[-1500:]}")
    r = [json.loads(x) for x in out.decode().splitlines()]
    return r[0] if len(r) == 1 else r
