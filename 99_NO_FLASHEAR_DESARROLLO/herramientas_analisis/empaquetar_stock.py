"""Empaqueta las ROM Stock V05 y V09 (y G3_full, si esta) en .zip de menos de 30 MB.

Solo lee: no modifica ni borra nada en C:\\V2000 ni en Descargas. No toca
03_MI_BACKUP_CELULAR (IMEI/NV). Deja el resultado en una carpeta del Escritorio.

Uso:  python empaquetar_stock.py [carpeta_de_busqueda ...]
"""
from __future__ import annotations

import io
import os
import pathlib
import struct
import sys
import zipfile

LIMITE = 29_000_000
# (alias, tamano exacto del .pac, tamano exacto de EXEC_USER_IMAGE.bin)
OBJETIVOS = [
    ("V05_stock", 45_686_882, 13_776_576),
    ("V09_stock", 45_946_842, 13_922_048),
    ("G3_full", 52_577_042, 16_773_120),
]
G3_NOMBRE = "3_\u05e6\u05d9\u05d1\u05d5\u05e8\u05d9\u05ea_\u05de\u05dc\u05d0\u05d4"  # "3_publica_completa"
EVITAR = ("03_MI_BACKUP_CELULAR", "node_modules", "$RECYCLE.BIN")
EXTRAS = ("02_api_map_v05_v09.json", "04_tail_atlas.json", "04_inline_hooks.txt")


def entradas_pac(d: bytes):
    """(id, nombre, datos) de cada particion del .pac Unisoc."""
    n, off = struct.unpack_from("<II", d, 52 + 1024)
    if not (0 < n < 200 and off + n * 2580 <= len(d)):
        raise ValueError("no parece un .pac de Unisoc")
    for i in range(n):
        e = off + i * 2580
        fid = d[e + 4 : e + 516].decode("utf-16le", "ignore").split("\0")[0]
        nom = d[e + 516 : e + 1028].decode("utf-16le", "ignore").split("\0")[0]
        sz = struct.unpack_from("<I", d, e + 1540)[0]
        pos = struct.unpack_from("<I", d, e + 1552)[0]
        yield fid, nom, d[pos : pos + sz] if sz and pos else b""


def es_objetivo(alias: str, user_sz: int, d: bytes) -> bool:
    try:
        return any(n == "EXEC_USER_IMAGE.bin" and len(x) == user_sz for _, n, x in entradas_pac(d))
    except (ValueError, struct.error):
        return False


def candidatos(raices):
    for r in raices:
        for base, dirs, files in os.walk(r):
            dirs[:] = [x for x in dirs if x not in EVITAR]
            for f in files:
                p = pathlib.Path(base) / f
                try:
                    tam = p.stat().st_size
                    if f.lower().endswith(".pac"):
                        yield f, tam, (lambda p=p: p.read_bytes()), str(p)
                    elif f.lower().endswith(".zip") and tam > 20_000_000:
                        with zipfile.ZipFile(p) as z:
                            for i in z.infolist():
                                if i.filename.lower().endswith(".pac"):
                                    yield (i.filename.split("/")[-1], i.file_size,
                                           (lambda p=p, n=i.filename: zipfile.ZipFile(p).read(n)),
                                           f"{p} -> {i.filename}")
                except (OSError, zipfile.BadZipFile):
                    continue


def comprimir(destino: pathlib.Path, archivos) -> int:
    with zipfile.ZipFile(destino, "w", zipfile.ZIP_LZMA) as z:
        for nom, datos in archivos:
            z.writestr(nom, datos)
    return destino.stat().st_size


def main() -> int:
    casa = pathlib.Path.home()
    raices = [pathlib.Path(a) for a in sys.argv[1:]] or [pathlib.Path(r"C:\V2000"), casa / "Downloads"]
    raices = [r for r in raices if r.is_dir()]
    escritorio = next((p for p in (casa / "Desktop", casa / "OneDrive" / "Desktop", casa / "Escritorio") if p.is_dir()), casa)
    sal = escritorio / "uniwa_para_claude"
    sal.mkdir(exist_ok=True)
    print("Buscando en:", ", ".join(map(str, raices)) or "(ninguna carpeta encontrada)")

    pendientes = {a: (t, u) for a, t, u in OBJETIVOS}
    extras: dict[str, bytes] = {}
    for r in raices:
        for base, dirs, files in os.walk(r):
            dirs[:] = [x for x in dirs if x not in EVITAR]
            for f in files:
                if f in EXTRAS and f not in extras:
                    extras[f] = (pathlib.Path(base) / f).read_bytes()

    listos = []
    for nombre, tam, leer, origen in candidatos(raices):
        for alias, (t, u) in list(pendientes.items()):
            if tam != t or (alias == "G3_full" and not nombre.startswith(G3_NOMBRE)):
                continue
            d = leer()
            if not es_objetivo(alias, u, d):
                continue
            print(f"  {alias}: {origen}")
            destino = sal / f"{alias}.zip"
            print("    comprimiendo (tarda un par de minutos)...")
            # El .pac entero se puede rearmar byte a byte a partir de su cabecera + particiones.
            n = comprimir(destino, [(f"{alias}.pac", d)])
            if n > LIMITE:
                partes = [x for x in entradas_pac(d) if x[2]]
                destino.unlink()
                esen = ("EXEC_USER_IMAGE.bin", "EXEC_KERNEL_IMAGE.bin")
                n1 = comprimir(sal / f"{alias}_1.zip", [(x[1], x[2]) for x in partes if x[1] in esen])
                resto = io.BytesIO(d)
                hdr = resto.read(struct.unpack_from("<II", d, 1076)[1] + struct.unpack_from("<II", d, 1076)[0] * 2580)
                n2 = comprimir(sal / f"{alias}_2.zip",
                               [("cabecera_pac.bin", hdr)] + [(f"{k:02d}_{x[1]}", x[2]) for k, x in enumerate(partes) if x[1] not in esen])
                listos += [(f"{alias}_1.zip", n1), (f"{alias}_2.zip", n2)]
            else:
                listos.append((destino.name, n))
            del pendientes[alias]
        if not pendientes:
            break
    if extras:
        listos.append(("extras.zip", comprimir(sal / "extras.zip", extras.items())))

    print("\nListo. Archivos en", sal)
    for nom, n in listos:
        print(f"  {nom:<18} {n / 1e6:5.1f} MB{'  <-- pasa de 30 MB' if n > 30_000_000 else ''}")
    for a in pendientes:
        print(f"  FALTA {a}: no encontre un .pac de {pendientes[a][0]:,} bytes")
    if os.name == "nt" and listos:
        os.startfile(sal)  # type: ignore[attr-defined]
    return 0 if "V05_stock" not in pendientes and "V09_stock" not in pendientes else 1


if __name__ == "__main__":
    raise SystemExit(main())
