"""instalar.sh y los pasos de LEEME.md, con un "docker" de mentira que corre el servidor en esta misma maquina.
Prueba el guion y la configuracion, no la imagen."""
import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

import comun

SERVIDOR = comun.AQUI.parent / "servidor"
DOCKER = r"""#!%s -I
import os, signal, subprocess, sys, time
a, d = sys.argv[1:], os.environ["VD_DATOS"]
open(d + "/llamadas", "a").write(" ".join(a) + "\n")
assert a.pop(0) == "compose", a
c = a.pop(0)
env = dict(os.environ, PYTHONPATH=os.getcwd())
for x in open(".env") if os.path.exists(".env") else ():
    k, _, v = x.strip().partition("="); env[k] = v
aca = lambda l: [x.replace("/datos", d) for x in l]
if c in ("version", "build"): sys.exit(0)
if c == "run":
    ent = None
    while a[0].startswith("-"):
        if a.pop(0) == "--entrypoint": ent = a.pop(0)
    assert a.pop(0) == "dictado"
    sys.exit(subprocess.call([ent] + aca(a) if ent else [sys.executable, "-m", "vd_servidor"] + aca(a), env=env))
if c == "up":
    t = open("config.toml").read().replace("7411", "0").replace("7412", os.environ["VD_SALUD"])
    open(d + "/config.toml", "w").write(t)
    p = subprocess.Popen([sys.executable, "-m", "vd_servidor", "servir", "--config", d + "/config.toml"], env=env,
                         stdout=subprocess.DEVNULL, stderr=open(d + "/log", "a"), stdin=subprocess.DEVNULL, start_new_session=True)
    open(d + "/pid", "w").write(str(p.pid)); sys.exit(0)
if c == "exec":
    assert a[:3] == ["-T", "dictado", "python"], a
    sys.exit(subprocess.call([sys.executable, a[3], a[4].replace("7412", os.environ["VD_SALUD"])]))
sys.exit("docker de mentira: no conozco " + c)
"""


