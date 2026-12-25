#!/usr/bin/env python3
"""Porta direcciones de una imagen MOCOR (UMS9117) a otra por firma enmascarada.

Uso tipico (V05 -> V09):
  python portar_api_v05_v09.py --src-user V05/EXEC_USER_IMAGE.bin --src-kernel V05/EXEC_KERNEL_IMAGE.bin \
      --dst-user V09/EXEC_USER_IMAGE.bin --dst-kernel V09/EXEC_KERNEL_IMAGE.bin \
      --proyecto ../v2000_sms_v2 --json mapa_v05_v09.json [--dst-stock-end 0x88D46F00] [--validar conocidas.json]

Solo stdlib + capstone (capstone se usa para el control final de cada par). No ejecuta ni modifica nada.

Metodos independientes por direccion:
  firma     bytes de la funcion con BL/B.W, LDR literal, ADR y MOVW/MOVT enmascarados; tiene que ser UNICA en destino.
  llamadas  se ubican por firma los sitios que la llaman (o que la guardan como puntero) y se lee a donde apuntan.
  veneer    veneer ARM `ldr pc,[pc,#-4]`: se porta su destino de kernel por firma y se busca el veneer que apunta ahi.
  thunk     funcion minima que solo salta (b.w X): se porta X y se busca el thunk de destino que salta ahi.
  tabla     puntero guardado en una tabla de datos: se ubica por los 16 bytes previos (unicos) y se lee el puntero.
  literal   (RAM/datos) se ubican por firma los LDR literal que la cargan y se lee el literal del destino.
Confianza: alta = dos metodos coinciden, 3+ votos unanimes o firma unica que coincide en 128 B o mas; media = un solo metodo sin contradiccion;
rechazada = ambigua o con metodos que se contradicen. Nunca se elige "la mas parecida".
"""
from __future__ import annotations

import argparse
import collections
import json
import re
import struct
import sys
from pathlib import Path

from capstone import CS_ARCH_ARM, CS_MODE_THUMB, Cs

USER_BASE = 0x88000000
KERNEL_BASE = 0x80A05E00
MAX_SITES = 24        # sitios de llamada / literales a probar por direccion
MIN_SIG = 20          # bytes minimos de firma (sin contar los enmascarados: ver MIN_FIXED)
MIN_FIXED = 14        # bytes NO enmascarados minimos para aceptar una firma


def u16(d: bytes, o: int) -> int:
    return d[o] | (d[o + 1] << 8)


def u32(d: bytes, o: int) -> int:
    return struct.unpack_from("<I", d, o)[0]


def is32(h: int) -> bool:
    return (h >> 11) in (0x1D, 0x1E, 0x1F)


def branch_target(h1: int, h2: int, va: int) -> int:
    """Destino de BL (T1), BLX (T2) o B.W (T4)."""
    s, j1, j2 = (h1 >> 10) & 1, (h2 >> 13) & 1, (h2 >> 11) & 1
    i1, i2 = 1 - (j1 ^ s), 1 - (j2 ^ s)
    imm = (s << 24) | (i1 << 23) | (i2 << 22) | ((h1 & 0x3FF) << 12) | ((h2 & 0x7FF) << 1)
    if s:
        imm -= 1 << 25
    pc = va + 4
    if (h2 & 0xD000) == 0xC000:  # BLX: destino ARM alineado a 4
        pc &= ~3
        imm &= ~3
    return (pc + imm) & 0xFFFFFFFF


def ins_mask(d: bytes, o: int) -> tuple[int, bytes, str]:
    """(largo, mascara de bits a comparar, tipo) de la instruccion Thumb en o."""
    h = u16(d, o)
    if not is32(h):
        if (h & 0xF800) == 0x4800:
            return 2, b"\x00\xff", "ldrlit"
        if (h & 0xF800) == 0xA000:
            return 2, b"\x00\xff", "adr"
        return 2, b"\xff\xff", ""
    h2 = u16(d, o + 2)
    if (h & 0xF800) == 0xF000 and (h2 & 0x8000):
        k = h2 & 0xD000
        if k in (0xD000, 0xC000):
            # BL y BLX se comparan como lo mismo: un destino puede pasar de Thumb directo a veneer
            return 4, b"\x00\xf8\x00\xc0", "bl"
        if k == 0x9000:
            return 4, b"\x00\xf8\x00\xd0", "bw"
    if (h & 0xFF7F) == 0xF85F or (h & 0xFE7F) == 0xF81F or (h & 0xFE7F) == 0xF91F or (h & 0xFE5F) == 0xE85F:
        return 4, b"\x7f\xff\x00\xf0", "ldrlit.w"
    if (h & 0xFBFF) in (0xF20F, 0xF2AF) and not h2 & 0x8000:
        return 4, b"\x0f\xf0\x00\x0f", "adr.w"
    if (h & 0xFB70) == 0xF240 and not h2 & 0x8000:
        return 4, b"\xf0\xfb\x00\x8f", "movw/movt"
    return 4, b"\xff\xff\xff\xff", ""


