"""Dictado de punta a punta con el codigo REAL del telefono, dentro de un emulador ARM.

Corre la imagen que va adentro del .pac (nuestro codigo mas el Stock V05 parchado) y el kernel stock:
  - nuestro sms_v2_voice_red.c + vd_client.c compilados para el chip;
  - el audio nativo entero: AUDIO_Create/Play/Stop, el servicio de audio y el driver ARMVB_RECORD, que nos
    llama por la interrupcion con la voz (solo se simula el DMA);
  - MMIAPIPDP_Active/Deactive y el armado de sus avisos;
y lo conecta por TCP con el servidor de dictado real. Lo que se simula: el sistema operativo, el DMA de audio,
la maquina de estados de la red 4G y el envio TCP (los sci_sock_* pasan a sockets de la PC).
No prueba: señal, calidad del microfono, tiempos reales ni consumo.

Uso: python3 firmware_e2e.py STOCK_V05.pac EXEC_USER_IMAGE.bin sms_v2.elf"""
import asyncio
import errno
import select
import socket
import struct
import sys
import threading
import time
from pathlib import Path

AQUI = Path(__file__).resolve().parent
sys.path[:0] = [str(AQUI), str(AQUI.parent / "pruebas"), str(AQUI.parent / "servidor")]
from unicorn import *            # noqa: E402,F403
from unicorn.arm_const import *  # noqa: E402,F403
from capstone import CS_ARCH_ARM, CS_MODE_THUMB, Cs                                    # noqa: E402
from capstone.arm import ARM_CC_AL, ARM_CC_INVALID, ARM_OP_MEM                         # noqa: E402

from emu import Emu, REGS        # noqa: E402
from oskern import install       # noqa: E402
from comun import MotorFalso, voz_falsa            # noqa: E402
from prueba_red import Arnes, http, pcm_de         # noqa: E402
from vd_servidor.__main__ import sms_configuracion # noqa: E402
from vd_servidor.cripto import claves_telefono     # noqa: E402

SECRETO = bytes(range(50, 66))
TEXTO = "¿Llegás a las 8? Yo salgo ahora, llevo ñoquis."
PAYLOAD = 0x88D24000
CONDS = ("eq", "ne", "hs", "lo", "mi", "pl", "vs", "vc", "hi", "ls", "ge", "lt", "gt", "le")
UNI = {**{f"r{i}": REGS[i] for i in range(13)}, "sb": REGS[9], "sl": REGS[10], "fp": REGS[11], "ip": REGS[12], "sp": REGS[13], "lr": REGS[14], "pc": UC_ARM_REG_PC}


def del_pac(pac: Path, nombre: str) -> bytes:
    d = pac.read_bytes()
    n, o = struct.unpack_from("<II", d, 1076)
    for i in range(n):
        e = d[o + i * 2580:o + (i + 1) * 2580]
        if e[516:1028].decode("utf-16-le", "ignore").split("\0")[0] == nombre:
            sz, off = struct.unpack_from("<I", e, 1540)[0], struct.unpack_from("<I", e, 1552)[0]
            return d[off:off + sz]
    raise SystemExit(f"{nombre} no esta en {pac}")


