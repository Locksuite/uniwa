"""Protocolo VD1 del lado del servidor, sin red: entran bytes, salen bytes. Asi se prueba igual por TCP,
con basura al azar y contra el cliente corriendo dentro de un emulador ARM."""
import os
import struct
import time
import zlib
from dataclasses import dataclass, field

from . import audio
from .cripto import CLARO_MAX, MAGIA, REG_MAX, Canal, RegistroInvalido, claves_sesion

M_START, M_AUDIO, M_FIN, M_CANCEL, M_GOT, M_PING = range(1, 7)
M_READY, M_START_OK, M_ACK, M_ESTADO, M_RESULT, M_ERROR, M_PONG = range(0x81, 0x88)
E_SIN_VOZ, E_MOTORES, E_PROTOCOLO, E_CRC = 1, 2, 3, 4
TEXTO_MAX = 1600            # letras UTF-16 en total, igual que VD_TEXTO_MAX del telefono
PARTE_MAX = 640

RECIBIENDO, COMPLETO, HECHO, SIN_VOZ = "recibiendo", "completo", "hecho", "sin_voz"


class Corte(Exception):
    """Cerrar la conexion. `culpa`: el otro extremo no hablo bien el protocolo (cuenta para el limite por IP)."""

    def __init__(self, motivo: str, culpa: bool = True):
        super().__init__(motivo)
        self.culpa = culpa


@dataclass
class Dictado:
    """Un dictado sobrevive a las conexiones: el telefono puede cortarse y volver a preguntar por el."""
    device: bytes
    id: bytes
    codec: int
    idioma: str
    estado: str = RECIBIENDO
    datos: bytearray = field(default_factory=bytearray)
    muestras: int = 0
    texto: str = ""
    motor: str = ""
    forzar: bool = False           # el usuario pidio reintentar tras "no se escucho nada"
    visto: float = 0.0
    tarea: object = None           # la transcripcion en curso (la maneja servidor.py)


class Almacen:
    """Dictados en memoria, nunca en disco. Vencen solos y tienen tope total de RAM."""

    def __init__(self, vida: float = 900.0, max_audio: int = 6 << 20, max_total: int = 256 << 20, reloj=time.monotonic):
        self.vida, self.max_audio, self.max_total, self.reloj = vida, max_audio, max_total, reloj
        self.d: dict[tuple[bytes, bytes], Dictado] = {}

    def total(self) -> int:
        return sum(len(x.datos) for x in self.d.values())

    def purgar(self) -> None:
        t = self.reloj()
        for k in [k for k, x in self.d.items() if t - x.visto > self.vida and x.tarea is None]:
            del self.d[k]
        if self.total() > self.max_total:
            for k, x in sorted(self.d.items(), key=lambda kv: kv[1].visto):
                if x.tarea is None:
                    del self.d[k]
                if self.total() <= self.max_total:
                    break

    def abrir(self, device: bytes, id_: bytes, codec: int, idioma: str) -> Dictado:
        k = (device, id_)
        x = self.d.get(k)
        if x is None or x.codec != codec:
            x = self.d[k] = Dictado(device, id_, codec, idioma)
        x.visto = self.reloj()
        return x

    def borrar(self, x: Dictado) -> None:
        if self.d.get((x.device, x.id)) is x:
            del self.d[(x.device, x.id)]