class Image:
    def __init__(self, path: Path, base: int):
        self.d = path.read_bytes()
        self.base = base
        self.end = base + len(self.d)
        self._bl: dict[int, list[tuple[int, str]]] | None = None

    def has(self, va: int) -> bool:
        return self.base <= va < self.end

    def o(self, va: int) -> int:
        return va - self.base

    def branches(self) -> dict[int, list[tuple[int, str]]]:
        """destino -> [(va del BL/BLX/B.W, tipo)] para toda la imagen (barrido por halfword)."""
        if self._bl is None:
            self._bl = collections.defaultdict(list)
            d, base = self.d, self.base
            for m in re.finditer(rb"(?s)(?=[\x00-\xff][\xf0-\xf7][\x00-\xff][\x90-\x9f\xb0-\xff])", d):
                o = m.start()
                if o & 1:
                    continue
                h2 = d[o + 2] | (d[o + 3] << 8)
                k = h2 & 0xD000
                if k == 0x8000:
                    continue
                t = branch_target(d[o] | (d[o + 1] << 8), h2, base + o)
                self._bl[t].append((base + o, "bw" if k == 0x9000 else "bl"))
        return self._bl


def signature(img: Image, va: int, nbytes: int) -> tuple[bytes, bytes, list[tuple[int, str]]]:
    d, o0 = img.d, img.o(va)
    o, mask, refs = o0, bytearray(), []
    while o - o0 < nbytes and o + 4 <= len(d):
        n, mk, kind = ins_mask(d, o)
        if kind:
            refs.append((o - o0, kind))
        mask += mk
        o += n
    pat = bytes(b & m for b, m in zip(d[o0:o], mask))
    return pat, bytes(mask), refs


def find_masked(img: Image, pat: bytes, mask: bytes, limit: int = 3) -> list[int]:
    best, i, n = (0, 0), 0, len(pat)
    while i < n:
        if mask[i] != 0xFF:
            i += 1
            continue
        j = i
        while j < n and mask[j] == 0xFF:
            j += 1
        if j - i > best[1] - best[0]:
            best = (i, j)
        i = j
    a, b = best
    if b - a < 4:
        return []
    needle, d, out, p = pat[a:b], img.d, [], -1
    pi, mi = int.from_bytes(pat, "little"), int.from_bytes(mask, "little")
    while True:
        p = d.find(needle, p + 1)
        if p < 0:
            return out
        s = p - a
        if s < 0 or s & 1 or s + n > len(d):
            continue
        if int.from_bytes(d[s:s + n], "little") & mi == pi:
            out.append(img.base + s)
            if len(out) >= limit:
                return out


def aligned_back(img: Image, va: int, back: int) -> int | None:
    """Inicio de instruccion a ~back bytes antes de va cuyo barrido lineal cae exacto en va."""
    for st in range(va - back, va, 2):
        if st < img.base:
            continue
        o, end = img.o(st), img.o(va)
        while o < end:
            o += 4 if is32(u16(img.d, o)) else 2
        if o == end:
            return st
    return None


