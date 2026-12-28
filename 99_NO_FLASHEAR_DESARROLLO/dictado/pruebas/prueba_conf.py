"""El SMS de configuracion: lo arma el servidor (Python) y lo lee el telefono (C)."""
import ctypes
import random
import tempfile
import unittest
from pathlib import Path

import comun
from vd_servidor.__main__ import nueva_clave, sms_configuracion
from vd_servidor.config import leer_claves
from vd_servidor.cripto import claves_telefono

L = comun.biblioteca()


def leer(t: str):
    """(codigo, servidores, id, psk). 1 = bien, 2 = parece de configuracion pero esta mal, 0 = otro mensaje"""
    u = t.encode("utf-16-le")
    o = (ctypes.c_uint8 * 160)()
    c = L.t_conf((ctypes.c_uint16 * (len(u) // 2 + 1)).from_buffer_copy(u + b"\0\0"), len(u) // 2, o)
    if c != 1:
        return c, [], b"", b""
    b = bytes(o)
    h = [b[5 + 48 * i:53 + 48 * i].split(b"\0")[0].decode() for i in range(b[0])]
    return 1, [(h[i], int.from_bytes(b[1 + 2 * i:3 + 2 * i], "little")) for i in range(b[0])], b[101:109], b[109:141]


class Conf(unittest.TestCase):
    def test_ida_y_vuelta(self):
        for d, esperado in (("203.0.113.7:7411", [("203.0.113.7", 7411)]),
                            ("Dictado.Ejemplo.com:1,a:65535", [("Dictado.Ejemplo.com", 1), ("a", 65535)])):
            sec = random.randbytes(16)
            t = sms_configuracion(d, sec)
            for x in (t, "\n " + t + " \r\n", t.replace(" ", "  \n "), t.replace("DICTADO1", "dictado1")):
                self.assertEqual(leer(x), (1, esperado, *claves_telefono(sec)), x)
            clave = t.rsplit(" ", 1)[1]
            self.assertEqual(leer(t.replace(clave, clave.lower()))[0], 1)

    def test_un_caracter_cambiado_cortado_o_de_mas_se_rechaza(self):
        t = sms_configuracion("dictado.ejemplo.com:7411,203.0.113.7:7412", bytes(range(16)))
        for i in range(len("DICTADO1 "), len(t)):
            if t[i] != " ":
                self.assertEqual(leer(t[:i] + ("7" if t[i] != "7" else "6") + t[i + 1:])[0], 2, i)
                self.assertEqual(leer(t[:i] + t[i + 1:])[0], 2, i)
        for x in (t + "A", t + " x", t[:-1], t + t):
            self.assertEqual(leer(x)[0], 2, x)
        for x in ("", "DICTADO1", "DICTADO12 x", "hola DICTADO1 x", "Hola, llego 10 min tarde"):
            self.assertEqual(leer(x)[0], 0, x)

    def test_direcciones_malas(self):
        for d in ("", "a", "a:0", "a:65536", "a:1,b:2,c:3", "a b:1", "x" * 48 + ":1", "a:1,", "ñ:1", "http://a:1"):
            with self.assertRaises(ValueError, msg=d):
                sms_configuracion(d, bytes(16))
        self.assertLessEqual(len(sms_configuracion("x" * 47 + ":65535," + "y" * 47 + ":65535", bytes(16))), 160)

    def test_basura_al_azar(self):
        r = random.Random(5)
        t = sms_configuracion("dictado.ejemplo.com:7411", bytes(range(16)))
        for _ in range(20000):
            b = list(t)
            for _ in range(r.randrange(1, 6)):
                b[r.randrange(len(b))] = r.choice([chr(r.randrange(1, 0xD800)), ":", ",", " ", ".", "9", "A"])
            x = "".join(b)[:r.choice([len(b), r.randrange(len(b) + 1)])]
            if leer(x)[0] == 1:                       # solo si quedo equivalente (mayusculas o espacios)
                self.assertEqual(x.split()[1:], [t.split()[1], x.split()[2]])
                self.assertEqual(x.split()[2].upper(), t.split()[2])

    def test_ipv4(self):
        ip = (ctypes.c_uint8 * 4)()
        self.assertEqual((L.t_ipv4(b"203.0.113.7", ip), bytes(ip)), (1, bytes([203, 0, 113, 7])))
        for x in (b"", b"1.2.3", b"1.2.3.4.5", b"256.1.1.1", b"1.2.3.4a", b"a.b.c.d", b"1..2.3", b"0001.2.3.4", b"1.2.3."):
            self.assertEqual(L.t_ipv4(x, ip), 0, x)

    def test_el_servidor_reconoce_al_telefono(self):
        with tempfile.TemporaryDirectory() as d:
            f = Path(d) / "telefonos.json"
            _, _, i, k = leer(sms_configuracion("a:1", nueva_clave(f, "x")))
            self.assertEqual(leer_claves(f), {i: k})


if __name__ == "__main__":
    unittest.main()
