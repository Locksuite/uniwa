"""python -m vd_servidor servir --config config.toml
python -m vd_servidor clave --archivo telefonos.json --nombre "V2000"
python -m vd_servidor evaluar --config config.toml carpeta/   (mide el error con tu propia voz)"""
import argparse
import asyncio
import json
import logging
import os
import signal
import sys
from pathlib import Path


def nueva_clave(archivo: Path, nombre: str) -> tuple[bytes, bytes]:
    d = json.loads(archivo.read_text()) if archivo.exists() else {"telefonos": []}
    i, k = os.urandom(8), os.urandom(32)
    d["telefonos"].append({"nombre": nombre, "id": i.hex(), "psk": k.hex()})
    tmp = archivo.with_suffix(".tmp")
    fd = os.open(tmp, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    with os.fdopen(fd, "w") as f:
        json.dump(d, f, indent=1)
    tmp.replace(archivo)
    return i, k


def _c(b: bytes) -> str:
    return "{ " + ", ".join(f"0x{x:02X}" for x in b) + " }"


def cmd_clave(a) -> int:
    i, k = nueva_clave(Path(a.archivo), a.nombre)
    print(f"Listo: {a.archivo} (no lo subas a ningun lado).", file=sys.stderr)
    print("/* Clave del telefono. NO subir al repositorio ni compartir la ROM que la lleve adentro. */")
    print(f"#define VD_DEVICE_ID {_c(i)}\n#define VD_PSK {_c(k)}")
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