def match_site(src: Image, dst: Image, va: int) -> tuple[int | None, str]:
    """Ubica en dst el punto de codigo va de src (no hace falta que sea inicio de funcion)."""
    saw_multi = False
    for back, fwd in ((0, 32), (0, 64), (24, 24), (24, 64), (64, 32), (64, 96), (0, 160), (128, 32), (128, 128), (0, 24)):
        st = va if back == 0 else aligned_back(src, va, back)
        if st is None:
            continue
        pat, mask, _ = signature(src, st, (va - st) + fwd)
        if sum(1 for m in mask if m == 0xFF) < MIN_FIXED or len(pat) < MIN_SIG:
            continue
        r = find_masked(dst, pat, mask)
        if len(r) == 1:
            return r[0] + (va - st), f"{len(pat)}B(-{va - st}/+{len(pat) - (va - st)})"
        saw_multi |= len(r) > 1
    return None, "ambigua" if saw_multi else "sin coincidencia"


def func_signature(src: Image, dst: Image, va: int) -> dict:
    """Firma desde el inicio de la funcion, creciendo hasta ser unica; despues la estira para medir cuanto coincide."""
    for n in (24, 32, 48, 64, 96, 128, 192, 256):
        pat, mask, _ = signature(src, va, n)
        if sum(1 for m in mask if m == 0xFF) < MIN_FIXED:
            continue
        r = find_masked(dst, pat, mask)
        if not r:
            return {"estado": "sin coincidencia", "bytes": len(pat)}
        if len(r) == 1:
            lo = len(pat)
            for m2 in (64, 128, 256, 512):
                p2, k2, _ = signature(src, va, m2)
                o = dst.o(r[0])
                if len(p2) > lo and all((a & k) == b for a, k, b in zip(dst.d[o:o + len(p2)], k2, p2)):
                    lo = len(p2)
            return {"estado": "unica", "va": r[0], "bytes": len(pat), "coincide_hasta": lo}
    return {"estado": "ambigua", "candidatos": [hex(x) for x in r]}


def ends_within(img: Image, va: int, n: int) -> bool:
    """True si la funcion termina (bx lr / pop {..,pc} / b.w) dentro de n bytes sin saltos internos mas alla."""
    o, end, far = img.o(va), img.o(va) + n, 0
    while o < end:
        h = u16(img.d, o)
        here = o + 2
        if is32(h):
            h2 = u16(img.d, o + 2)
            here = o + 4
            if o >= far and ((h == 0xE8BD and h2 & 0x8000) or ((h & 0xF800) == 0xF000 and (h2 & 0xD000) == 0x9000)):
                return here <= end
        elif (h & 0xF000) == 0xD000 and (h & 0xF00) < 0xE00:
            off = h & 0xFF
            far = max(far, o + 4 + 2 * (off - 256 if off & 0x80 else off))
        elif (h & 0xF500) == 0xB100:  # cbz/cbnz
            far = max(far, o + 4 + (((h >> 9) & 1) << 6 | ((h >> 3) & 0x1F) << 1))
        elif o >= far and (h == 0x4770 or (h & 0xFF00) == 0xBD00):
            return True
        o = here
    return False


def hooked_signature(src: Image, dst: Image, va: int, stock_end: int) -> int | None:
    """La ROM destino piso la entrada con un B.W a su payload: busca el resto del cuerpo (desde +4..+8)."""
    o = va
    while o - va < 4:
        o += 4 if is32(u16(src.d, src.o(o))) else 2
    for n in (28, 40, 64, 96, 128):
        pat, mask, _ = signature(src, o, n)
        if sum(1 for m in mask if m == 0xFF) < MIN_FIXED:
            continue
        r = find_masked(dst, pat, mask)
        if not r:
            return None
        if len(r) == 1:
            e = r[0] - (o - va)
            h1, h2 = u16(dst.d, dst.o(e)), u16(dst.d, dst.o(e) + 2)
            if (h1 & 0xF800) == 0xF000 and (h2 & 0xD000) == 0x9000 and branch_target(h1, h2, e) >= stock_end:
                return e
            return None
    return None


def literal_sites(img: Image, value: int) -> list[tuple[int, int]]:
    """[(va de la instruccion LDR literal, va del literal)] que cargan value."""
    d, out, p, needle = img.d, [], -1, struct.pack("<I", value & 0xFFFFFFFF)
    while (p := d.find(needle, p + 1)) >= 0:
        if (img.base + p) & 3:
            continue
        L = img.base + p
        for back in range(4, 4096, 2):
            va = L - back
            if va < img.base:
                break
            h = u16(d, img.o(va))
            if (h & 0xF800) == 0x4800 and back <= 1026:
                if ((va + 4) & ~3) + 4 * (h & 0xFF) == L:
                    out.append((va, L))
            elif h == 0xF8DF and ((va + 4) & ~3) + (u16(d, img.o(va) + 2) & 0xFFF) == L:
                out.append((va, L))
    return out


