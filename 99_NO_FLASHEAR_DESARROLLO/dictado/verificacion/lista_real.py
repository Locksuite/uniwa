"""Mensajes V3 contra la lista de SMS REAL del telefono, dentro de un emulador ARM.

Arma la bandeja con las funciones originales del V05 (crear lista, insertar), corre nuestras acciones compiladas para
el chip (marcar leida o no leida una conversacion, borrar una conversacion, borrar un mensaje) y despues recorre la
memoria por su cuenta: enlaces de ida y vuelta, contadores, lugares libres, estado de cada SMS y pedidos al modem.
Tambien: que enviados y fallidos se muestren como lo que son, que un SMS con hora vieja se detecte como nuevo, y que no
se de por fallido un envio que Stock todavia esta reintentando. Simulado: la memoria NV y la tarea que guarda los cambios.

Uso: python3 lista_real.py STOCK_V05.pac EXEC_USER_IMAGE.bin sms_v2.elf [semilla] [mensajes]"""
import random
import struct
import subprocess
import sys
from pathlib import Path

from firmware_e2e import Telefono, del_pac, ram_inicial, simbolos
from emu import Emu

# Ninguna accion puede pasar de esto de una vez (unos 20 a 40 ms del procesador del telefono)
TOPE_INSTRUCCIONES = 20_000_000
Emu.run.__defaults__ = (None, 4000, TOPE_INSTRUCCIONES)

ORD, POOL = 0x81ACE798, 0x81ACE93C
LEIDO, NO_LEIDO = 2, 1
ENVIADO, FALLIDO, BORRADOR = 5, 6, 7        # segun el propio firmware (0x88B3C4B6); la prueba no usa nuestro header
CABEZA = {NO_LEIDO: 0xC8, LEIDO: 0xCC, ENVIADO: 0xD0, FALLIDO: 0xD4, BORRADOR: 0xD8}