def simbolos(elf: bytes) -> dict[str, int]:
    shoff, shn = struct.unpack_from("<I", elf, 32)[0], struct.unpack_from("<H", elf, 48)[0]
    s = [struct.unpack_from("<10I", elf, shoff + 40 * i) for i in range(shn)]
    out = {}
    for x in s:
        if x[1] == 2:
            st = s[x[6]][4]
            for k in range(x[5] // 16):
                nm, val = struct.unpack_from("<II", elf, x[4] + 16 * k)
                out[elf[st + nm:elf.index(b"\0", st + nm)].decode()] = val
    return out


def ram_inicial(kernel: bytes) -> bytes:
    """Los .data del kernel vienen comprimidos: los abre su propio __scatterload."""
    uc = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    uc.mem_map(0x80A00000, 0x2000000); uc.mem_write(0x80A05E00, kernel)
    uc.mem_map(0x90000000, 0x10000); uc.mem_map(0x92000000, 0x1000)
    for r, v in ((UC_ARM_REG_SP, 0x90008000), (UC_ARM_REG_LR, 0x92000000), (UC_ARM_REG_R0, 0x815DA934), (UC_ARM_REG_R1, 0x81700000), (UC_ARM_REG_R2, 0x5E520)):
        uc.reg_write(r, v)
    uc.emu_start(0x814A1425, 0x92000000, count=60_000_000)
    assert uc.reg_read(UC_ARM_REG_PC) == 0x92000000
    return bytes(uc.mem_read(0x81700000, 0x5E520))


class Telefono:
    def __init__(self, kernel, user, sim, ram, alinear=True, port_map=None):
        e = self.e = Emu(kernel, user, ram)
        self.ms, self.nv, self.luz, self.mal = 5000, {}, [], []
        self.sim = sim
        self.port_map = port_map or {}
        install(e)
        for a, n in ((0x40000000, 0x4000000), (0x20000000, 0x1000000), (0x50000000, 0x1000000)):
            e.uc.mem_map(a, n)
        try:
            e.call(0x88B69D9B, 0, e.alloc(16))          # init de audio; se detiene al tocar el hardware
        except RuntimeError:
            e.err = None
        e.p32(0x81920CC4, 0x814EF25C); e.p32(0x81920CC8, 0x814EF2D4)
        e.threads = [t for t in e.threads if not t.name.startswith("call_")]
        e.svc_ids[4] = e.thread("AudioSvc", 0x80AF3A75, (0, 0), 0x8000).id
        # --- DMA de audio
        self.irq, self.pos, self.hz = None, 0, []
        h = e.hook
        h(0x80BE43FC, lambda e: e.ret(0)); h(0x80BE4790, lambda e: e.ret(0))
        h(0x80BE4554, lambda e: (self.hz.append(e.r(1)), setattr(self, "pos", 0), e.ret(0)))
        h(0x80BE4832, lambda e: (setattr(self, "irq", e.r(0)), e.ret(0)))
        h(0x80BE47AC, lambda e: (e.p32(e.r(0), self.pos * 2), e.ret(0)))
        # --- reloj, NV, luz, SIM
        h(0x8809E414, lambda e: e.ret(self.ms & 0xFFFFFFFF))
        h(0x880B2B88, lambda e: e.ret(1482000000 + self.ms // 1000))
        h(0x8809E1B4, self._nv_leer); h(0x8809DE04, self._nv_guardar)
        h(0x885FAC34, lambda e: e.ret(1)); h(0x885FAD18, lambda e: e.ret(0))   # MMINV: aca no hubo arranque que cargue los ajustes
        h(0x88AAAA5E, lambda e: (self.luz.append(e.r(0)), e.ret(0)))
        h(0x88360E4A, lambda e: e.ret(1 if e.r(0) == 0 else 0))
        # --- red 4G: APN en la tabla real de perfiles; la maquina de estados se simula
        base = 0x81AC8B34
        e.uc.mem_write(base + 0x52C0, b"\x01")
        e.uc.mem_write(base + 0xD7, b"internet.prueba\0"); e.uc.mem_write(base + 0xF6, bytes([15]))
        for a, v in ((0x88B091D4, 1), (0x8808B642, 0), (0x88360A50, 0), (0x88B091A4, 0), (0x80E13CDC, 0), (0x88B07D9E, 7)):
            h(a, (lambda v: lambda e: e.ret(v))(v))
        self.pdp_info, self.pdp_en, self.apn = None, None, None
        h(0x88B07B70, self._pdp_maquina)
        # --- sockets
        self.so, self.nso = {}, 0
        h(0x8832F532, self._socket); h(0x8832F8BC, self._opt); h(0x8832F884, self._connect)
        h(0x8832F916, self._send); h(0x8832F8F6, self._recv); h(0x8832F948, lambda e: e.ret(self.so.get(e.r(0), [0, 38])[1]))
        h(0x8832F944, self._close); h(0x8832F2BC, lambda e: (self.mal.append("DNS que congela el telefono hasta 10 s"), e.ret(0)))
        self.dns_vueltas = 0
        h(0x882A2FAC, lambda e: e.ret(0x81D10000 + e.r(0))); h(0x882DE9A0, self._dns)
        # --- control de alineacion en nuestro codigo (el chip corta con SCTLR.A = 1)
        self.accesos, self.dec, self.md = 0, {}, Cs(CS_ARCH_ARM, CS_MODE_THUMB)
        self.md.detail = True
        if alinear:                                  # cuesta caro: una llamada a Python por instruccion
            e.uc.hook_add(UC_HOOK_CODE, self._alineado, begin=PAYLOAD, end=0x88FFFFFF)

    TAM = {"ldr": 4, "str": 4, "ldrh": 2, "strh": 2, "ldrsh": 2, "ldrd": 4, "strd": 4, "push": 4, "pop": 4, "ldm": 4, "stm": 4}

    def _alineado(self, uc, a, sz, d):
        """Calcula la direccion de cada lectura o escritura nuestra antes de ejecutarla. (Con UC_HOOK_MEM, Unicorn
        2.1.4 pierde el estado de los bloques IT y el firmware sale mal.)"""
        x = self.dec.get(a)
        if x is None:
            x = self.dec[a] = self._decodificar(a, bytes(uc.mem_read(a, sz)))
        if not x:
            return
        base, ind, corr, mas, tam, cc = x
        if cc and not self._cumple(cc, uc.reg_read(UC_ARM_REG_CPSR)):
            return
        self.accesos += 1
        v = ((a + 4) & ~3) if base == UC_ARM_REG_PC else uc.reg_read(base)
        v += mas + ((uc.reg_read(ind) << corr) if ind else 0)
        if v % tam:
            self.mal.append(f"acceso desalineado de {tam} bytes a {v & 0xFFFFFFFF:#x} desde {a:#x}")

    def _decodificar(self, a, b):
        i = next(self.md.disasm(b, a), None)
        if i is None:
            return ()
        n = i.mnemonic.split(".")[0]
        cc = i.cc if i.cc not in (ARM_CC_AL, ARM_CC_INVALID) else 0
        n = n[:-2] if cc and n[-2:] in CONDS else n
        n = {"ldmdb": "ldm", "stmdb": "stm", "ldmia": "ldm", "stmia": "stm"}.get(n, n)
        if n not in self.TAM:
            return ()
        if n in ("push", "pop"):
            return UC_ARM_REG_SP, 0, 0, 0, 4, cc
        if n in ("ldm", "stm"):
            return UNI[i.reg_name(i.operands[0].reg)], 0, 0, 0, 4, cc
        m = next(o for o in i.operands if o.type == ARM_OP_MEM)
        return UNI[i.reg_name(m.mem.base)], (UNI[i.reg_name(m.mem.index)] if m.mem.index else 0), m.shift.value, m.mem.disp, self.TAM[n], cc

    @staticmethod
    def _cumple(cc, f):
        n, z, c, v = f >> 31 & 1, f >> 30 & 1, f >> 29 & 1, f >> 28 & 1
        return bool([0, z, not z, c, not c, n, not n, v, not v, c and not z, not c or z, n == v, n != v, not z and n == v, z or n != v][cc])

    def _nv_leer(self, e):
        b = self.nv.get(e.r(0) & 0xFFFF)
        if b is None or len(b) != e.r(1) & 0xFFFF:
            return e.ret(1)
        e.uc.mem_write(e.r(2), b); e.ret(0)

    def _nv_guardar(self, e):
        self.nv[e.r(0) & 0xFFFF] = e.rd(e.r(2), e.r(1) & 0xFFFF); e.ret(0)

    def _pdp_maquina(self, e):
        orden, _, info = struct.unpack("<3I", e.rd(e.r(1), 12))
        if orden == 1:
            self.pdp_info, self.pdp_en, self.apn = info, self.ms + 1500, e.cstr(e.u32(info + 4))
        e.ret(1)

    def _socket(self, e):
        if (e.r(0), e.r(1), e.r(2)) != (2, 1, 0): self.mal.append("socket() con otros argumentos")
        s = socket.socket(); s.setblocking(True)
        self.nso += 1
        h = 0x81D00000 + 0x100 * self.nso
        self.so[h] = [s, 0, False, False, e.r(3)]; e.ret(h)

    def _opt(self, e):
        x = self.so.get(e.r(0))
        if not x or e.r(1) != 0x1014 or e.r(2) != 0:
            self.mal.append("setsockopt() con otros argumentos"); return e.ret(-1)
        x[0].setblocking(False); x[2] = True; e.ret(0)

    def _connect(self, e):
        x = self.so[e.r(0)]
        fam, pto, ip = struct.unpack("<H2s4s", e.rd(e.r(1), 8))
        if not x[2] or fam != 2 or e.r(2) != 16: self.mal.append("connect() mal armado")
        if not x[3]:
            x[3] = True; x[1] = 36
            p_num = int.from_bytes(pto, "big")
            p_dst = self.port_map.get(p_num, p_num)
            r = x[0].connect_ex((socket.inet_ntoa(ip), p_dst))
            return e.ret(-1 if r in (errno.EINPROGRESS, 0) else -1)
        if not select.select([], [x[0]], [], 0)[1]:
            return e.ret(-1)
        r = x[0].getsockopt(socket.SOL_SOCKET, socket.SO_ERROR)
        x[1] = 61 if r else 0
        e.ret(-1 if r else 0)

    def _send(self, e):
        x = self.so[e.r(0)]
        try: e.ret(x[0].send(e.rd(e.r(1), e.r(2))))
        except BlockingIOError: x[1] = 35; e.ret(-1)
        except OSError: x[1] = 54; e.ret(-1)

    def _recv(self, e):
        x = self.so[e.r(0)]
        try:
            b = x[0].recv(e.r(2)); e.uc.mem_write(e.r(1), b); e.ret(len(b))
        except BlockingIOError: x[1] = 35; e.ret(-1)
        except OSError: x[1] = 54; e.ret(-1)

    def _close(self, e):
        self.so.pop(e.r(0))[0].close(); e.ret(0)

    def _dns(self, e):
        """La consulta de una vuelta: contesta "pendiente" 5 veces y despues la direccion."""
        if e.cstr(e.r(0)) != "dictado.prueba" or e.r(1) != 2 or e.r(2) >> 8 != 0x81D100 or e.u32(e.r(13)):
            self.mal.append("consulta DNS mal armada")
        self.dns_vueltas += 1
        if self.dns_vueltas % 6:
            e.p32(e.r(3), 3); return e.ret(0)
        he = e.alloc(64)
        e.uc.mem_write(he, bytes(64)); e.uc.mem_write(he + 0x30, socket.inet_aton("127.0.0.1"))
        e.p32(he + 0x18, he + 0x20); e.p32(he + 0x20, he + 0x30); e.p32(e.r(3), 0); e.ret(he)

    # --- uso
    def llamar(self, f, *a):
        r = self.e.call(f, *a)
        if self.e.err: self.mal.append(self.e.err)
        return r

    def fun(self, i):
        return self.e.u32(self.llamar(self.sim["sms_v2_voice_backend_red"] | 1) + 4 * i)

    def cien_ms(self, voz=None, k=0):
        """100 ms de telefono: 10 interrupciones de audio (si esta grabando), avisos de red y el timer de la pantalla."""
        e = self.e
        for _ in range(10):
            self.ms += 10
            if voz is not None and self.irq:
                L = e.u32(0x81902944 + 8)
                bloque = voz[k:k + 160].tobytes().ljust(320, b"\0")
                e.uc.mem_write(L + self.pos * 2, bloque)
                self.pos = (self.pos + 160) % 0x500; k += 160
                self.llamar(self.irq, 0)
        if self.pdp_en and self.ms >= self.pdp_en:
            self.pdp_en = None
            self.llamar(0x88B078AF, self.pdp_info, 1, 2, 0)        # el firmware arma el aviso y llama a nuestro callback
        self.llamar(self.fun(3))
        time.sleep(0.003)
        return k


def verificar(kernel, user, elf):
    voz = voz_falsa(2.5)
    sim, ram = simbolos(elf), ram_inicial(kernel)
    listo, fin, dat = threading.Event(), threading.Event(), {}

    async def servidor():
        async with MotorFalso(("ok", TEXTO)) as f, Arnes(http(f, plazo=10), claves=dict([claves_telefono(SECRETO)])) as s:
            dat.update(puerto=s.puerto, motor=f); listo.set()
            await asyncio.to_thread(fin.wait)
    h = threading.Thread(target=lambda: asyncio.run(servidor()), daemon=True); h.start(); listo.wait(20)
    try:
        t = Telefono(kernel, user, sim, ram); e = t.e
        assert t.llamar(t.fun(1)) == 0, "sin configurar no puede ofrecerse"
        sms = sms_configuracion(f"dictado.prueba:{dat['puerto']}", SECRETO).encode("utf-16-le")
        a, host = e.alloc(len(sms) + 2), e.alloc(128)
        e.uc.mem_write(a, sms)
        aplicar = sim["sms_v2_voice_cfg_apply"] | 1
        top = [a, len(sms) // 2, host, 60, 1]
        assert t.llamar(aplicar, *top) == 1 and t.llamar(t.fun(1)) == 1, "no quedo configurado"
        print(f"  configurado con el SMS; guardado en el item NV {next(iter(t.nv)):#x}")

        for vuelta in (1, 2):
            assert t.llamar(t.fun(2)) == 1, "no empezo a grabar"
            k = 0
            while k < len(voz):
                k = t.cien_ms(voz, k)
            nivel = t.llamar(t.fun(5))
            assert t.llamar(t.fun(4)) & 1, "deberia seguir grabando"
            assert t.llamar(t.fun(6)) == 1, "no termino bien la grabacion"
            assert [e.u32(0x81707A18 + 0x6C + 4 * i) for i in (0, 1)] == [0, 0], "quedo el aviso del microfono puesto"
            donde, n = e.alloc(8), e.alloc(8)
            for _ in range(600):
                t.cien_ms()
                r = t.llamar(t.fun(7), donde, n)
                if r: break
            assert r == 1, f"no llego el texto: {r}, error {t.llamar(t.fun(9))}, avance {t.llamar(t.fun(8))}"
            largo = struct.unpack("<H", e.rd(n, 2))[0]
            texto = e.rd(e.u32(donde), 2 * largo).decode("utf-16-le")
            t.llamar(t.fun(11))                          # la pantalla suelta el audio y el texto despues de copiarlo
            assert texto == TEXTO, texto
            pcm = pcm_de(dat["motor"].pedidos[-1]["wav"])
            assert len(pcm) == len(voz), (len(pcm), len(voz))
            err = float(((pcm.astype(float) - voz) ** 2).mean() ** .5 / (voz.astype(float) ** 2).mean() ** .5)
            assert err < 0.2, err
            assert not t.so and t.luz[-2:] == [0, 1], "quedo algo abierto"
            print(f"  dictado {vuelta}: {t.hz[-1]} Hz, APN {t.apn}, nivel {nivel}, {len(pcm)} muestras, error de audio {err * 100:.1f} %, texto: {texto}")

        assert t.llamar(t.fun(2)) == 1
        for _ in range(4): k = t.cien_ms(voz, 0)
        t.llamar(t.fun(11))
        assert not t.so and t.luz[-1] == 1 and e.u32(0x81707A18 + 0x6C) == 0, "cancelar deja algo abierto"
        print("  cancelar en el medio: no queda nada abierto")
        assert not t.mal, t.mal[:5]
        print(f"  [TCP] {t.accesos} accesos a memoria de nuestro codigo, todos alineados")

        # --- WebSocket sobre puerto 8080 (Cloudflare HTTP proxy) con el codigo ARM real y SCTLR.A=1
        tw = Telefono(kernel, user, sim, ram, port_map={8080: dat["puerto"]}); ew = tw.e
        sms_ws = sms_configuracion("dictado.prueba:8080", SECRETO).encode("utf-16-le")
        aw, hostw = ew.alloc(len(sms_ws) + 2), ew.alloc(128)
        ew.uc.mem_write(aw, sms_ws)
        assert tw.llamar(sim["sms_v2_voice_cfg_apply"] | 1, aw, len(sms_ws) // 2, hostw, 60, 1) == 1
        assert tw.llamar(tw.fun(2)) == 1, "WS: no empezo a grabar"
        k = 0
        while k < len(voz):
            k = tw.cien_ms(voz, k)
        assert tw.llamar(tw.fun(6)) == 1, "WS: no termino bien la grabacion"
        donde, n = ew.alloc(8), ew.alloc(8)
        r = 0
        for _ in range(600):
            tw.cien_ms()
            r = tw.llamar(tw.fun(7), donde, n)
            if r: break
        assert r == 1, f"WS: no llego el texto: {r}, error {tw.llamar(tw.fun(9))}, avance {tw.llamar(tw.fun(8))}"
        largo = struct.unpack("<H", ew.rd(n, 2))[0]
        texto_ws = ew.rd(ew.u32(donde), 2 * largo).decode("utf-16-le")
        tw.llamar(tw.fun(11))
        assert texto_ws == TEXTO, texto_ws
        assert not tw.so and tw.luz[-2:] == [0, 1], "WS: quedo algo abierto"
        assert not tw.mal, tw.mal[:5]
        print(f"  [WS:8080] {tw.accesos} accesos a memoria de nuestro codigo, todos alineados, texto: {texto_ws}")
    finally:
        fin.set(); h.join(10)


if __name__ == "__main__":
    if len(sys.argv) != 4:
        raise SystemExit(__doc__)
    verificar(del_pac(Path(sys.argv[1]), "EXEC_KERNEL_IMAGE.bin"), Path(sys.argv[2]).read_bytes(), Path(sys.argv[3]).read_bytes())
    print("OK: dictado de punta a punta (TCP y WebSocket 8080) con el codigo real del telefono")