def read_literal(img: Image, va: int) -> int | None:
    h = u16(img.d, img.o(va))
    if (h & 0xF800) == 0x4800:
        L = ((va + 4) & ~3) + 4 * (h & 0xFF)
    elif h == 0xF8DF:
        L = ((va + 4) & ~3) + (u16(img.d, img.o(va) + 2) & 0xFFF)
    else:
        return None
    return u32(img.d, img.o(L)) if img.has(L + 3) else None


def vote_calls(src: Image, dst: Image, target: int) -> tuple[collections.Counter, int]:
    votes, tried = collections.Counter(), 0
    sites = src.branches().get(target, [])
    sites = sorted(sites, key=lambda s: s[1] != "bl")[: MAX_SITES * 3]
    for va, _kind in sites:
        if tried >= MAX_SITES:
            break
        # descartar halfwords de datos: el barrido previo tiene que caer en la instruccion
        if aligned_back(src, va, 24) is None:
            continue
        tried += 1
        r, _ = match_site(src, dst, va)
        if r is None:
            continue
        h1, h2 = u16(dst.d, dst.o(r)), u16(dst.d, dst.o(r) + 2)
        if (h1 & 0xF800) == 0xF000 and (h2 & 0x9000) == 0x9000 or (h2 & 0xD000) == 0xC000:
            votes[branch_target(h1, h2, r)] += 1
    return votes, tried


def vote_literals(src: Image, dst: Image, value: int) -> tuple[collections.Counter, int]:
    votes, tried = collections.Counter(), 0
    for va, _L in literal_sites(src, value)[: MAX_SITES * 2]:
        if tried >= MAX_SITES:
            break
        tried += 1
        r, _ = match_site(src, dst, va)
        if r is None:
            continue
        v = read_literal(dst, r)
        if v is not None:
            votes[v] += 1
    return votes, tried


def vote_tables(src: Image, dst: Image, ptr: int) -> collections.Counter:
    votes, p, needle = collections.Counter(), -1, struct.pack("<I", ptr)
    while (p := src.d.find(needle, p + 1)) >= 0:
        ctx = src.d[p - 16:p]
        if p & 3 or len(set(ctx)) < 5:
            continue
        q = dst.d.find(ctx)
        if q >= 0 and dst.d.find(ctx, q + 1) < 0 and src.d.find(ctx) == p - 16 and src.d.find(ctx, p - 15) < 0:
            votes[u32(dst.d, q + 16)] += 1
    return votes


def match_around(src: Image, dst: Image, va: int, n: int = 8) -> int | None:
    """Sitio cuyos propios bytes cambiaron en destino (parcheados): contexto de antes y de despues, por separado."""
    got = set()
    for back in (32, 48, 96):
        st = aligned_back(src, va, back)
        if st is None:
            continue
        pat, mask, _ = signature(src, st, va - st)
        f = find_masked(dst, pat, mask) if sum(m == 0xFF for m in mask) >= MIN_FIXED else []
        if len(f) == 1:
            got.add(f[0] + va - st)
            break
    o = va
    while o - va < n:
        o += 4 if is32(u16(src.d, src.o(o))) else 2
    for fwd in (32, 48, 96):
        pat, mask, _ = signature(src, o, fwd)
        f = find_masked(dst, pat, mask) if sum(m == 0xFF for m in mask) >= MIN_FIXED else []
        if len(f) == 1:
            got.add(f[0] - (o - va))
            break
    return got.pop() if len(got) == 1 else None


def veneer_map(img: Image) -> dict[int, list[int]]:
    out, p, d = collections.defaultdict(list), -1, img.d
    while (p := d.find(b"\x04\xf0\x1f\xe5", p + 1)) >= 0:
        if p & 3 == 0:
            out[u32(d, p + 4)].append(img.base + p)
    return out


def is_veneer(img: Image, va: int) -> bool:
    return va & 3 == 0 and img.d[img.o(va):img.o(va) + 4] == b"\x04\xf0\x1f\xe5"