def medidas(*campos):
    """Posicion de cada campo en nuestras estructuras, tal como las compila clang para el chip."""
    inc = Path(__file__).resolve().parents[2] / "v2000_sms_v2" / "include"
    c = '#include "sms_v2.h"\nconst unsigned v[] = {' + ",".join(campos) + "};"
    t = subprocess.run(["clang", "--target=arm-none-eabi", "-mcpu=cortex-a7", "-mthumb", f"-I{inc}", "-xc", "-S", "-o", "-", "-"],
                       input=c, capture_output=True, text=True, check=True).stdout
    return [int(x.split()[1], 0) for x in t[t.index("\nv:"):].splitlines() if x.strip().startswith(".long")]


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

    def nodo(self, k, num, estado, sim, rec, parte, partes, hora):
        flag = 1 | estado << 3 | sim << 12 | ((1 << 7) if partes > 1 else 0)
        bcd = bytes(int(num[i + 1] + num[i], 16) for i in range(0, 10, 2))
        txt = f"hola {k}".encode("utf-16-le")[:28]
        n = struct.pack("<HBBIHHI", k + 1, partes, parte, hora, rec, 0, flag)
        n += (bytes([5, 0x81]) + bcd).ljust(42, b"\0") + bytes([len(txt) // 2, 0]) + txt.ljust(28, b"\0")
        a = self.e.alloc(0x74); self.e.uc.mem_write(a, n.ljust(0x74, b"\0"))
        cab = bytes([0x04 if estado < 5 else 0x01]) if partes == 1 else bytes([0x44 if estado < 5 else 0x41])
        tp = cab + (b"" if estado < 5 else b"\0") + bytes([10, 0x81]) + bcd + b"\0\0" + (b"\x11" * 7 if estado < 5 else b"")
        self.t.nv[0xC380 + rec] = (b"\0" * 0x12 + tp + bytes([4]) + bytes.fromhex("e8329b0d")).ljust(0xE8, b"\0")
        return a

    def entra(self, k, num=None, estado=None, partes=None, hora=None):
        r = self.r
        num = num or f"11555500{r.randrange(self.numeros):02d}"
        partes = partes or (1 if r.random() < .85 else r.randrange(2, 4))
        estado = estado or r.choice((LEIDO, NO_LEIDO, LEIDO, NO_LEIDO, ENVIADO, FALLIDO, BORRADOR))
        sim, orden = r.randrange(2), list(range(partes))
        r.shuffle(orden)                                             # las partes pueden llegar en cualquier orden
        if estado in (LEIDO, NO_LEIDO) and partes > 1 and r.random() < .4:
            orden.pop()                                              # y alguna no llegar nunca
        recs = []
        for p in orden:
            rec = self.recs.pop(); recs.append(rec)
            self.t.llamar(0x88B3C92D, self.nodo(k, num, estado, sim, rec, p + 1, partes, hora or 1482000000 + 60 * k))
            self.modelo[rec] = [num, estado, sim, k]; self.parte[rec] = p
        return recs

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
        for estado, cab in CABEZA.items():
            for m in self.lista(ORD + cab):
                for rec, flag, _ in m:
                    assert rec not in visto, f"{cuando}: el SMS {rec} esta dos veces"
                    assert flag >> 3 & 15 == estado, f"{cuando}: el SMS {rec} esta en la lista de otro estado"
                    visto[rec] = estado
        assert not self.lista(ORD + 0xC4)                            # recien llegados que Stock todavia no mostro
        dif = {k: (visto.get(k), v[1]) for k, v in self.modelo.items() if visto.get(k) != v[1]}
        assert not dif and len(visto) == len(self.modelo), f"{cuando}: la lista no es la esperada (registro: hay, deberia) {list(dif.items())[:5]}"
        assert self.libres() == self.libres0 - len(visto), f"{cuando}: se pierden lugares ({self.libres()} de {self.libres0} con {len(visto)})"
        sin = {self.modelo[r][3] for r, l in visto.items() if l == NO_LEIDO}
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
        tocados = {k for k, v in antes.items() if (not num or v[0] == num) and (borrar or v[1] == NO_LEIDO)}
        assert {p[2] for p in self.pedidos} == tocados, f"{fn}: pidio cambiar {len(self.pedidos)} en vez de {len(tocados)}"
        assert len(self.pedidos) == len(tocados) and all(p[0] == self.modelo[p[2]][2] and p[1] == 1 for p in self.pedidos), "SIM o memoria equivocada"
        assert {p[3] for p in self.pedidos} <= ({0} if borrar else {1}), "estado NV equivocado"
        for k in tocados:
            if borrar:
                del self.modelo[k]; self.recs.append(k); self.t.nv.pop(0xC380 + k)
            else:
                self.modelo[k][1] = LEIDO
        self.revisar(fn)
        return len(tocados)


    def no_leida(self, num):
        """Marca el ultimo recibido, con todas las partes que haya."""
        rec = [k for k, v in self.modelo.items() if v[0] == num and v[1] in (LEIDO, NO_LEIDO)]
        if not rec:
            return 0
        ult = max(self.modelo[k][3] for k in rec)
        partes = {k for k in rec if self.modelo[k][3] == ult}
        antes = {k for k in partes if self.modelo[k][1] == LEIDO}
        self.pedidos = []
        self.t.llamar(self.sim["sms_v2_mark_thread_unread"] | 1, self.clave(num))
        self.terminar()
        assert {p[2] for p in self.pedidos} == antes and len(self.pedidos) == len(antes), "no leida: no pidio cambiar todas las partes"
        assert {p[3] for p in self.pedidos} <= {2}, "estado NV equivocado"
        for k in antes:
            self.modelo[k][1] = NO_LEIDO
        self.revisar("no leida")
        return len(antes)

    def estados(self):
        """Lo que se ve en el hilo: un enviado no puede decir "error", ni un fallido parecer enviado."""
        off = medidas("__builtin_offsetof(SmsV2Runtime, msgs)", "sizeof(SmsV2Msg)", "__builtin_offsetof(SmsV2Runtime, msg_count)",
                      "__builtin_offsetof(SmsV2Msg, record_id)", "__builtin_offsetof(SmsV2Msg, status)", "__builtin_offsetof(SmsV2Msg, is_outgoing)",
                      "__builtin_offsetof(SmsV2Store, threads)", "sizeof(SmsV2ThreadSummary)", "__builtin_offsetof(SmsV2ThreadSummary, has_failed)")
        num, e = "1155559999", self.e
        esperado = {}
        for k, (est, st, mio) in enumerate(((LEIDO, 0, 0), (ENVIADO, 0, 1), (FALLIDO, 3, 1), (ENVIADO, 0, 1))):
            esperado[self.entra(20000 + k, num, est, 1)[0]] = (st, mio)
        a = e.alloc(32); e.uc.mem_write(a, num.encode() + b"\0")
        self.t.llamar(self.sim["sms_v2_rebuild_threads"] | 1)
        self.t.llamar(self.sim["sms_v2_load_thread"] | 1, self.clave(num), a)
        rt = self.t.llamar(self.sim["sms_v2_rt"] | 1)
        n = struct.unpack("<H", e.rd(rt + off[2], 2))[0]
        m = [rt + off[0] + off[1] * i for i in range(n)]
        hay = {struct.unpack("<H", e.rd(x + off[3], 2))[0]: (e.rd(x + off[4], 1)[0], e.rd(x + off[5], 1)[0]) for x in m}
        assert hay == esperado, (hay, esperado)

    def hora_vieja(self):
        """Entra un SMS con hora anterior a la de otro sin leer: el gancho tiene que encontrar ESE."""
        self.entra(30000, "1155551111", NO_LEIDO, 1)
        rec = self.recs.pop()
        nodo = self.nodo(30001, "1155552222", NO_LEIDO, 0, rec, 1, 1, 1400000000)
        self.modelo[rec] = ["1155552222", NO_LEIDO, 0, 30001]; self.parte[rec] = 0
        # en lugar del manejador de Stock (pide el SMS al modem), un trampolin que hace su ultimo paso: insertarlo
        self.e.uc.mem_write(0x885C6EA8, bytes.fromhex("10b50248024b9847012010bd") + struct.pack("<II", nodo, 0x88B3C92D))
        vistos = []
        self.e.hook(self.sim["sms_v2_on_incoming_sms_order"], lambda e: (vistos.append(struct.unpack("<H", e.rd(e.r(0) + 8, 2))[0]), e.ret(0)))
        self.t.llamar(self.sim["sms_v2_hook_sms_ind"] | 1, 0)
        assert vistos == [rec], (vistos, rec)
        self.revisar("hora vieja")

    def informes(self):
        """Un informe de entrega leido se guarda con el estado de los informes (8), no con el de los SMS (1)."""
        num, rec = "1155553333", self.recs.pop()
        self.t.llamar(0x88B3C92D, self.nodo(31000, num, 3, 0, rec, 1, 1, 1482000000))
        self.t.llamar(self.sim["sms_v2_rebuild_threads"] | 1)
        for fn, st, estado in (("sms_v2_mark_thread_read", 8, 4), ("sms_v2_delete_thread", 0, None)):
            self.pedidos = []
            self.t.llamar(self.sim[fn] | 1, self.clave(num))
            self.terminar()
            assert [p[1:] for p in self.pedidos] == [(1, rec, st)], (fn, self.pedidos)
            hay = [f >> 3 & 15 for cab in (0xC8, 0xCC) for m in self.lista(ORD + cab) for r, f, _ in m if r == rec]
            assert hay == ([estado] if estado else []), (fn, hay)
        self.recs.append(rec); self.t.nv.pop(0xC380 + rec)
        self.revisar("informe de entrega")

    def reintentos(self):
        """Falla pasajera: Stock insiste 3 veces solo y recien la cuarta es un fallido. Tambien si el SMS espero su
        turno detras de otro (estado 2). Solo se reemplaza el ultimo paso, el pedido al modem (0x88b3f968)."""
        e, actual = self.e, 0x81AD2244 + 8
        w = lambda a, v: e.uc.mem_write(a, struct.pack("<I", v))
        for estado, copia, modem, bien in ((3, 0, 0, ["modem"] * 3 + ["fallo", ("aviso", 0)]),
                                           (2, 0, 0, ["modem"] * 3 + ["fallo", ("aviso", 0)]),
                                           (2, 1, 0, [("aviso", 0)] * 3 + ["fallo", ("aviso", 0)]),      # Stock no lo reintenta
                                           (3, 0, 9, ["modem", "error en pantalla", ("aviso", 0)])):     # ni lo pudo pedir
            log = []
            op = e.alloc(0x1600); e.uc.mem_write(op, b"\0" * 0x1600); w(0x81AD2244 + 4, 1)
            w(actual, op); w(op + 0x1504, estado); w(op + 0x14BC, 0xB); e.uc.mem_write(op + 1, b"\x03"); e.uc.mem_write(op + 0x1C, bytes([copia]))
            e.hook(0x88B3F968, lambda e: (log.append("modem"), e.ret(modem)))
            e.hook(0x885C90E4, lambda e: (log.append("error en pantalla"), e.ret(0)))
            e.hook(0x8805F228, lambda e: e.ret(0))
            e.hook(0x8809E444, lambda e: e.ret(0))       # libera la operacion: aca no vino del heap de Stock
            e.hook(0x88B40AE2, lambda e: (log.append("fallo"), e.ret(0)))
            e.hook(self.sim["sms_v2_on_send_cnf"], lambda e: (log.append(("aviso", e.r(0))), e.ret(0)))
            sig = e.alloc(0x40); e.uc.mem_write(sig, b"\0" * 0x40); w(sig + 0x10, 1); w(sig + 0x1C, 0x29)
            while len(log) < len(bien):
                antes = len(log)
                self.t.llamar(self.sim["sms_v2_hook_send_cnf"] | 1, sig)
                assert len(log) > antes, f"estado {estado}: Stock no reintento y nadie aviso {log}"
            assert log == bien, (estado, copia, modem, log)
        w(actual, 0); w(0x81AD2244 + 4, 0)


def main():
    pac, user, elf = (Path(x) for x in sys.argv[1:4])
    semilla, n = (int(x) for x in (sys.argv[4:] + ["1", "400"][len(sys.argv) - 4:]))
    b = Bandeja(del_pac(pac, "EXEC_KERNEL_IMAGE.bin"), user.read_bytes(), elf.read_bytes(), semilla, n)
    print(f"  {len(b.modelo)} SMS en la lista real")
    b.estados(); b.hora_vieja(); b.informes(); b.reintentos()
    print("  enviados, fallidos, SMS con hora vieja, informes de entrega y reintentos de Stock: bien")
    for vuelta in range(6):
        nums = sorted({v[0] for v in b.modelo.values()})
        if len(nums) < 3:
            break
        x, y = b.r.sample(nums, 2)
        print(f"  leida {x}: {b.accion('sms_v2_read_all', x, False)};", end=" ")
        print(f"borrada {y}: {b.accion('sms_v2_delete_thread', y, True)}; no leida {x}: {b.no_leida(x)}; cola maxima {b.pico}")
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
