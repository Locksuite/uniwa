"""Small firmware navigation helpers (Thumb-2, capstone + numpy). Read-only analysis."""
import struct, re, sys, os, pickle
import tempfile
import numpy as np
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB

# index caches live in the OS temp dir so this file can be copied anywhere without clutter
CACHE_DIR = os.path.join(tempfile.gettempdir(), 'v2000_fwlib_cache')
os.makedirs(CACHE_DIR, exist_ok=True)

try:
    sys.stdout.reconfigure(encoding='utf-8', errors='replace')
except Exception:
    pass

B = r'C:\V2000\99_NO_FLASHEAR_DESARROLLO'
SP = os.path.dirname(os.path.abspath(__file__))
U_BASE = 0x88000000
K_BASE = 0x80a05e00

PATHS = {
    'u5': B + r'\scratch\fw_b28b\EXEC_USER_IMAGE.bin',
    'u9': B + r'\scratch\fw_kosher\EXEC_USER_IMAGE.bin',
    'u1': B + r'\v2000_kosher_build\out_fw\EXEC_USER_IMAGE.bin',
    'k5': B + r'\scratch\fw_b28b\EXEC_KERNEL_IMAGE.bin',
    'k9': B + r'\scratch\fw_kosher\EXEC_KERNEL_IMAGE.bin',
    'r5': B + r'\scratch\fw_b28b\mmi_res_240X320.bin',
    'r9': B + r'\scratch\fw_kosher\mmi_res_240X320.bin',
    'r1': B + r'\v2000_kosher_build\out_fw\mmi_res_240X320.bin',
}

md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)
md.detail = False