class Porter:
    def __init__(self, a):
        self.su, self.sk = Image(a.src_user, USER_BASE), Image(a.src_kernel, KERNEL_BASE)
        self.du, self.dk = Image(a.dst_user, USER_BASE), Image(a.dst_kernel, KERNEL_BASE)
        self.dst_ven = veneer_map(self.du)
        self.stock_end = a.dst_stock_end or self.du.end
        self.cs = Cs(CS_ARCH_ARM, CS_MODE_THUMB)

    def decide(self, votes: list[tuple[str, int, int]], notes: list[str]) -> dict:
        """votes: (metodo, va, peso)."""
        tot, meths = collections.Counter(), collections.defaultdict(set)
        for m, va, w in votes:
            tot[va] += w
            meths[va].add(m)
        if not tot:
            return {"confianza": "no encontrada", "notas": notes}
        (best, w), rest = tot.most_common(1)[0], sum(tot.values())
        res = {"va": f"0x{best:08X}", "metodos": sorted(meths[best]), "votos": f"{w}/{rest}", "notas": notes}
        if len(tot) > 1:
            res["otras"] = {f"0x{v:08X}": [n, sorted(meths[v])] for v, n in tot.items() if v != best}
            strong_other = any(meths[v] & {"firma", "firma_sin_entrada", "veneer"} or n >= 2 for v, n in tot.items() if v != best)
            if strong_other or w < 4 * (rest - w):
                res["confianza"] = "rechazada"
                return res
        res["confianza"] = "alta" if len(meths[best]) >= 2 or w >= 3 else "media"
        return res

    def port_thunk(self, va: int) -> int | None:
        o = va
        for _ in range(3):
            h1 = u16(self.su.d, self.su.o(o))
            h2 = u16(self.su.d, self.su.o(o) + 2)
            if (h1 & 0xF800) == 0xF000 and (h2 & 0xD000) == 0x9000:
                break
            if is32(h1) or (h1 & 0xF000) in (0xD000, 0xE000) or h1 == 0x4770:
                return None
            o += 2
        else:
            return None
        t = self.port_user_code(branch_target(h1, h2, o), depth=1)
        if t.get("confianza") != "alta":
            return None
        pre_p, pre_m, _ = signature(self.su, va, o - va) if o > va else (b"", b"", [])
        cand = []
        for q, k in self.du.branches().get(int(t["va"], 16), []):
            st = q - (o - va)
            seg = self.du.d[self.du.o(st):self.du.o(q)]
            if k != "bw" or bytes(a & b for a, b in zip(seg, pre_m)) != pre_p:
                continue
            # los thunks vienen en bloque: el vecino tambien tiene que saltar al equivalente portado
            for s_n, d_n in ((o + 4, q + 4), (va - 4, st - 4)):
                a1, a2 = u16(self.su.d, self.su.o(s_n)), u16(self.su.d, self.su.o(s_n) + 2)
                b1, b2 = u16(self.du.d, self.du.o(d_n)), u16(self.du.d, self.du.o(d_n) + 2)
                if any((x & 0xF800) != 0xF000 or (y & 0xD000) != 0x9000 for x, y in ((a1, a2), (b1, b2))):
                    continue
                w = self.port_user_code(branch_target(a1, a2, s_n), depth=1)
                if w.get("confianza") in ("alta", "media") and int(w["va"], 16) == branch_target(b1, b2, d_n):
                    cand.append(st)
                    break
        return cand[0] if len(cand) == 1 else None

    def port_user_code(self, raw: int, depth: int = 0) -> dict:
        thumb, va = raw & 1, raw & ~1
        votes, notes = [], []
        if is_veneer(self.su, va):
            k5 = u32(self.su.d, self.su.o(va) + 4)
            fs = func_signature(self.sk, self.dk, k5 & ~1) if self.sk.has(k5) else {"estado": "destino fuera de kernel"}
            if fs["estado"] != "unica" and self.sk.has(k5):
                kv, kt = vote_calls(self.sk, self.dk, k5 & ~1)
                if kv and kv.most_common(1)[0][1] >= 2 and len(kv) == 1:
                    fs = {"estado": "unica", "va": next(iter(kv)), "por": f"llamadas en kernel {sum(kv.values())}/{kt}"}
            if fs["estado"] == "unica":
                vs = self.dst_ven.get(fs["va"] | (k5 & 1), [])
                notes.append(f"kernel 0x{k5:08X} -> 0x{fs['va'] | (k5 & 1):08X}")
                if len(vs) == 1:
                    votes.append(("veneer", vs[0], 2))
                else:
                    notes.append(f"{len(vs)} veneers apuntan ahi: {[hex(x) for x in vs]}")
            else:
                notes.append(f"destino kernel 0x{k5:08X}: {fs['estado']}")
        else:
            fs = func_signature(self.su, self.du, va)
            hk = hooked_signature(self.su, self.du, va, self.stock_end)
            if fs["estado"] == "unica" and (fs["coincide_hasta"] >= 48 or ends_within(self.su, va, fs["coincide_hasta"])):
                votes.append(("firma", fs["va"], 3 if fs["coincide_hasta"] >= 128 else 2))
                notes.append(f"firma {fs['bytes']}B unica, coincide hasta {fs['coincide_hasta']}B")
            elif fs["estado"] == "unica":
                notes.append(f"firma debil (solo {fs['coincide_hasta']}B y la funcion sigue), no vota: 0x{fs['va']:08X}")
            elif hk is None:
                notes.append(f"firma: {fs['estado']}")
            if hk is not None:
                votes.append(("firma_sin_entrada", hk, 2))
                notes.append("en destino la entrada esta pisada por un hook de esa ROM; el cuerpo coincide")
            else:
                notes.append(f"firma: {fs['estado']}")
        cv, tried = vote_calls(self.su, self.du, va)
        for t in [t for t in cv if t >= self.stock_end]:
            notes.append(f"{cv.pop(t)} llamada(s) redirigidas por esa ROM a 0x{t:08X}, no votan")
        for t, n in cv.items():
            votes.append(("llamadas", t, n))
        lv, ltried = vote_literals(self.su, self.du, va | thumb)
        for t, n in lv.items():
            if self.du.has(t) and (t & 1) == thumb:
                votes.append(("puntero", t & ~1, n))
        for t, n in vote_tables(self.su, self.du, raw).items():
            if self.du.has(t) and (t & 1) == thumb:
                if t >= self.stock_end:
                    notes.append(f"la tabla de esa ROM apunta a su payload 0x{t:08X}, no vota")
                else:
                    votes.append(("tabla", t & ~1, 2 * n))
        if votes and not is_veneer(self.su, va) and fs["estado"] == "unica" and not any(v[0] == "firma" for v in votes):
            if fs["va"] == collections.Counter({t: 0 for _, t, _ in votes} | dict(cv)).most_common(1)[0][0]:
                votes.append(("firma_corta", fs["va"], 1))  # sola no alcanza, pero coincide con los llamadores
        if depth == 0 and not is_veneer(self.su, va):
            th = self.port_thunk(va)
            if th is not None:
                votes.append(("thunk", th, 2))
        notes.append(f"sitios probados: {tried} llamadas, {ltried} punteros")
        if not votes and not thumb:  # cadena de texto usada como dato
            z = self.su.d.find(b"\0", self.su.o(va))
            txt = self.su.d[self.su.o(va):z]
            if 6 <= len(txt) < 120 and all(32 <= c < 127 for c in txt):
                hits = [m.start() + self.du.base for m in re.finditer(re.escape(txt + b"\0"), self.du.d)]
                if hits:
                    return {"va": f"0x{hits[0]:08X}", "confianza": "alta", "metodos": ["cadena"], "texto": txt.decode(),
                            "notas": [f"{len(hits)} copias iguales de la cadena en destino, sirve cualquiera"]}
        res = self.decide(votes, notes)
        if "va" in res:
            v = int(res["va"], 16)
            if v >= self.stock_end:
                res["confianza"] = "rechazada"
                res["notas"].append("apunta a codigo agregado por la ROM destino (hook), no a la funcion stock")
            if thumb:
                res["va_llamada"] = f"0x{v | 1:08X}"
                res["primera_instr"] = self.first(self.su, va) + "  |  " + self.first(self.du, v)
        return res

    def first(self, img: Image, va: int) -> str:
        i = next(self.cs.disasm(img.d[img.o(va):img.o(va) + 4], va), None)
        return f"{i.mnemonic} {i.op_str}" if i else "?"

    def port_site(self, va: int) -> dict:
        """Punto interno de una funcion (parche/hook)."""
        r, how = match_site(self.su, self.du, va)
        if r is None:
            r = match_around(self.su, self.du, va)
            how = "los bytes del sitio cambiaron en destino (posible parche de esa ROM); ubicado por el contexto"
            if r is not None:
                n = 8
                return {"va": f"0x{r:08X}", "confianza": "media", "metodos": ["contexto"], "notas": [how],
                        "bytes_src": self.su.d[self.su.o(va):self.su.o(va) + n].hex(), "bytes_dst": self.du.d[self.du.o(r):self.du.o(r) + n].hex()}
            how = "sin coincidencia"
        if r is None:
            return {"confianza": "no encontrada", "notas": [how]}
        n = 8
        same = self.su.d[self.su.o(va):self.su.o(va) + n] == self.du.d[self.du.o(r):self.du.o(r) + n]
        return {"va": f"0x{r:08X}", "confianza": "alta" if same else "media", "metodos": ["firma"], "notas": [how],
                "bytes_src": self.su.d[self.su.o(va):self.su.o(va) + n].hex(), "bytes_dst": self.du.d[self.du.o(r):self.du.o(r) + n].hex()}

    def port_ram(self, val: int, parents: list[int]) -> dict:
        v, tried = vote_literals(self.su, self.du, val)
        votes = [("literal", t, n) for t, n in v.items() if (t >> 24) == (val >> 24)]
        res = self.decide(votes, [f"literales probados: {tried}"])
        if "va" not in res:  # sin literal propio: base conocida + desplazamiento
            for b in parents:
                pv = self.port_ram(b, [])
                if pv.get("confianza") == "alta":
                    return {"va": f"0x{int(pv['va'], 16) + val - b:08X}", "confianza": "media", "metodos": ["base+offset"],
                            "notas": [f"0x{b:08X} -> {pv['va']} (+0x{val - b:X}); supone que el struct no cambio de forma"]}
        return res


