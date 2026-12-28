"""El mismo codigo compilado para el chip del telefono (Cortex-A7, Thumb-2) corriendo en un emulador:
vectores criptograficos, un dictado completo con cortes contra el servidor de verdad (sin red) y control
de que no haya ni un acceso de memoria desalineado (en el V2000 eso reinicia el telefono)."""
import re
import shutil
import struct
import subprocess
import unittest

import numpy as np

import comun
from comun import ID, PSK
from vd_servidor import audio, sesion
from vd_servidor.sesion import Almacen, Sesion

try:
    import capstone
    from capstone import arm as A
    from unicorn import UC_ARCH_ARM, UC_HOOK_CODE, UC_MODE_THUMB, Uc
    from unicorn.arm_const import (UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2,
                                   UC_ARM_REG_R3, UC_ARM_REG_SP)
except ImportError:
    Uc = None

BASE, RAM, PILA, GANCHO, FIN = 0x88D24000, 0x82000000, 0x81000000, 0x70000000, 0x70001000
FLAGS = ["--target=arm-none-eabi", "-mcpu=cortex-a7", "-mthumb", "-mno-unaligned-access", "-ffreestanding", "-nostdlib",
         "-fno-builtin", "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror", "-fstack-usage"]


def compilar():
    d = comun.carpeta() / "arm"
    d.mkdir(exist_ok=True)
    objs = []
    for f in [*comun.FUENTES, str(comun.AQUI / "puente.c")]:
        o = d / (f.rsplit("/", 1)[-1][:-2] + ".o")
        subprocess.run(["clang", *FLAGS, f"-I{comun.VOZ}", "-c", f, "-o", str(o)], check=True)
        objs.append(str(o))
    elf = d / "vd.elf"
    ld = d / "todo.ld"
    ld.write_text("SECTIONS { . = %#x; .text : { *(.text*) *(.rodata*) } .data : { *(.data*) *(.bss*) }"
                  " /DISCARD/ : { *(.ARM.exidx*) *(.ARM.extab*) } }" % BASE)
    subprocess.run(["ld.lld", "-T", str(ld), "-e", "vd_step", *objs, "-o", str(elf)], check=True)
    return d, elf


def accesos(codigo, base):
    """Todas las instrucciones que leen o escriben 2 o mas bytes: {direccion: (alineacion, base, indice, corrimiento, disp)}.
    La direccion se calcula con los registros justo antes de ejecutarlas. No se usan los ganchos de memoria de
    Unicorn 2.1.4 a proposito: con ellos activos pierde el estado de los bloques IT y se saltea instrucciones."""
    cs = capstone.Cs(capstone.CS_ARCH_ARM, capstone.CS_MODE_THUMB)
    cs.detail = cs.skipdata = True
    r = {}
    for i in cs.disasm(codigo, base):
        m = i.mnemonic.split(".")[0]
        if i.id == 0 or not re.match(r"(ldr|str|ldm|stm|push|pop|vldr|vstr|vld|vst|ldrex|strex|tbh)", m):
            continue
        nucleo = re.sub(r"(eq|ne|hs|lo|mi|pl|vs|vc|hi|ls|ge|lt|gt|le)$", "", m)
        if re.fullmatch(r"(ldr|str)(ex)?(s)?b(t)?", nucleo):
            continue
        ali = 2 if re.fullmatch(r"(ldr|str)(ex)?(s)?h(t)?|tbh", nucleo) else 4
        if m.startswith(("push", "pop")):
            r[i.address] = (ali, UC_ARM_REG_SP, 0, 0, 0)
        elif m.startswith(("ldm", "stm")):
            r[i.address] = (ali, i.operands[0].reg, 0, 0, 0)
        else:
            o, = [o for o in i.operands if o.type == A.ARM_OP_MEM]
            r[i.address] = (ali, o.mem.base, o.mem.index, o.shift.value if o.mem.index else 0, o.mem.disp)
    return r


