"""Corre todas las pruebas en paralelo y muestra un resumen. Uso: python3 correr.py [-v]
Necesita: gcc o clang (o "pip install ziglang"), ffmpeg y  pip install -r requirements.txt"""
import concurrent.futures as cf
import re
import subprocess
import sys
import time
from pathlib import Path

AQUI = Path(__file__).resolve().parent


def una(f: Path, clase: str):
    t = time.monotonic()
    try:
        r = subprocess.run([sys.executable, str(f), clase], cwd=AQUI, capture_output=True, text=True, timeout=180)
        cod, sal = r.returncode, r.stdout + r.stderr
    except subprocess.TimeoutExpired as e:
        cod, sal = -1, f"no termino en 180 s\n{e.stdout or ''}"
    n = re.search(r"Ran (\d+) test", sal)
    s = re.search(r"skipped=(\d+)", sal)
    return f"{f.stem}.{clase}", cod, int(n[1]) if n else 0, int(s[1]) if s else 0, time.monotonic() - t, sal


def main() -> int:
    t0, mal, total = time.monotonic(), 0, 0
    with cf.ThreadPoolExecutor() as ex:
        partes = [(f, c) for f in sorted(AQUI.glob("prueba_*.py")) for c in re.findall(r"^class (\w+)\(unittest", f.read_text(encoding="utf-8"), re.M)]
        for nom, cod, n, salt, dt, sal in ex.map(una, *zip(*partes)):
            bien = cod == 0 and n > 0
            mal += not bien
            total += n
            print(f"{'BIEN' if bien else 'MAL '}  {nom:30s} {n:3d} pruebas  {dt:5.1f} s" + (f"  ({salt} salteadas)" if salt else ""))
            for ln in re.findall(r"^pila maxima.*$", sal, re.M):
                print("      " + ln)
            if not bien or "-v" in sys.argv:
                print(sal)
    print(f"{'TODO BIEN' if not mal else 'HAY FALLAS'}: {total} pruebas en {time.monotonic() - t0:.0f} s")
    return 1 if mal else 0


if __name__ == "__main__":
    sys.exit(main())