class Img:
    def __init__(self, key, base=None):
        self.key = key
        self.d = open(PATHS[key], 'rb').read()
        self.base = base if base is not None else (U_BASE if key.startswith('u') else K_BASE)
        self.end = self.base + len(self.d)
        self._bl = None

    def inside(self, va):
        return self.base <= va < self.end

    def u32(self, va):
        return struct.unpack_from('<I', self.d, va - self.base)[0]

    def u16(self, va):
        return struct.unpack_from('<H', self.d, va - self.base)[0]

    def u8(self, va):
        return self.d[va - self.base]

    def cstr(self, va, n=96):
        if not self.inside(va):
            return None
        o = va - self.base
        s = self.d[o:o + n].split(b'\x00')[0]
        if len(s) >= 3 and all(32 <= c < 127 for c in s):
            return s.decode()
        return None

    def wstr(self, va, n=64):
        if not self.inside(va):
            return None
        o = va - self.base
        raw = self.d[o:o + n * 2]
        out = []
        for i in range(0, len(raw) - 1, 2):
            c = struct.unpack_from('<H', raw, i)[0]
            if c == 0:
                break
            out.append(chr(c))
        s = ''.join(out)
        return s if len(s) >= 2 else None

    def find_all(self, pat, start=0):
        res = []
        pos = start
        while True:
            i = self.d.find(pat, pos)
            if i < 0:
                break
            res.append(self.base + i)
            pos = i + 1
        return res

    # ---------- branch scanning ----------
    def build_bl_index(self):
        if self._bl is not None:
            return self._bl
        cache = os.path.join(CACHE_DIR, 'bl_%s.pkl' % self.key)
        if os.path.exists(cache):
            self._bl = pickle.load(open(cache, 'rb'))
            return self._bl
        n = len(self.d) // 2
        hw = np.frombuffer(self.d[:n * 2], dtype='<u2').astype(np.int64)
        h1 = hw[:-1]
        h2 = hw[1:]
        m = ((h1 & 0xF800) == 0xF000) & ((h2 & 0xC000) == 0x8000 | False)
        # BL: hw2 bits 15:14 = 11, bit12 = 1 -> (hw2 & 0xD000)==0xD000; B.W: (hw2 & 0xD000)==0x9000
        isbl = ((h1 & 0xF800) == 0xF000) & ((h2 & 0xD000) == 0xD000)
        isbw = ((h1 & 0xF800) == 0xF000) & ((h2 & 0xD000) == 0x9000)
        idx = np.nonzero(isbl | isbw)[0]
        S = (h1[idx] >> 10) & 1
        J1 = (h2[idx] >> 13) & 1
        J2 = (h2[idx] >> 11) & 1
        I1 = (~(J1 ^ S)) & 1
        I2 = (~(J2 ^ S)) & 1
        val = (S << 24) | (I1 << 23) | (I2 << 22) | ((h1[idx] & 0x3FF) << 12) | ((h2[idx] & 0x7FF) << 1)
        val = np.where(S == 1, val - (1 << 25), val)
        src = self.base + idx * 2
        tgt = src + 4 + val
        kind = np.where(isbl[idx], 1, 0)
        res = {}
        for s_, t_, k_ in zip(src.tolist(), tgt.tolist(), kind.tolist()):
            res.setdefault(t_, []).append((s_, 'BL' if k_ else 'B.W'))
        self._bl = res
        pickle.dump(res, open(cache, 'wb'))
        return res

    def callers(self, target_va):
        t = target_va & ~1
        return self.build_bl_index().get(t, [])

    # ---------- function boundaries ----------
    def func_start(self, va, max_back=0x1000):
        """Heuristic: walk backwards to a 'push {..., lr}' (Thumb-1 b5xx / b4xx+bd? or push.w e92d)."""
        o = va - self.base
        lo = max(0, o - max_back)
        for p in range(o & ~1, lo, -2):
            h = struct.unpack_from('<H', self.d, p)[0]
            if (h & 0xFF00) == 0xB500:  # push {.., lr}
                return self.base + p
            if h == 0xE92D:
                h2 = struct.unpack_from('<H', self.d, p + 2)[0]
                if h2 & 0x4000:
                    return self.base + p
        return None

    # ---------- disassembly ----------
    def dis(self, va, nbytes=0x80, names=None, out=None, stop_at_ret=False):
        names = names or {}
        o = va - self.base
        code = self.d[o:o + nbytes]
        lines = []
        for insn in md.disasm(code, va):
            extra = ''
            op = insn.op_str
            if insn.mnemonic.startswith('ldr') and '[pc,' in op:
                try:
                    imm = int(op.split('#')[1].split(']')[0], 0)
                    pva = ((insn.address + 4) & ~3) + imm
                    if self.inside(pva):
                        val = self.u32(pva)
                        extra = '  ; =0x%08x' % val
                        s = self.cstr(val) if self.inside(val) else None
                        if s:
                            extra += " '%s'" % s
                except Exception:
                    pass
            elif insn.mnemonic == 'adr':
                try:
                    imm = int(op.split('#')[1], 0)
                    pva = ((insn.address + 4) & ~3) + imm
                    s = self.cstr(pva)
                    extra = '  ; ->0x%08x' % pva + (" '%s'" % s if s else '')
                except Exception:
                    pass
            elif insn.mnemonic in ('bl', 'b.w', 'blx', 'b'):
                try:
                    t = int(op.replace('#', ''), 0)
                    nm = names.get(t) or names.get(t | 1)
                    if nm:
                        extra = '  ; ' + nm
                except Exception:
                    pass
            lines.append('  0x%08x: %-8s %s%s' % (insn.address, insn.mnemonic, op, extra))
            if stop_at_ret and ((insn.mnemonic == 'pop' and 'pc' in op) or (insn.mnemonic == 'bx' and op == 'lr')):
                break
        text = '\n'.join(lines)
        if out is None:
            print(text)
        return text

    def func(self, va, maxbytes=0x400, names=None):
        """Disassemble from va until a return (best effort)."""
        return self.dis(va, maxbytes, names=names, stop_at_ret=True)

    def xrefs_to_string(self, s):
        """Find references to string s (bytes) via literal pool words; return list of (string_va, [ref_sites])."""
        out = []
        for sva in self.find_all(s):
            # string must start at beginning of a C-string
            if sva - self.base > 0 and self.d[sva - self.base - 1] != 0:
                continue
            pat = struct.pack('<I', sva)
            refs = self.find_all(pat)
            out.append((sva, refs))
        return out

    def users_of_literal(self, pool_va, back=0x400):
        """Find ldr/adr instructions that load from literal pool word at pool_va (search window before it)."""
        users = []
        start = max(self.base + 0x200, pool_va - back)
        for va in range(start & ~1, pool_va, 2):
            h = self.u16(va)
            if (h & 0xF800) == 0x4800:  # ldr rX,[pc,#imm8*4]
                tgt = ((va + 4) & ~3) + (h & 0xFF) * 4
                if tgt == pool_va:
                    users.append(va)
            elif (h & 0xFF7F) == 0xF85F:  # ldr.w rX,[pc,#imm12]
                h2 = self.u16(va + 2)
                imm = h2 & 0xFFF
                base = (va + 4) & ~3
                tgt = base + imm if (h & 0x80) else base - imm
                if tgt == pool_va:
                    users.append(va)
            elif (h & 0xF800) == 0xA000:  # adr
                tgt = ((va + 4) & ~3) + (h & 0xFF) * 4
                if tgt == pool_va:
                    users.append(va)
        return users
