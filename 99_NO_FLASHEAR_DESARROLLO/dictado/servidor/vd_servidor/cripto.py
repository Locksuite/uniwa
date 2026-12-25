"""Claves y registros cifrados de VD1. ChaCha20-Poly1305 lo pone la biblioteca `cryptography`;
HChaCha20 (que esa biblioteca no expone) esta escrito aca y se prueba con el vector del draft."""
import struct

from cryptography.exceptions import InvalidTag
from cryptography.hazmat.primitives.ciphers.aead import ChaCha20Poly1305

CLARO_MAX = 1400
REG_MAX = 2 + CLARO_MAX + 16
MAGIA = b"VD1\x01"
_M = 0xFFFFFFFF


def hchacha20(clave: bytes, entrada: bytes) -> bytes:
    x = list(struct.unpack("<4I", b"expand 32-byte k") + struct.unpack("<8I", clave) + struct.unpack("<4I", entrada))

    def qr(a, b, c, d):
        x[a] = (x[a] + x[b]) & _M; v = x[d] ^ x[a]; x[d] = ((v << 16) | (v >> 16)) & _M
        x[c] = (x[c] + x[d]) & _M; v = x[b] ^ x[c]; x[b] = ((v << 12) | (v >> 20)) & _M
        x[a] = (x[a] + x[b]) & _M; v = x[d] ^ x[a]; x[d] = ((v << 8) | (v >> 24)) & _M
        x[c] = (x[c] + x[d]) & _M; v = x[b] ^ x[c]; x[b] = ((v << 7) | (v >> 25)) & _M

    for _ in range(10):
        qr(0, 4, 8, 12); qr(1, 5, 9, 13); qr(2, 6, 10, 14); qr(3, 7, 11, 15)
        qr(0, 5, 10, 15); qr(1, 6, 11, 12); qr(2, 7, 8, 13); qr(3, 4, 9, 14)
    return struct.pack("<8I", *x[0:4], *x[12:16])


def claves_sesion(psk: bytes, device_id: bytes, nonce_c: bytes, nonce_s: bytes) -> tuple[bytes, bytes]:
    """(telefono->servidor, servidor->telefono)"""
    k = hchacha20(psk, MAGIA + b"\0" * 4 + device_id)
    k = hchacha20(k, nonce_c)
    k = hchacha20(k, nonce_s)
    return hchacha20(k, b"c2s".ljust(16, b"\0")), hchacha20(k, b"s2c".ljust(16, b"\0"))


def claves_telefono(secreto: bytes) -> tuple[bytes, bytes]:
    """(id de 8 bytes, psk de 32) a partir de los 16 bytes que viajan en el SMS de configuracion.
    Es lo mismo que vd_conf_claves() del telefono."""
    if len(secreto) != 16:
        raise ValueError("el secreto son 16 bytes")
    return hchacha20(secreto * 2, b"VD1\0id".ljust(16, b"\0"))[:8], hchacha20(secreto * 2, b"VD1\0k".ljust(16, b"\0"))


class RegistroInvalido(Exception):
    pass


class Canal:
    """Un sentido del canal cifrado: contador implicito, sin repeticion ni reordenamiento posibles."""

    def __init__(self, clave: bytes):
        self._a = ChaCha20Poly1305(clave)
        self._n = 0

    def _nonce(self) -> bytes:
        n = struct.pack("<IQ", 0, self._n)
        self._n += 1
        return n

    def cifrar(self, claro: bytes) -> bytes:
        if not 0 < len(claro) <= CLARO_MAX:
            raise ValueError("registro fuera de tamaño")
        largo = struct.pack("<H", len(claro) + 16)
        return largo + self._a.encrypt(self._nonce(), claro, largo)

    def descifrar(self, largo: bytes, ct: bytes) -> bytes:
        try:
            return self._a.decrypt(self._nonce(), ct, largo)
        except InvalidTag as e:
            raise RegistroInvalido("sello incorrecto") from e