@unittest.skipUnless(os.name == "posix" and os.geteuid() == 0, "el instalador pide root")
class Instalador(unittest.TestCase):
    def setUp(self):
        t = tempfile.TemporaryDirectory()
        self.addCleanup(t.cleanup)
        self.t = Path(t.name)
        (self.t / "bin").mkdir()
        (self.t / "bin" / "docker").write_text(DOCKER % sys.executable)
        (self.t / "bin" / "docker").chmod(0o755)
        (self.t / "bin" / "ufw").write_text("#!/bin/sh\necho Status: inactive\n")
        (self.t / "bin" / "ufw").chmod(0o755)

    def servidor(self, n):
        d = self.t / n
        shutil.copytree(SERVIDOR, d, ignore=shutil.ignore_patterns("__pycache__", "config.toml", ".env", "telefonos.json"))
        ej = (d / "config.ejemplo.toml").read_text()
        (d / "config.ejemplo.toml").write_text(ej.replace('"parakeet_onnx"', '"falso"').replace('modelo = "nemo-parakeet', '# modelo = "nemo-parakeet'))
        (self.t / (n + "_datos")).mkdir()
        return d

    def correr(self, d, *args, salud=0, dejar=False):
        datos = self.t / (d.name + "_datos")
        env = dict(os.environ, PATH=f"{self.t / 'bin'}:{os.environ['PATH']}", VD_DATOS=str(datos), VD_SALUD=str(salud or comun.puerto_libre()), CADA="0.2", ESPERA="60")
        for k in ("GROQ_API_KEY", "OPENAI_API_KEY"):
            env.pop(k, None)
        r = subprocess.run(["sh", str(d / "instalar.sh"), *args], cwd="/", env=env, stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=50)
        if (datos / "pid").exists() and not dejar:
            pid = int((datos / "pid").read_text())
            (datos / "pid").unlink()
            os.killpg(pid, 15)
        return r

    def test_dos_servidores_con_el_mismo_sms(self):
        a, b = self.servidor("a"), self.servidor("b")
        r = self.correr(a, "--direccion", "203.0.113.7:7411,203.0.113.8:7411")
        self.assertEqual(r.returncode, 0, r.stderr)
        sms = r.stdout.strip().splitlines()[-1]
        self.assertEqual(r.stdout.count(sms), 2, "se muestra apenas existe, y otra vez al final")
        self.assertLess(r.stdout.index(sms), r.stdout.index("5 de 5"))
        self.assertTrue(sms.startswith("DICTADO1 203.0.113.7:7411,203.0.113.8:7411 "), r.stdout)
        self.assertIn("groq: falta la variable GROQ_API_KEY", r.stdout)
        self.assertEqual(((a / ".env").stat().st_mode & 0o777, (a / ".env").read_text()), (0o600, "GROQ_API_KEY=\nOPENAI_API_KEY=\n"))
        r = self.correr(b, "--sms", sms)
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertNotIn("DICTADO1", r.stdout)
        ta, tb = (json.loads((self.t / f"{n}_datos" / "telefonos.json").read_text())["telefonos"] for n in "ab")
        self.assertEqual((ta, len(ta)), (tb, 1))
        (a / ".env").write_text("GROQ_API_KEY=ya\nOPENAI_API_KEY=\n")
        r = self.correr(a)                                          # de nuevo: no cambia la clave ni el .env
        self.assertIn("Ya habia un telefono", r.stdout)
        self.assertIn("Estado: bien", r.stdout)
        tel = lambda n: json.loads((self.t / f"{n}_datos" / "telefonos.json").read_text())["telefonos"]
        self.assertEqual(tel("a"), ta)
        self.assertIn("ya", (a / ".env").read_text())
        r = self.correr(a, "--direccion", "203.0.113.7:7411,203.0.113.9:7411")   # paso de uno a dos servidores
        self.assertIn("DICTADO1 203.0.113.7:7411,203.0.113.9:7411 ", r.stdout)
        self.assertEqual(len(tel("a")), 2, "el telefono de antes sigue andando")
        for d, op in ((a, ("--nueva-clave", "--direccion", "203.0.113.7:7411,203.0.113.8:7411")), (b, None)):   # se filtro el SMS
            r = self.correr(d, *(op or ("--nueva-clave", "--sms", nuevo)))
            self.assertEqual(r.returncode, 0, r.stderr)
            nuevo = nuevo if op is None else r.stdout[r.stdout.index("DICTADO1"):].splitlines()[0]
        self.assertEqual((tel("a"), len(tel("a"))), (tel("b"), 1))
        self.assertNotEqual(tel("a"), ta)
        ta = tel("a")
        for mal in (("--sms", "DICTADO1 mal escrito"), ("--direccion", "203.0.113.7")):    # un error no deja al servidor sin telefonos
            self.assertNotEqual(self.correr(a, "--nueva-clave", *mal).returncode, 0)
            self.assertEqual(tel("a"), ta)
        p = comun.puerto_libre()
        self.correr(a, salud=p, dejar=True)
        antes = (self.t / "a_datos" / "llamadas").read_text()
        r = self.correr(a, "--estado", salud=p)
        self.assertEqual((r.returncode, r.stdout), (0, "Estado: bien\n  - openai: falta la variable OPENAI_API_KEY\n"), r.stderr)
        nuevas = (self.t / "a_datos" / "llamadas").read_text()[len(antes):]
        self.assertIn("exec", nuevas)
        self.assertNotRegex(nuevas, r"compose (up|build|run)\b", "mirar el estado no reinicia nada")
        self.assertIn("no contesta", self.correr(a, "--estado").stdout)

    def test_errores_que_se_entienden(self):
        d = self.servidor("c")
        for args, msj in ((("--sms", "DICTADO1 a:1 XX"), "no es el SMS completo"), (("--direccion", "http://x"), "IP:7411"),
                          (("--que",), "No conozco")):
            r = self.correr(d, *args)
            self.assertNotEqual(r.returncode, 0, args)
            self.assertIn(msj, r.stderr)


if __name__ == "__main__":
    unittest.main()
