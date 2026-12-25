"""Mensajes V3 contra la lista de SMS REAL del telefono, dentro de un emulador ARM.

Arma la bandeja con las funciones originales del V05 (crear lista, insertar), corre nuestras acciones compiladas para
el chip (marcar leida una conversacion, marcar todo, borrar una conversacion, borrar un mensaje) y despues recorre la
memoria por su cuenta: enlaces de ida y vuelta, contadores, lugares libres, estado de cada SMS y pedidos al modem.
Es la prueba de que no rompemos la lista de Stock. Simulado: la memoria NV y la tarea que guarda los cambios.

Uso: python3 lista_real.py STOCK_V05.pac EXEC_USER_IMAGE.bin sms_v2.elf [semilla] [mensajes]"""
import random
import struct
import sys
from pathlib import Path

from firmware_e2e import Telefono, del_pac, ram_inicial, simbolos
from emu import Emu

# Ninguna accion puede pasar de esto de una vez (unos 20 a 40 ms del procesador del telefono)
TOPE_INSTRUCCIONES = 20_000_000
Emu.run.__defaults__ = (None, 4000, TOPE_INSTRUCCIONES)

ORD, POOL = 0x81ACE798, 0x81ACE93C
LEIDO, NO_LEIDO = 2, 1                      # MMISMS_MT_HAVE_READ, MMISMS_MT_NOT_READ


