"""Basura contra las dos puntas."""
import asyncio
import os
import random
import shutil
import struct
import subprocess
import unittest

import comun
from comun import ID, PSK
from vd_servidor import sesion
from vd_servidor.cripto import MAGIA, Canal, claves_sesion
from vd_servidor.sesion import Almacen, Corte, Sesion


class Fuzz(unittest.TestCase):
    def test_cliente_con_servidor_malicioso(self):
        b = comun.carpeta() / "fuzz"
        for c in (["clang"], ["gcc"], comun.cc()):   # el que tenga las bibliotecas de AddressSanitizer
            if not shutil.which(c[0]):
                continue
            r = subprocess.run([*c, *comun.CFLAGS, "-g", *comun.FUENTES, str(comun.AQUI / "fuzz_cliente.c"), "-o", str(b),
                                "-fsanitize=address,undefined", "-fno-sanitize-recover=all"], capture_output=True, text=True)
            if r.returncode == 0:
                break
        self.assertEqual(r.returncode, 0, r.stderr[-2000:])
        semilla = int(os.environ.get("SEMILLA", "0"))
        ps = [subprocess.Popen([str(b), os.environ.get("CASOS", "6000"), str(semilla + i)], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True) for i in range(3)]
        for p in ps:
            out, err = p.communicate()
            self.assertEqual(p.returncode, 0, out + err[-3000:])

    def test_servidor_con_basura(self):
        r = random.Random(5)
        alm = Almacen(max_audio=20000)
        for i in range(3000):
            s = Sesion({ID: PSK}, alm)
            b = r.randbytes(r.randrange(200))
            if i % 2:
                b = MAGIA + b
            try:
                s.recibir(b)
            except Corte:
                pass

    def test_servidor_con_mensajes_al_azar_bien_cifrados(self):
        r = random.Random(9)
        alm = Almacen(max_audio=20000)
        ids = [r.randbytes(16) for _ in range(6)]
        pedidos = cortes = 0
        for _ in range(1500):
            s = Sesion({ID: PSK}, alm)
            nc = r.randbytes(16)
            out = s.recibir(MAGIA + ID + nc)
            kc, ks = claves_sesion(PSK, ID, nc, out[4:20])
            tx, rx = Canal(kc), Canal(ks)
            pend = out[20:]
            try:
                for _ in range(r.randrange(1, 25)):
                    t = r.choice([1, 1, 2, 2, 2, 3, 3, 3, 4, 5, 6, 7, 200])
                    d = s.dic
                    n = len(d.datos) if d else 0
                    if t == 1:
                        m = bytes([1]) + r.choice(ids) + bytes([r.choice([1, 2, 3, 4, 16, 99]), r.randrange(3)]) + r.choice([b"es", b"\xff\x00"])
                    elif t == 2:
                        m = struct.pack("<BI", 2, r.choice([n] * 12 + [max(0, n - 5), 0, n + 1, 2 ** 32 - 1])) + r.randbytes(r.randrange(1, 1300))
                    elif t == 3:
                        import zlib
                        m = struct.pack("<BIII", 3, r.choice([n] * 9 + [n + 1]), r.choice([zlib.crc32(d.datos) if d else 0] * 4 + [7]), r.randrange(2 ** 32))
                    else:
                        m = bytes([t]) + r.randbytes(r.randrange(30))
                    if r.random() < 0.03:
                        m = m[:r.randrange(1, len(m) + 1)]
                    pend += s.recibir(tx.cifrar(m))
                    if s.pedido:
                        pedidos += 1
                        d, s.pedido = s.pedido, None
                        d.estado, d.texto = r.choice([(sesion.HECHO, "x" * r.choice([0, 1, 640, 641, 1600, 1700])), (sesion.SIN_VOZ, ""), (sesion.COMPLETO, "")])
                        pend += s.resultado(d) if d.estado == sesion.HECHO else s.fallo(d)
            except Corte:
                cortes += 1
            while pend:                       # todo lo que contesto esta bien cifrado y entero
                n = struct.unpack_from("<H", pend)[0]
                self.assertTrue(rx.descifrar(pend[:2], pend[2:2 + n]))
                pend = pend[2 + n:]
            for d in alm.d.values():
                self.assertLessEqual(len(d.datos), alm.max_audio)
        self.assertGreater(pedidos, 50)
        self.assertGreater(cortes, 50)

    def test_memoria_del_servidor_acotada(self):
        t = [0.0]
        a = Almacen(vida=100, max_audio=1000, max_total=5000, reloj=lambda: t[0])
        for i in range(50):
            t[0] += 1
            a.abrir(ID, i.to_bytes(16, "big"), 4, "es").datos += bytes(1000)
            a.purgar()
            self.assertLessEqual(a.total(), 5000)
        t[0] += 101
        a.purgar()
        self.assertEqual(len(a.d), 0)


class RepeticionYManipulacion(unittest.TestCase):
    def test_repetir_o_reordenar_registros_corta(self):
        def nueva():
            s = Sesion({ID: PSK}, Almacen())
            nc = os.urandom(16)
            out = s.recibir(MAGIA + ID + nc)
            return s, Canal(claves_sesion(PSK, ID, nc, out[4:20])[0])
        ini = bytes([1]) + bytes(16) + bytes([4, 0]) + b"es"
        s, tx = nueva()
        a = tx.cifrar(ini)
        s.recibir(a)
        with self.assertRaises(Corte):
            s.recibir(a)
        s, tx = nueva()
        a, b = tx.cifrar(ini), tx.cifrar(bytes([6]))
        with self.assertRaises(Corte):
            s.recibir(b + a)
        s, tx = nueva()                       # una sesion grabada no sirve en otra
        with self.assertRaises(Corte):
            s.recibir(a)


if __name__ == "__main__":
    unittest.main()