def strip_comments(t: str) -> str:
    return re.sub(r"//[^\n]*|/\*.*?\*/", " ", t, flags=re.S)


def collect(proj: Path) -> dict:
    sdk_txt = strip_comments((proj / "include" / "v2000_sdk.h").read_text(encoding="utf-8", errors="replace"))
    macros = {m[1]: int(m[2], 16) for m in re.finditer(r"#define\s+(sdk_\w+)\s+\(\(.*?\)\s*(0x[0-9a-fA-F]{8})u?\)", sdk_txt)}
    files = [*sorted((proj / "src").glob("*.c")), *sorted((proj / "apps").rglob("*.c")), *sorted((proj / "include").glob("*.h"))]
    body = {f: strip_comments(f.read_text(encoding="utf-8", errors="replace")) for f in files}
    code = "\n".join(t for f, t in body.items() if f.name != "v2000_sdk.h")
    inline = "\n".join(l for l in sdk_txt.splitlines() if not re.match(r"\s*#define\s+sdk_\w+\s+\(\(", l))
    used = {n: a for n, a in macros.items() if re.search(rf"\b{n}\b", code) or re.search(rf"\b{n}\b", inline)}
    known = set(macros.values())
    raw, ram = {}, {}
    for f, t in body.items():
        for m in re.finditer(r"0x8([18])[0-9a-fA-F]{6}(?![0-9a-fA-F])", t):
            v = int(m[0], 16)
            if v in known or 0x88D24000 <= v:
                continue
            (raw if m[1] == "8" else ram).setdefault(v, set()).add(f.name)
    b = (proj / "build_v2000_sms_v2.py").read_text(encoding="utf-8", errors="replace")
    hooks = {}
    for m in re.finditer(r"(?:apply_patch|patch_hex|patch_code)\(\s*(0x88[0-9a-fA-F]{6})\s*,.*", b):
        lab = re.findall(r'"([^"]*)"', m[0])
        hooks[int(m[1], 16)] = lab[-1] if lab else ""
    return {"sdk_todas": macros, "sdk_usadas": used, "crudas": raw, "ram": ram, "hooks": hooks}


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    for n in ("src-user", "src-kernel", "dst-user", "dst-kernel"):
        ap.add_argument(f"--{n}", type=Path, required=True)
    ap.add_argument("--proyecto", type=Path, help="carpeta tipo v2000_sms_v2 de donde sacar las direcciones")
    ap.add_argument("--addr", action="append", default=[], type=lambda x: int(x, 0), help="direccion suelta (repetible)")
    ap.add_argument("--ram", action="append", default=[], type=lambda x: int(x, 0), help="RAM/dato extra (repetible)")
    ap.add_argument("--dst-stock-end", type=lambda x: int(x, 0), help="fin del codigo stock en destino (lo que sigue es payload ajeno)")
    ap.add_argument("--validar", type=Path, help='JSON {"nombre": ["0xV05","0xV09"], ...} con pares ya conocidos')
    ap.add_argument("--todas", action="store_true", help="portar todas las macros sdk_, no solo las usadas")
    ap.add_argument("--json", type=Path)
    a = ap.parse_args()
    P = Porter(a)
    out: dict = {"sdk": {}, "crudas": {}, "ram": {}, "hooks": {}, "sueltas": {}}

    if a.proyecto:
        c = collect(a.proyecto)
        for n, v in sorted((c["sdk_todas"] if a.todas else c["sdk_usadas"]).items()):
            out["sdk"][n] = {"src": f"0x{v:08X}", **P.port_user_code(v)}
        for v, fs in sorted(c["crudas"].items()):
            out["crudas"][f"0x{v:08X}"] = {"en": sorted(fs), **P.port_user_code(v)}
        bases = [x for x in c["ram"]]
        for v, fs in sorted(c["ram"].items()):
            parents = sorted((b for b in bases if 0 < v - b < 0x1000), reverse=True)
            out["ram"][f"0x{v:08X}"] = {"en": sorted(fs), **P.port_ram(v, parents)}
        for v, lab in sorted(c["hooks"].items()):
            out["hooks"][f"0x{v:08X}"] = {"que": lab, **P.port_site(v)}
    for v in a.addr:
        out["sueltas"][f"0x{v:08X}"] = P.port_user_code(v)
    for v in a.ram:
        out["ram"][f"0x{v:08X}"] = P.port_ram(v, [])

    for sec, items in out.items():
        if not items:
            continue
        cnt = collections.Counter(r["confianza"] for r in items.values())
        print(f"\n== {sec}: {len(items)} -> {dict(cnt)}")
        for n, r in items.items():
            print(f"  {n:34s} {r.get('src', ''):11s} {r.get('va', '-'):11s} {r['confianza']:14s} {'+'.join(r.get('metodos', []))} {r.get('votos', '')}")

    bad = 0
    if a.validar:
        ref = json.loads(a.validar.read_text(encoding="utf-8"))
        print(f"\n== validacion contra {len(ref)} pares conocidos")
        val = {}
        for n, (s, d) in ref.items():
            sv, dv = int(s, 16), int(d, 16)
            r = P.port_user_code(sv) if (sv >> 24) == 0x88 else P.port_ram(sv, [])
            if r.get("confianza") in ("no encontrada", "rechazada") and (sv >> 24) == 0x88:
                r2 = P.port_site(sv & ~1)
                r = r2 if "va" in r2 else r
            got = int(r["va"], 16) if "va" in r else None
            ok = got is not None and got & ~1 == dv & ~1
            wrong = got is not None and not ok and r["confianza"] != "rechazada"
            bad += wrong
            val[n] = {"src": s, "conocida": d, "obtenida": r.get("va"), "confianza": r["confianza"], "ok": ok}
            print(f"  {'OK  ' if ok else 'MAL ' if wrong else '--- '} {n:34s} {s} -> {r.get('va', '-')} (conocida {d}) {r['confianza']}")
        out["validacion"] = val
        print(f"  correctas {sum(v['ok'] for v in val.values())}/{len(val)}, equivocadas {bad}")
    if a.json:
        a.json.write_text(json.dumps(out, ensure_ascii=False, indent=1) + "\n", encoding="utf-8")
        print(f"\nEscrito {a.json}")
    return 1 if bad else 0


if __name__ == "__main__":
    raise SystemExit(main())