class Bandeja:
    def __init__(self, kernel, user, elf, semilla, n):
        self.r, self.sim = random.Random(semilla), simbolos(elf)
        t = self.t = Telefono(kernel, user, self.sim, ram_inicial(kernel), alinear=False)
        e = self.e = t.e
        e.uc.mem_map(0x84000000, 0x2000000); e.heap = 0x84000000     # punteros 0x8xxxxxxx, como en el telefono
        self.pedidos, self.cola, self.pico = [], 0, 0
        self.numeros = 5 if n > 200 else 12                           # conversaciones largas: el trabajo va por tandas
        e.hook(0x885E9040, lambda e: e.ret(0))                       # icono de la barra
        e.hook(0x885E7DCE, lambda e: e.ret(1))                       # "los SMS ya se cargaron"
        e.hook(0x8809DFB4, self._estado)
        e.hook(0x8809DF94, lambda e: (e.uc.mem_write(e.r(2), struct.pack("<H", 1500)), e.ret(1)))
        t.llamar(self.sim["sms_v2_cold_boot_init"] | 1)
        assert t.llamar(0x88B3C52F, 1600) == 1, "no se creo la lista"
        e.uc.mem_write(ORD + 0xC, struct.pack("<H", 1600))           # tope que pone el arranque
        self.libres0 = self.libres()
        self.modelo, self.parte = {}, {}                              # registro -> [numero, leido, sim, mensaje]
        self.recs = list(range(1500)); self.r.shuffle(self.recs)
        for k in range(n):
            self.entra(k)
        self.revisar("recien creada")

    def _estado(self, e):
        self.pedidos.append((e.r(0), e.r(1), e.r(2) & 0xFFFF, e.r(3)))
        self.cola += 1; self.pico = max(self.pico, self.cola); e.ret(0)

    def entra(self, k):
        r, e = self.r, self.e
        num = f"11555500{r.randrange(self.numeros):02d}"
        partes = 1 if r.random() < .85 else r.randrange(2, 4)
        leido, sim, orden = r.random() < .5, r.randrange(2), list(range(partes))
        r.shuffle(orden)                                             # las partes pueden llegar en cualquier orden
        recs = [self.recs.pop() for _ in range(partes)]
        for p in orden:
            flag = 1 | (LEIDO if leido else NO_LEIDO) << 3 | sim << 12 | ((1 << 7) if partes > 1 else 0)
            bcd = bytes(int(num[i + 1] + num[i], 16) for i in range(0, 10, 2))
            txt = f"hola {k}".encode("utf-16-le")[:28]
            nodo = struct.pack("<HBBIHHI", k + 1, partes, p + 1, 1482000000 + 60 * k, recs[p], 0, flag)
            nodo += (bytes([5, 0x81]) + bcd).ljust(42, b"\0") + bytes([len(txt) // 2, 0]) + txt.ljust(28, b"\0")
            nodo = nodo.ljust(0x74, b"\0")
            a = e.alloc(0x74); e.uc.mem_write(a, nodo)
            self.t.llamar(0x88B3C92D, a)
            self.modelo[recs[p]] = [num, leido, sim, k]; self.parte[recs[p]] = p
            tp = bytes([0x44 if partes > 1 else 0x04, 10, 0x81]) + bcd + b"\0\0" + b"\x11" * 7 + bytes([4]) + bytes.fromhex("e8329b0d")
            self.t.nv[0xC380 + recs[p]] = (b"\0" * 0x12 + tp).ljust(0xE8, b"\0")

    # --- mirar la memoria sin usar nada nuestro
    def libres(self):
        n, a = 0, self.e.u32(POOL + 8)
        while a:
            n += 1; a = self.e.u32(a); assert n < 5000
        return n

    def lista(self, cabeza):
        out, a, ant = [], self.e.u32(cabeza), 0
        while a:
            d = self.e.rd(a, 0x74)
            sig, prev, larga = struct.unpack_from("<I", d, 0x60)[0], struct.unpack_from("<I", d, 0x64)[0], struct.unpack_from("<I", d, 0x70)[0]
            assert prev == ant, f"enlace hacia atras roto en {a:#x}"
            partes, b = [], a
            while b:
                x = self.e.rd(b, 0x74)
                partes.append((struct.unpack_from("<H", x, 8)[0], struct.unpack_from("<I", x, 0xC)[0], x[3]))
                b = struct.unpack_from("<I", x, 0x70)[0]; assert len(partes) < 7
            assert [p[2] for p in partes] == sorted(p[2] for p in partes), "partes desordenadas"
            out.append(partes); ant, a = a, sig
            assert len(out) < 3000, "la lista da vueltas"
        return out

    def revisar(self, cuando):
        e, visto = self.e, {}
        for nombre, cab, leido in (("sin leer", 0xC8, False), ("leidos", 0xCC, True)):
            for m in self.lista(ORD + cab):
                assert len({p[1] >> 3 & 15 for p in m}) == 1, f"{cuando}: partes con estados distintos"
                for rec, flag, _ in m:
                    assert rec not in visto, f"{cuando}: el SMS {rec} esta dos veces"
                    assert (flag >> 3 & 15 == LEIDO) == leido, f"{cuando}: el SMS {rec} esta en la lista de {nombre}"
                    visto[rec] = leido
        assert not self.lista(ORD + 0xC4)                            # recien llegados que Stock todavia no mostro
        assert visto == {k: v[1] for k, v in self.modelo.items()}, f"{cuando}: la lista no es la esperada"
        assert self.libres() == self.libres0 - len(visto), f"{cuando}: se pierden lugares ({self.libres()} de {self.libres0} con {len(visto)})"
        sin = {self.modelo[r][3] for r, l in visto.items() if not l}
        con = {self.modelo[r][3] for r, l in visto.items() if l}
        c = [struct.unpack("<H", e.rd(ORD + o, 2))[0] for o in (0x28, 0x36)]
        assert c == [len(sin)] * 2, f"{cuando}: el contador de sin leer dice {c} y hay {len(sin)}"
        assert not self.t.mal, self.t.mal[:3]

    def terminar(self):
        """La tarea de la pantalla sigue por tandas; entre una y otra llegan las confirmaciones."""
        for _ in range(400):
            while self.cola:
                self.cola -= 1; self.t.llamar(self.sim["sms_v2_on_status_cnf"] | 1)
            if not self.t.llamar(self.sim["sms_v2_job_step"] | 1) & 0xFF:
                break
        self.t.llamar(self.sim["sms_v2_job_end"] | 1)
        while self.cola:
            self.cola -= 1; self.t.llamar(self.sim["sms_v2_on_status_cnf"] | 1)

    def clave(self, num):
        a = self.e.alloc(32); k = self.e.alloc(32)
        self.e.uc.mem_write(a, num.encode() + b"\0")
        self.t.llamar(self.sim["sms_v2_normalize_number"] | 1, a, k, 32)
        return k

    def un_mensaje(self):
        """Borrar un mensaje: se pide por su primera parte y se van todas."""
        mensajes = {}
        for k, v in self.modelo.items():
            mensajes.setdefault(v[3], []).append(k)
        recs = self.r.choice(list(mensajes.values()))
        self.pedidos = []
        self.t.llamar(self.sim["sms_v2_delete_message"] | 1, min(recs, key=lambda k: self.parte[k]), 1, self.modelo[recs[0]][2])
        self.terminar()
        assert sorted(p[2] for p in self.pedidos) == sorted(recs), "borro otra cosa"
        for k in recs:
            del self.modelo[k]; self.recs.append(k); self.t.nv.pop(0xC380 + k)

    def accion(self, fn, num, borrar):
        antes, self.pedidos = {k: list(v) for k, v in self.modelo.items()}, []
        self.t.llamar(self.sim["sms_v2_rebuild_threads"] | 1)
        self.t.llamar(self.sim[fn] | 1, self.clave(num) if num else 0)
        self.terminar()
        tocados = {k for k, v in antes.items() if (not num or v[0] == num) and (borrar or not v[1])}
        assert {p[2] for p in self.pedidos} == tocados, f"{fn}: pidio cambiar {len(self.pedidos)} en vez de {len(tocados)}"
        assert len(self.pedidos) == len(tocados) and all(p[0] == self.modelo[p[2]][2] and p[1] == 1 for p in self.pedidos), "SIM o memoria equivocada"
        for k in tocados:
            if borrar:
                del self.modelo[k]; self.recs.append(k); self.t.nv.pop(0xC380 + k)
            else:
                self.modelo[k][1] = True
        self.revisar(fn)
        return len(tocados)


def main():
    pac, user, elf = (Path(x) for x in sys.argv[1:4])
    semilla, n = (int(x) for x in (sys.argv[4:] + ["1", "400"][len(sys.argv) - 4:]))
    b = Bandeja(del_pac(pac, "EXEC_KERNEL_IMAGE.bin"), user.read_bytes(), elf.read_bytes(), semilla, n)
    print(f"  {len(b.modelo)} SMS en la lista real")
    for vuelta in range(6):
        nums = sorted({v[0] for v in b.modelo.values()})
        if len(nums) < 3:
            break
        x, y = b.r.sample(nums, 2)
        print(f"  leida {x}: {b.accion('sms_v2_read_all', x, False)};", end=" ")
        print(f"borrada {y}: {b.accion('sms_v2_delete_thread', y, True)}; cola maxima {b.pico}")
        for k in range(20):
            b.entra(10000 + 100 * vuelta + k)
        b.revisar("entraron 20")
    for _ in range(25):
        b.un_mensaje()
    b.revisar("borrar de a uno")
    print(f"  25 borrados de a uno; quedan {len(b.modelo)}")
    assert b.pico <= 90, "demasiadas confirmaciones juntas: la cola del telefono tiene 500 lugares"
    print("OK: la lista de Stock queda sana")


if __name__ == "__main__":
    if len(sys.argv) < 4:
        raise SystemExit(__doc__)
    main()