@unittest.skipUnless(Uc and shutil.which("clang") and shutil.which("ld.lld"), "necesita unicorn, clang y lld")
class Arm(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.d, elf = compilar()
        cls.b = elf.read_bytes()
        e_phoff, = struct.unpack_from("<I", cls.b, 28)
        phnum, = struct.unpack_from("<H", cls.b, 44)
        cls.seg = [struct.unpack_from("<8I", cls.b, e_phoff + 32 * i) for i in range(phnum)]
        sh = subprocess.run(["readelf", "-sW", str(elf)], capture_output=True, text=True).stdout
        cls.sim = {m[2]: int(m[1], 16) for m in re.finditer(r"\d+: ([0-9a-f]{8})\s+\d+ FUNC\s+\w+\s+\w+\s+\d+ (\w+)", sh)}
        off, va, n = next((s[1], s[2], s[4]) for s in cls.seg if s[0] == 1 and s[2] >= BASE)
        cls.acc = accesos(cls.b[off:off + n], va)

    def setUp(self):
        u = self.u = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
        u.mem_map(BASE & ~0xFFF, 0x20000); u.mem_map(RAM, 0x200000); u.mem_map(PILA - 0x10000, 0x10000); u.mem_map(GANCHO, 0x2000)
        for t, off, va, _, fs, ms, *_ in self.seg:
            if t == 1 and fs and va >= BASE:
                u.mem_write(va, self.b[off:off + fs])
        u.mem_write(GANCHO, b"\x70\x47" * 0x800)
        u.mem_write(PILA - 0x10000, b"\xA5" * 0x10000)
        self.mal, self.vistos, self.ops = [], set(), {}
        u.hook_add(UC_HOOK_CODE, self._op, begin=GANCHO, end=GANCHO + 0xFFF)

    def vigilar(self):
        """Desde aca, cada lectura o escritura de 2 o mas bytes se revisa antes de ejecutarla."""
        self.u.hook_add(UC_HOOK_CODE, self._acceso, begin=BASE, end=BASE + 0x10000)

    def _acceso(self, u, pc, tam, _):
        a = self.acc.get(pc)
        if a is None:
            return
        ali, base, ind, corr, disp = a
        d = ((pc + 4) & ~3 if base == UC_ARM_REG_PC else u.reg_read(base)) + disp + (u.reg_read(ind) << corr if ind else 0)
        self.vistos.add(pc)
        if d % ali:
            self.mal.append((hex(pc), hex(d & 0xFFFFFFFF), ali))

    def pila_usada(self):
        b = bytes(self.u.mem_read(PILA - 0x10000, 0x10000))
        return len(b.lstrip(b"\xA5")) - 64

    def _op(self, u, dir_, tam, _):
        r = self.ops[(dir_ - GANCHO) // 16](*(u.reg_read(x) for x in (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3)))
        u.reg_write(UC_ARM_REG_R0, (r or 0) & 0xFFFFFFFF)

    def llamar(self, fn, *a):
        u = self.u
        regs = (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3)
        for r, v in zip(regs, a):
            u.reg_write(r, v)
        sp = PILA - 64
        for i, v in enumerate(a[4:]):
            u.mem_write(sp + 4 * i, struct.pack("<I", v))
        u.reg_write(UC_ARM_REG_SP, sp)
        u.reg_write(UC_ARM_REG_LR, FIN | 1)
        u.emu_start(self.sim[fn] | 1, FIN)
        return u.reg_read(UC_ARM_REG_R0)

    # ------------------------------------------------------------
    def test_sin_data_ni_bss_y_pila_chica(self):
        for f in ("vd_client", "vd_crypto", "vd_adpcm"):
            s = subprocess.run(["readelf", "-SW", str(self.d / f"{f}.o")], capture_output=True, text=True).stdout
            for m in re.finditer(r"\s(\.(?:data|bss)\S*)\s+\w+\s+\w+\s+\w+\s+([0-9a-f]+)", s):
                self.assertEqual(int(m[2], 16), 0, (f, m[1]))
            for ln in (self.d / f"{f}.su").read_text().splitlines():
                nom, n, tipo = ln.split("\t")
                self.assertEqual(tipo, "static", ln)
                self.assertLessEqual(int(n), 512, ln)

    def test_desensamblado_sin_offsets_desalineados(self):
        import sys
        sys.path.insert(0, str(comun.VOZ.parent.parent))
        from payload_gates import gate_unaligned
        dis = subprocess.run(["llvm-objdump", "-d", str(self.d / "vd.elf")], capture_output=True, text=True, check=True).stdout
        gate_unaligned(dis)

    def test_vectores(self):
        h = bytes.fromhex
        k, n, aad = bytes(range(0x80, 0xA0)), h("070000004041424344454647"), h("50515253c0c1c2c3c4c5c6c7")
        m = b"Ladies and Gentlemen of the class of '99: If I could offer you only one tip for the future, sunscreen would be it."
        self.vigilar()
        for corr in range(4):                      # con los datos en cualquier alineacion
            p = RAM + corr
            for off, b in ((0, k), (0x40, n), (0x60, aad), (0x100, m)):
                self.u.mem_write(p + off, b)
            self.llamar("vd_aead_cifrar", p, p + 0x40, p + 0x60, len(aad), p + 0x100, len(m), p + 0x300)
            self.assertEqual(bytes(self.u.mem_read(p + 0x300, 16)).hex(), "1ae10b594f09e26a7e902ecbd0600691")
            self.assertEqual(bytes(self.u.mem_read(p + 0x100, 16)).hex(), "d31a8d34648e60db7b86afbc53ef7ec2")
            self.assertEqual(self.llamar("vd_aead_descifrar", p, p + 0x40, p + 0x60, len(aad), p + 0x100, len(m), p + 0x300) & 0xFF, 1)
            self.assertEqual(bytes(self.u.mem_read(p + 0x100, len(m))), m)
            self.u.mem_write(p, bytes(range(32))); self.u.mem_write(p + 0x40, h("000000090000004a0000000031415927"))
            self.llamar("vd_hchacha20", p, p + 0x40, p + 0x80)
            self.assertEqual(bytes(self.u.mem_read(p + 0x80, 32)).hex(), "82413b4227b27bfed30e42508a877d73a0f9e4d58a74a853c12ec41326d3ecdc")
        self.assertEqual(self.mal, [])
        self.assertGreater(len(self.vistos), 50)

    def test_el_control_de_alineacion_detecta(self):
        """El control sirve: si se le pasa un puntero torcido a una funcion que pide palabras alineadas, lo marca."""
        self.vigilar()
        self.u.mem_write(RAM + 0x100, bytes(64))
        self.llamar("t_mal_alineado", RAM + 0x101)
        self.assertEqual(len(self.mal), 1, self.mal)

    def test_dictado_completo_con_cortes(self):
        u, x = self.u, comun.voz_falsa(1.2, impar=True)
        texto = "¿Venís? Traé pan, ¡dale! " + "ñandú " * 20
        alm = Almacen()
        e = dict(t=0xFFFFF800, ses=None, sal=b"", mic=0, con=0, bytes=0, azar=0)
        cortes = [900, 2500, 1500, 3000]             # bytes mandados en cada conexion antes de cortarla
        capt = {}

        def abrir(_, ep, *a):
            e["ses"], e["sal"], e["bytes"] = Sesion({ID: PSK}, alm), b"", 0
            e["con"] += 1
            return 0

        def mandar(_, p, n, *a):
            e["bytes"] += n
            if cortes and e["bytes"] > cortes[0]:
                cortes.pop(0)
                return -1
            e["sal"] += e["ses"].recibir(bytes(u.mem_read(p, n)))
            d = e["ses"].pedido
            if d is not None:
                e["ses"].pedido = None
                capt["datos"], capt["n"] = bytes(d.datos), d.muestras
                d.estado, d.texto = sesion.HECHO, texto.strip()
                e["sal"] += e["ses"].latido() + e["ses"].resultado(d)
            return n

        def recibir(_, p, n, *a):
            k = min(n, len(e["sal"]), 37)
            u.mem_write(p, e["sal"][:k]); e["sal"] = e["sal"][k:]
            return k

        def mic(_, p, n, *a):
            k = min(n, len(x) - e["mic"], 200)
            u.mem_write(p, x[e["mic"]:e["mic"] + k].tobytes()); e["mic"] += k
            return k

        def azar(_, p, n, *a):
            e["azar"] += 1
            u.mem_write(p, (e["azar"].to_bytes(4, "little") * 4)[:n])

        self.ops = {0: abrir, 1: lambda *a: 1, 2: mandar, 3: recibir, 4: lambda *a: 0, 5: lambda *a: 0, 6: mic,
                    7: lambda *a: 0, 8: lambda *a: e["t"], 9: azar}
        c, ops, cfg, ring = RAM, RAM + 0x4000, RAM + 0x4100, RAM + 0x5000
        u.mem_write(ops, struct.pack("<10I", *(GANCHO + 16 * i + 1 for i in range(10))))
        u.mem_write(cfg, ID + PSK + bytes([1, 4]) + b"es" + struct.pack("<II", 0, 0))
        self.llamar("vd_init", c, ops, 0, cfg, ring, 0x8000)
        self.vigilar()
        self.assertEqual(self.llamar("vd_start", c) & 0xFF, 1)
        for paso in range(4000):
            e["t"] = (e["t"] + 60) & 0xFFFFFFFF
            self.llamar("vd_step", c)
            if e["mic"] >= len(x):
                self.llamar("vd_stop", c)
            est = self.llamar("vd_state", c) & 0xFF
            if est in (4, 5):
                break
        self.assertEqual(est, 4, (est, self.llamar("vd_error", c) & 0xFF, e["con"]))
        self.assertEqual((e["con"], cortes), (5, []), "sobrevive a los 4 cortes")
        t = self.llamar("vd_text", c, ring - 16)
        n, = struct.unpack("<I", u.mem_read(ring - 16, 4))
        self.assertEqual(bytes(u.mem_read(t, 2 * n)).decode("utf-16-le"), texto.strip())
        ref = np.zeros(len(x) // 2 + 1, np.uint8)
        L = comun.biblioteca()
        import ctypes
        L.t_adpcm_cod(x.ctypes.data_as(ctypes.c_void_p), len(x), ref.ctypes.data_as(ctypes.c_void_p))
        self.assertEqual(capt["n"], len(x))
        self.assertEqual(capt["datos"], ref.tobytes(), "ARM y PC producen exactamente los mismos bytes")
        self.assertEqual(self.mal, [], "accesos desalineados")
        type(self).pila, type(self).revisados = self.pila_usada(), len(self.vistos)
        self.assertGreater(self.revisados, 200)
        self.assertLess(self.pila, 1024)

    def test_costo_de_cpu(self):
        """Instrucciones por segundo de audio (16 kHz): cifrar 8 registros de 1 KB y codificar 16000 muestras."""
        cont = [0]
        self.u.hook_add(UC_HOOK_CODE, lambda *a: cont.__setitem__(0, cont[0] + 1), begin=BASE, end=BASE + 0x10000)
        self.llamar("vd_aead_cifrar", RAM, RAM + 64, RAM + 96, 2, RAM + 256, 1024, RAM + 2048)
        cif, cont[0] = cont[0], 0
        self.u.mem_write(RAM + 0x4000, comun.voz_falsa(0.02).tobytes())
        self.llamar("t_adpcm_cod", RAM + 0x4000, 320, RAM + 0x5000)
        type(self).mips = (cif * 8 + cont[0] * 50 + 8000 * 45) / 1e6
        self.assertLess(self.mips, 20)

    @classmethod
    def tearDownClass(cls):
        t = subprocess.run(["size", *(str(cls.d / f"{f}.o") for f in ("vd_client", "vd_crypto", "vd_adpcm"))], capture_output=True, text=True).stdout
        print(f"\n{t}pila maxima medida: {getattr(cls, 'pila', '?')} B | {getattr(cls, 'revisados', 0)} de {len(cls.acc)} instrucciones de memoria ejecutadas y revisadas | {getattr(cls, 'mips', 0):.1f} millones de instrucciones por segundo de audio")


if __name__ == "__main__":
    unittest.main()
