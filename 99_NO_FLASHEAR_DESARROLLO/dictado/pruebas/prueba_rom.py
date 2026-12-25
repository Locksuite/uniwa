"""Mensajes completo (la pantalla, el menu y el backend de red de la ROM) corriendo en el simulador del telefono
contra el servidor de dictado real, por TCP: configurar con el SMS, hablar, cortes de red, llamadas, falta de
memoria, claves malas y uso al azar. SIM_CC elige el compilador de 32 bits (por defecto gcc -m32 o ziglang)."""
import asyncio
import os
import shlex
import subprocess
import sys
import unittest
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import numpy as np

import comun
from comun import MotorFalso, voz_falsa
from prueba_red import Arnes, http
from vd_servidor.__main__ import sms_configuracion
from vd_servidor.cripto import claves_telefono

ROM = comun.VOZ.parent.parent
SECRETO = bytes(range(50, 66))
ID, PSK = claves_telefono(SECRETO)
CORTO = "¿Llegás a las 8? Yo salgo ahora, llevo ñoquis."
LARGO = " ".join(f"Palabra{i} niñez" for i in range(95))[:1590]


def cc32() -> list[str] | None:
    if os.environ.get("SIM_CC"):
        return shlex.split(os.environ["SIM_CC"])
    for c in (["gcc", "-m32"], [sys.executable, "-m", "ziglang", "cc", "-target", "x86-linux-musl", "-fno-sanitize=all"]):
        try:
            r = subprocess.run([*c, "-x", "c", "-", "-o", str(comun.carpeta() / "p32")], input=b"#include <stdio.h>\nint main(void){return 0;}\n", capture_output=True)
        except OSError:
            continue
        if r.returncode == 0:
            return c
    return None


def compilar(c: list[str]) -> Path:
    subprocess.run([sys.executable, "-I", "host_sim/gen_host_sdk.py"], cwd=ROM, check=True, stdout=subprocess.DEVNULL)
    src = ["src/nokia_ui.c", *(f"src/{p.name}" for p in sorted((ROM / "src").glob("sms_v2_*.c"))),
           *(f"src/voz/{p.name}" for p in sorted((ROM / "src/voz").glob("*.c"))),
           "host_sim/host_sdk.c", "host_sim/gen/host_sdk_stubs.c", "host_sim/host_dictado.c", "host_sim/sim_dictado.c"]
    cf = ["-O1", "-g", "-DV2000_HOST_SIM", "-DSMSV2_VOICE_BACKEND=3", "-Iinclude", "-Isrc", "-Ihost_sim", "-Ihost_sim/gen", "-Wall", "-Wextra",
          "-Wno-unused-parameter", "-Wno-pointer-to-int-cast", "-Wno-int-to-pointer-cast", "-fno-strict-aliasing"]
    d = comun.carpeta()

    def uno(f):
        o = d / (f.replace("/", "_") + ".o")
        subprocess.run([*c, *cf, "-c", f, "-o", str(o)], cwd=ROM, check=True)
        return str(o)
    with ThreadPoolExecutor() as ex:
        objs = list(ex.map(uno, src))
    subprocess.run([*c, *objs, "-o", str(d / "sim_dictado")], check=True)
    return d / "sim_dictado"


C32 = cc32()


@unittest.skipUnless(C32, "falta un compilador de 32 bits: pip install ziglang")
class Rom(unittest.IsolatedAsyncioTestCase):
    @classmethod
    def setUpClass(cls):
        cls.bin = compilar(C32)
        cls.voz = comun.carpeta() / "voz.pcm"
        cls.voz.write_bytes(voz_falsa(125.0).astype("<i2").tobytes())
        cls.capturas = os.environ.get("CAPTURAS", "")

    async def correr(self, prueba, servidor, puerto, texto=CORTO, dire="dictado.prueba", secreto=SECRETO, factor=20, semilla=None):
        env = dict(os.environ, **({"SEMILLA": str(semilla)} if semilla is not None else {}))
        p = await asyncio.create_subprocess_exec(
            str(self.bin), prueba, sms_configuracion(dire if ":" in dire else f"{dire}:{puerto}", secreto), str(self.voz), texto, str(factor),
            *([self.capturas] if self.capturas else []), cwd=ROM / "host_sim", env=env,
            stdout=asyncio.subprocess.PIPE, stderr=asyncio.subprocess.STDOUT)
        try:
            sal, _ = await asyncio.wait_for(p.communicate(), 100)
        except asyncio.TimeoutError:
            p.kill()
            return f"{prueba}: no termino"
        return None if p.returncode == 0 else f"{prueba} (semilla {semilla}) dio {p.returncode}:\n{sal.decode(errors='replace')[-1500:]}"

    async def grupo(self, *casos, texto=CORTO, a_la_vez=6, **kw):
        turno = asyncio.Semaphore(a_la_vez)

        async def uno(c):
            c = dict(prueba=c) if isinstance(c, str) else c
            async with turno, MotorFalso(("ok", texto)) as f, Arnes(http(f), claves={ID: PSK}, dictados_por_minuto=1000) as s:
                return await self.correr(servidor=s, puerto=s.puerto, texto=texto, **{**kw, **c})
        malos = [r for r in await asyncio.gather(*map(uno, casos)) if r]
        self.assertFalse(malos, "\n" + "\n".join(malos))

    async def test_de_punta_a_punta(self):
        await self.grupo("normal", dict(prueba="normal", dire="127.0.0.1"), "en_el_acto", "red_lenta", "otra_sim", "sim_con_un_rechazo", "llamada", "traba", "insistir")

    async def test_dos_minutos(self):
        await self.grupo("largo", texto=LARGO)

    async def test_la_red_falla(self):
        await self.grupo("corte", "sin_senal", "error_y_reintento", "datos_apagados", "pdp_mudo", "bloqueante", "dns_lento", "lleno")

    async def test_el_telefono_falla(self):
        await self.grupo(
            "cancelar", "microfono", "memoria", "config_mala", "sin_voz",
            dict(prueba="clave_mala", secreto=bytes(16)),
            dict(prueba="dos_servidores", dire="uno.ejemplo:7411,dos.ejemplo:8080"),
        )

    async def test_al_azar(self):
        await self.grupo(*(dict(prueba="azar", semilla=i, factor=60) for i in range(int(os.environ.get("SEMILLAS", "6")))))


if __name__ == "__main__":
    unittest.main()
