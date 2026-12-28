"""Lectura de config.toml. Las claves de los servicios van en variables de entorno y las de los
telefonos en un archivo aparte: ninguna se escribe en config.toml ni en el repositorio."""
import json
import os
import tomllib
from dataclasses import dataclass, field
from pathlib import Path

from .motores import Cadena, Gasto, crear

PISTA = "Mensaje de texto en español rioplatense: vos, tenés, querés, dale, che, laburo, colectivo, WhatsApp."


class ConfigInvalida(Exception):
    pass


@dataclass
class Config:
    escuchar: str = "0.0.0.0"
    puerto: int = 7411
    salud_escuchar: str = "127.0.0.1"
    salud_puerto: int = 7412
    idioma: str = "es"
    pista: str = PISTA
    vida_s: float = 900.0
    max_audio_mb: int = 6
    max_ram_mb: int = 256
    conexiones_max: int = 200
    conexiones_por_ip: int = 16
    fallos_por_ip: int = 30
    dictados_por_minuto: int = 30
    inactividad_s: float = 60.0
    insistir_s: float = 30.0
    latido_s: float = 2.0
    claves: dict[bytes, bytes] = field(default_factory=dict)


def leer_claves(ruta: Path) -> dict[bytes, bytes]:
    if not ruta.exists():
        raise ConfigInvalida(f"no existe {ruta}: crealo con  python -m vd_servidor clave --archivo {ruta}")
    if os.name == "posix" and ruta.stat().st_mode & 0o077:
        raise ConfigInvalida(f"{ruta} lo puede leer cualquiera: chmod 600 {ruta}")
    out = {}
    for x in json.loads(ruta.read_text())["telefonos"]:
        i, k = bytes.fromhex(x["id"]), bytes.fromhex(x["psk"])
        if len(i) != 8 or len(k) != 32:
            raise ConfigInvalida("id o clave de largo incorrecto")
        out[i] = k
    if not out:
        raise ConfigInvalida("no hay ningun telefono cargado")
    return out


def leer(ruta: Path) -> tuple[Config, Cadena]:
    d = tomllib.loads(ruta.read_text(encoding="utf-8"))
    s = dict(d.get("servidor", {}))
    base = ruta.resolve().parent
    telefonos = base / s.pop("telefonos", "telefonos.json")
    gasto = s.pop("gasto", "gasto.json")
    raros = set(s) - {k for k in Config.__dataclass_fields__ if k != "claves"}
    if raros:
        raise ConfigInvalida("opciones desconocidas en [servidor]: " + ", ".join(sorted(raros)))
    cfg = Config(**s)
    cfg.claves = leer_claves(telefonos)
    try:
        motores = [crear(m) for m in d.get("motor", [])]
    except (TypeError, KeyError, ValueError) as e:
        raise ConfigInvalida(f"[[motor]] mal escrito: {e}") from e
    if not motores:
        raise ConfigInvalida("falta al menos un [[motor]]")
    if len({m.nombre for m in motores}) != len(motores):
        raise ConfigInvalida("hay dos motores con el mismo nombre")
    c = d.get("cadena", {})
    return cfg, Cadena(motores, gasto=Gasto(base / gasto if gasto else None), **c)
