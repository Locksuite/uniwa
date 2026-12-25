"""Vectores oficiales y comparacion cruzada con bibliotecas independientes."""
import ctypes
import os
import random
import unittest
import zlib

import nacl.bindings as nb
import numpy as np
from cryptography.hazmat.primitives.ciphers.aead import ChaCha20Poly1305
from cryptography.hazmat.primitives.poly1305 import Poly1305

import comun
from vd_servidor import audio, cripto

L = comun.biblioteca()
K = bytes(range(32))
h = bytes.fromhex


def poly(k, m):
    o = ctypes.create_string_buffer(16)
    L.vd_poly1305_mac(k, m, len(m), o)
    return o.raw


def hch(k, e):
    o = ctypes.create_string_buffer(32)
    L.vd_hchacha20(k, e, o)
    return o.raw


def cifrar(k, n, aad, m):
    b, t = ctypes.create_string_buffer(m, len(m)) if m else ctypes.create_string_buffer(1), ctypes.create_string_buffer(16)
    L.vd_aead_cifrar(k, n, aad, len(aad), b, len(m), t)
    return b.raw[:len(m)] + t.raw


def descifrar(k, n, aad, ct):
    m, t = ct[:-16], ct[-16:]
    b = ctypes.create_string_buffer(m, len(m)) if m else ctypes.create_string_buffer(1)
    L.vd_aead_descifrar.restype = ctypes.c_uint8
    ok = L.vd_aead_descifrar(k, n, aad, len(aad), b, len(m), t)
    return b.raw[:len(m)] if ok else None


class Vectores(unittest.TestCase):
    def test_bloque_rfc8439_2_3_2(self):
        o = ctypes.create_string_buffer(64)
        L.vd_chacha20_bloque(K, 1, h("000000090000004a00000000"), o)
        self.assertEqual(o.raw.hex(), "10f1e7e4d13b5915500fdd1fa32071c4c7d1f4c733c068030422aa9ac3d46c4e"
                                      "d2826446079faa0914c2d705d98b02a2b5129cd1de164eb9cbd083e8a2503c4e")

    def test_cifrado_rfc8439_2_4_2(self):
        m = b"Ladies and Gentlemen of the class of '99: If I could offer you only one tip for the future, sunscreen would be it."
        b = ctypes.create_string_buffer(m, len(m))
        L.vd_chacha20_xor(K, 1, h("000000000000004a00000000"), b, len(m))
        self.assertEqual(b.raw.hex(),
                         "6e2e359a2568f98041ba0728dd0d6981e97e7aec1d4360c20a27afccfd9fae0bf91b65c5524733ab8f593dabcd62b357"
                         "1639d624e65152ab8f530c359f0861d807ca0dbf500d6a6156a38e088a22b65e52bc514d16ccf806818ce91ab7793736"
                         "5af90bbf74a35be6b40b8eedf2785e42874d")

    def test_poly1305_rfc8439_2_5_2(self):
        k = h("85d6be7857556d337f4452fe42d506a80103808afb0db2fd4abff6af4149f51b")
        self.assertEqual(poly(k, b"Cryptographic Forum Research Group").hex(), "a8061dc1305136c6c22b8baf0c0127a9")

    def test_poly1305_bordes_rfc8439_a_3(self):
        f = "ff" * 16
        z = "00" * 16
        casos = [("02" + "00" * 15 + z, f, "03" + "00" * 15),
                 ("02" + "00" * 15 + f, "02" + "00" * 15, "03" + "00" * 15),
                 ("01" + "00" * 15 + z, f + "f0" + "ff" * 15 + "11" + "00" * 15, "05" + "00" * 15),
                 ("01" + "00" * 15 + z, f + "fb" + "fe" * 15 + "01" * 16, z),
                 ("02" + "00" * 15 + z, "fd" + "ff" * 15, "fa" + "ff" * 15),
                 (z + z, "00" * 64, z)]
        for k, m, t in casos:
            self.assertEqual(poly(h(k), h(m)).hex(), t)

    def test_aead_rfc8439_2_8_2(self):
        m = b"Ladies and Gentlemen of the class of '99: If I could offer you only one tip for the future, sunscreen would be it."
        k, n, aad = bytes(range(0x80, 0xA0)), h("070000004041424344454647"), h("50515253c0c1c2c3c4c5c6c7")
        c = cifrar(k, n, aad, m)
        self.assertEqual(c.hex(),
                         "d31a8d34648e60db7b86afbc53ef7ec2a4aded51296e08fea9e2b5a736ee62d63dbea45e8ca9671282fafb69da92728b"
                         "1a71de0a9e060b2905d6a5b67ecd3b3692ddbd7f2d778b8c9803aee328091b58fab324e4fad675945585808b4831d7bc"
                         "3ff4def08e4b7a9de576d26586cec64b61161ae10b594f09e26a7e902ecbd0600691")
        self.assertEqual(descifrar(k, n, aad, c), m)

    def test_hchacha20_draft_2_2_1(self):
        e, s = h("000000090000004a0000000031415927"), "82413b4227b27bfed30e42508a877d73a0f9e4d58a74a853c12ec41326d3ecdc"
        self.assertEqual(hch(K, e).hex(), s)
        self.assertEqual(cripto.hchacha20(K, e).hex(), s)

    def test_xchacha_draft_a_3(self):
        m = b"Ladies and Gentlemen of the class of '99: If I could offer you only one tip for the future, sunscreen would be it."
        k, n, aad = bytes(range(0x80, 0xA0)), bytes(range(0x40, 0x58)), h("50515253c0c1c2c3c4c5c6c7")
        c = cifrar(hch(k, n[:16]), b"\0" * 4 + n[16:], aad, m)
        self.assertEqual(c[-16:].hex(), "c0875924c1c7987947deafd8780acf49")
        self.assertEqual(c, nb.crypto_aead_xchacha20poly1305_ietf_encrypt(m, aad, n, k))