class Sesion:
    """Una conexion. `recibir` devuelve lo que hay que mandar; si queda `pedido`, el que la usa tiene que
    transcribirlo y avisar con `resultado` o `fallo`."""

    ACK_CADA = 4096

    def __init__(self, claves: dict[bytes, bytes], almacen: Almacen, reloj_unix=time.time):
        self.claves, self.almacen, self._unix = claves, almacen, reloj_unix
        self.buf = bytearray()
        self.device: bytes | None = None
        self.autenticada = False
        self.tx: Canal | None = None
        self.rx: Canal | None = None
        self.dic: Dictado | None = None
        self.pedido: Dictado | None = None
        self.ack = 0

    # ------------------------------------------------------------ entrada
    def recibir(self, b: bytes) -> bytes:
        self.buf += b
        out = bytearray()
        if self.device is None:
            if len(self.buf) >= 4 and self.buf[:4] != MAGIA:
                raise Corte("no es VD1")
            if len(self.buf) < 28:
                return b""
            self.device = bytes(self.buf[4:12])
            nc = bytes(self.buf[12:28])
            del self.buf[:28]
            ns = os.urandom(16)
            # Telefono desconocido: seguir con una clave al azar. Desde afuera se ve igual que una clave mala.
            psk = self.claves.get(self.device) or os.urandom(32)
            kc, ks = claves_sesion(psk, self.device, nc, ns)
            self.rx, self.tx = Canal(kc), Canal(ks)
            out += MAGIA + ns
            out += self.tx.cifrar(struct.pack("<BBII", M_READY, 1, int(self._unix()) & 0xFFFFFFFF, self.almacen.max_audio))
        while len(self.buf) >= 2:
            n = struct.unpack_from("<H", self.buf)[0]
            if not 17 <= n <= REG_MAX - 2:
                raise Corte("largo de registro invalido")
            if len(self.buf) < 2 + n:
                break
            largo, ct = bytes(self.buf[:2]), bytes(self.buf[2:2 + n])
            del self.buf[:2 + n]
            try:
                m = self.rx.descifrar(largo, ct)
            except RegistroInvalido as e:
                raise Corte("clave o registro invalido") from e
            self.autenticada = True
            out += self._mensaje(m)
        d = self.dic
        if d and d.estado == RECIBIENDO and len(d.datos) != self.ack:
            self.ack = len(d.datos)
            out += self.tx.cifrar(struct.pack("<BI", M_ACK, self.ack))
        return bytes(out)

    def _mensaje(self, m: bytes) -> bytes:
        t = m[0]
        if t == M_START:
            if len(m) < 21:
                raise Corte("START corto")
            codec, forzar = m[17], m[18]
            if codec not in audio.CODECS:
                return self._error(E_PROTOCOLO, False)
            idioma = m[19:21].decode("ascii", "replace")
            if not (idioma.isascii() and idioma.isalpha()):
                idioma = "es"
            self.almacen.purgar()
            d = self.dic = self.almacen.abrir(self.device, m[1:17], codec, idioma.lower())
            if forzar and d.estado == SIN_VOZ:
                d.estado, d.forzar = COMPLETO, True
            self.ack = len(d.datos)
            out = self.tx.cifrar(struct.pack("<BIB", M_START_OK, len(d.datos), 0 if d.estado == RECIBIENDO else 1))
            return out
        if t == M_PING:
            return self.tx.cifrar(bytes([M_PONG]))
        d = self.dic
        if d is None:
            raise Corte("mensaje sin START")
        d.visto = self.almacen.reloj()
        if t == M_AUDIO:
            if len(m) < 6:
                raise Corte("AUDIO corto")
            pos = struct.unpack_from("<I", m, 1)[0]
            if d.estado != RECIBIENDO:
                return b""                      # repetido de una conexion anterior
            tengo = len(d.datos)
            if pos > tengo:
                raise Corte("hueco en el audio")
            nuevo = m[5 + (tengo - pos):]       # lo que ya tenia se ignora
            if tengo + len(nuevo) > self.almacen.max_audio:
                self.almacen.borrar(d)
                self.dic = None
                return self._error(E_PROTOCOLO, False)
            d.datos += nuevo
            return b""
        if t == M_FIN:
            if len(m) < 13:
                raise Corte("FIN corto")
            total, crc, muestras = struct.unpack_from("<III", m, 1)
            if d.estado == RECIBIENDO:
                if total != len(d.datos):
                    raise Corte("FIN con largo distinto")
                if zlib.crc32(d.datos) != crc:
                    d.datos.clear()             # no deberia pasar nunca: que lo mande de nuevo entero
                    self.ack = 0
                    return self._error(E_CRC, True)
                d.muestras = muestras
                d.estado = COMPLETO
            return self._segun_estado(d)
        if t == M_CANCEL:
            d.estado = RECIBIENDO
            d.datos.clear()
            self.almacen.borrar(d)
            self.dic = None
            return b""
        if t == M_GOT:
            self.almacen.borrar(d)
            self.dic = None
            return b""
        return b""                              # version futura: ignorar

    def _segun_estado(self, d: Dictado) -> bytes:
        if d.estado == HECHO:
            return self.resultado(d)
        if d.estado == SIN_VOZ:
            return self._error(E_SIN_VOZ, False)
        self.pedido = d
        return self.tx.cifrar(bytes([M_ESTADO, 1]))

    # ------------------------------------------------------------ salida
    def latido(self) -> bytes:
        return self.tx.cifrar(bytes([M_ESTADO, 1]))

    def resultado(self, d: Dictado) -> bytes:
        u = d.texto.encode("utf-16-le")[:TEXTO_MAX * 2]
        if len(u) >= 2 and 0xD8 <= u[-1] <= 0xDB:       # no dejar medio caracter al final
            u = u[:-2]
        trozos = [u[i:i + PARTE_MAX * 2] for i in range(0, len(u), PARTE_MAX * 2)] or [b""]
        return b"".join(self.tx.cifrar(struct.pack("<BBBH", M_RESULT, i, len(trozos), len(t) // 2) + t)
                        for i, t in enumerate(trozos))

    def fallo(self, d: Dictado) -> bytes:
        return self._error(E_SIN_VOZ, False) if d.estado == SIN_VOZ else self._error(E_MOTORES, True)

    def _error(self, cod: int, reintentable: bool) -> bytes:
        return self.tx.cifrar(bytes([M_ERROR, cod, 1 if reintentable else 0]))
