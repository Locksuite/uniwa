"""python -m vd_servidor servir --config config.toml
python -m vd_servidor clave --direccion 203.0.113.7:7411 --archivo telefonos.json --nombre "V2000"
python -m vd_servidor evaluar --config config.toml carpeta/   (mide el error con tu propia voz)"""
import argparse
import asyncio
import base64
import json
import logging
import os
import re
import signal
import struct
import sys
import zlib
from pathlib import Path


_DIRECCION = re.compile(r"[A-Za-z0-9.-]{1,47}:[0-9]{1,5}")


def sms_configuracion(direccion: str, secreto: bytes) -> str:
    """El texto que se le manda por SMS al telefono: DICTADO1 servidor:puerto[,servidor2:puerto2] CLAVE"""
    partes = direccion.split(",")
    if len(partes) > 2 or not all(_DIRECCION.fullmatch(p) and 0 < int(p.rsplit(":", 1)[1]) < 65536 for p in partes):
        raise ValueError("la direccion va como servidor:puerto, o dos separadas por coma: 203.0.113.7:7411,dictado.ejemplo.com:7411")
    control = struct.pack("<I", zlib.crc32(direccion.encode() + secreto))
    t = f"DICTADO1 {direccion} {base64.b32encode(secreto + control).decode()}"
    if len(t) > 160:
        raise ValueError("no entra en un SMS: usar nombres de servidor mas cortos")
    return t


def nueva_clave(archivo: Path, nombre: str, secreto: bytes | None = None) -> bytes:
    """Agrega un telefono y devuelve su secreto de 16 bytes."""
    from .cripto import claves_telefono
    d = json.loads(archivo.read_text()) if archivo.exists() else {"telefonos": []}
    secreto = secreto or os.urandom(16)
    i, k = claves_telefono(secreto)
    d["telefonos"].append({"nombre": nombre, "id": i.hex(), "psk": k.hex()})
    tmp = archivo.with_suffix(".tmp")
    fd = os.open(tmp, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    with os.fdopen(fd, "w") as f:
        json.dump(d, f, indent=1)
    tmp.replace(archivo)
    return secreto


def cmd_clave(a) -> int:
    try:
        sms_configuracion(a.direccion, bytes(16))        # validar antes de tocar el archivo
        t = sms_configuracion(a.direccion, nueva_clave(Path(a.archivo), a.nombre))
    except ValueError as e:
        print(f"No puedo: {e}", file=sys.stderr)
        return 2
    print(f"Listo: {a.archivo} (no lo subas a ningun lado). Reinicia el servidor para que lo lea.", file=sys.stderr)
    print("Mandale este SMS al telefono, tal cual. Alla: abrir el mensaje, Opciones, Activar dictado.", file=sys.stderr)
    print(t)
    return 0


async def _servir(ruta: Path) -> int:
    from .config import ConfigInvalida, leer
    from .motores import SinMotores
    from .servidor import Servidor
    try:
        cfg, cadena = leer(ruta)
        s = Servidor(cfg, cadena)
        fin = asyncio.Event()
        for g in (signal.SIGTERM, signal.SIGINT):
            try:
                asyncio.get_running_loop().add_signal_handler(g, fin.set)
            except NotImplementedError:          # Windows
                pass
        await s.iniciar()
    except (ConfigInvalida, SinMotores, OSError, ValueError) as e:
        print(f"No puedo arrancar: {e}", file=sys.stderr)
        return 2
    await fin.wait()
    await s.cerrar()
    return 0


def main() -> int:
    p = argparse.ArgumentParser(prog="vd_servidor", description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = p.add_subparsers(dest="cmd", required=True)
    s = sub.add_parser("servir"); s.add_argument("--config", default="config.toml")
    k = sub.add_parser("clave"); k.add_argument("--archivo", default="telefonos.json"); k.add_argument("--nombre", default="V2000")
    k.add_argument("--direccion", required=True, help="servidor:puerto como lo ve el telefono; hasta dos, separados por coma")
    e = sub.add_parser("evaluar"); e.add_argument("--config", default="config.toml"); e.add_argument("carpeta")
    a = p.parse_args()
    logging.basicConfig(level=logging.INFO, format="%(asctime)s %(levelname)s %(name)s %(message)s")
    if a.cmd == "clave":
        return cmd_clave(a)
    if a.cmd == "servir":
        return asyncio.run(_servir(Path(a.config)))
    from .evaluar import evaluar
    return asyncio.run(evaluar(Path(a.config), Path(a.carpeta)))


if __name__ == "__main__":
    sys.exit(main())
