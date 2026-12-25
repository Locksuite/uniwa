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


def leer_sms(t: str) -> tuple[str, bytes]:
    """Al reves que sms_configuracion: para cargar el mismo telefono en un segundo servidor."""
    p = t.split()
    try:
        if len(p) != 3 or p[0].upper() != "DICTADO1":
            raise ValueError
        b = base64.b32decode(p[2].upper())
        if len(b) != 20 or sms_configuracion(p[1], b[:16]).split()[2] != p[2].upper():
            raise ValueError
    except ValueError:
        raise ValueError('ese texto no es el SMS completo: empieza con DICTADO1 y va entre comillas') from None
    return p[1], b[:16]


def leer_env(archivo: Path) -> None:
    """Claves de los servicios escritas en .env al lado de config.toml. No pisa las que ya esten puestas."""
    try:
        lineas = archivo.read_text(encoding="utf-8").splitlines()
    except OSError:
        return
    for x in lineas:
        k, igual, v = x.partition("=")
        k = k.strip()
        if igual and k and not k.startswith("#") and not os.environ.get(k):
            os.environ[k] = v.strip().strip("\"'")


def nueva_clave(archivo: Path, nombre: str, secreto: bytes | None = None) -> bytes:
    """Agrega un telefono y devuelve su secreto de 16 bytes."""
    from .cripto import claves_telefono
    d = json.loads(archivo.read_text()) if archivo.exists() else {"telefonos": []}
    secreto = secreto or os.urandom(16)
    i, k = claves_telefono(secreto)
    d["telefonos"] = [x for x in d["telefonos"] if x["id"] != i.hex()]
    d["telefonos"].append({"nombre": nombre, "id": i.hex(), "psk": k.hex()})
    tmp = archivo.with_suffix(".tmp")
    fd = os.open(tmp, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    with os.fdopen(fd, "w") as f:
        json.dump(d, f, indent=1)
    if os.name == "posix" and os.geteuid() == 0:     # corrido con sudo: que el servicio lo siga pudiendo leer
        st = (archivo if archivo.exists() else archivo.resolve().parent).stat()
        os.chown(tmp, st.st_uid, st.st_gid)
    tmp.replace(archivo)
    return secreto


def cmd_clave(a) -> int:
    f = Path(a.archivo)
    try:
        if a.sms:                                        # segundo servidor: la misma clave que ya tiene el telefono
            _, secreto = leer_sms(a.sms)
            nueva_clave(f, a.nombre, secreto)
            print(f"Listo: ese telefono ya puede usar tambien este servidor ({f}). Reinicialo para que lo lea.", file=sys.stderr)
            return 0
        if not a.direccion:
            raise ValueError("falta --direccion servidor:puerto (o --sms con el SMS de otro servidor)")
        sms_configuracion(a.direccion, bytes(16))        # validar antes de tocar el archivo
        t = sms_configuracion(a.direccion, nueva_clave(f, a.nombre))
    except (ValueError, OSError) as e:
        print(f"No puedo: {e}", file=sys.stderr)
        return 2
    print(f"Listo: {f} (no lo subas a ningun lado). Reinicia el servidor para que lo lea.", file=sys.stderr)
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
        s.cuidar_pulso()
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
    k.add_argument("--sms", help="cargar aca el telefono que ya se configuro en otro servidor: el SMS DICTADO1 entre comillas")
    k.add_argument("--direccion", help="servidor:puerto como lo ve el telefono; hasta dos, separados por coma")
    e = sub.add_parser("evaluar"); e.add_argument("--config", default="config.toml"); e.add_argument("carpeta")
    a = p.parse_args()
    logging.basicConfig(level=logging.INFO, format="%(asctime)s %(levelname)s %(name)s %(message)s")
    if a.cmd == "clave":
        return cmd_clave(a)
    leer_env(Path(a.config).resolve().parent / ".env")
    if a.cmd == "servir":
        return asyncio.run(_servir(Path(a.config)))
    from .evaluar import evaluar
    return asyncio.run(evaluar(Path(a.config), Path(a.carpeta)))


if __name__ == "__main__":
    sys.exit(main())