class Cruzadas(unittest.TestCase):
    def test_contra_cryptography_y_pynacl(self):
        r = random.Random(7)
        for i in range(600):
            k, n = r.randbytes(32), r.randbytes(12)
            m, aad = r.randbytes(i if i < 300 else r.randrange(1500)), r.randbytes(r.randrange(40))
            c = cifrar(k, n, aad, m)
            self.assertEqual(c, ChaCha20Poly1305(k).encrypt(n, m, aad))
            self.assertEqual(descifrar(k, n, aad, c), m)
            self.assertEqual(poly(k, m), Poly1305.generate_tag(k, m))
            e = r.randbytes(16)
            self.assertEqual(hch(k, e), cripto.hchacha20(k, e))
            self.assertEqual(hch(k, e), nb.crypto_core_hchacha20(e, k) if hasattr(nb, "crypto_core_hchacha20") else hch(k, e))
            x = r.randbytes(24)
            self.assertEqual(cifrar(hch(k, x[:16]), b"\0" * 4 + x[16:], aad, m),
                             nb.crypto_aead_xchacha20poly1305_ietf_encrypt(m, aad, x, k))

    def test_cualquier_bit_cambiado_se_rechaza(self):
        k, n, aad, m = os.urandom(32), os.urandom(12), b"\x20\x00", b"hola mundo"
        c = cifrar(k, n, aad, m)
        for i in range(len(c) * 8):
            d = bytearray(c); d[i // 8] ^= 1 << (i % 8)
            self.assertIsNone(descifrar(k, n, aad, bytes(d)))
        self.assertIsNone(descifrar(k, n, b"\x21\x00", c))


class Adpcm(unittest.TestCase):
    def test_c_y_python_decodifican_igual(self):
        r = np.random.default_rng(3)
        for x in (comun.voz_falsa(2), r.integers(-32768, 32768, 20001).astype(np.int16),
                  np.tile(np.array([32767, -32768], np.int16), 5000), np.zeros(999, np.int16), np.array([5], np.int16)):
            n = len(x)
            cod = ctypes.create_string_buffer(n // 2 + 2)
            k = L.t_adpcm_cod(x.ctypes.data_as(ctypes.c_void_p), n, cod)
            self.assertEqual(k, (n + 1) // 2)
            y = np.zeros(n, np.int16)
            L.t_adpcm_dec(cod, n, y.ctypes.data_as(ctypes.c_void_p))
            np.testing.assert_array_equal(y, audio.adpcm_a_pcm(cod.raw[:k], n))

    def test_calidad(self):
        x = comun.voz_falsa(3)
        cod = ctypes.create_string_buffer(len(x))
        k = L.t_adpcm_cod(x.ctypes.data_as(ctypes.c_void_p), len(x), cod)
        y = audio.adpcm_a_pcm(cod.raw[:k], len(x)).astype(float)
        snr = 10 * np.log10((x.astype(float) ** 2).mean() / ((x - y) ** 2).mean())
        self.assertGreater(snr, 18)


if __name__ == "__main__":
    unittest.main()
