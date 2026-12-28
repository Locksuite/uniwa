"""Genera la capa SDK del simulador host a partir de include/v2000_sdk.h.

Cada `#define sdk_X ((RET (*)(ARGS))0xADDR)` se redirige a `host_X(ARGS)`.
Las APIs que host_sdk.c no implementa quedan como stubs debiles que abortan
con "API Stock no simulada", asi ninguna llamada inesperada pasa inadvertida.
"""
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
SDK = HERE.parent / "include" / "v2000_sdk.h"
OUT = HERE / "gen"

DEF_RE = re.compile(r"^#define\s+(sdk_\w+)\s+\(\((.+?)\s*\(\s*\*\s*\)\s*\((.*)\)\)\s*0x[0-9a-fA-F]+u?\)")


def split_args(args: str):
    out, depth, cur = [], 0, ""
    for ch in args:
        if ch == "(":
            depth += 1
        elif ch == ")":
            depth -= 1
        if ch == "," and depth == 0:
            out.append(cur.strip())
            cur = ""
        else:
            cur += ch
    if cur.strip():
        out.append(cur.strip())
    return out


def name_args(args):
    named = []
    for i, a in enumerate(args):
        if a in ("void", ""):
            continue
        if a == "...":
            named.append("...")
            continue
        if "(*" in a:  # puntero a funcion: (void (*cb)(void *)) o sin nombre
            if re.search(r"\(\*\s*\w+\s*\)", a):
                named.append(a)
            else:
                named.append(a.replace("(*)", f"(*a{i})", 1))
            continue
        m = re.match(r"^(.*?[\s\*])(\w+)$", a)
        if m and m.group(2) not in ("char", "int", "uint8", "uint16", "uint32", "int32", "wchar", "void") \
                and not m.group(1).strip().endswith("struct"):
            named.append(a)
        else:
            named.append(f"{a} a{i}")
    return named


def main():
    OUT.mkdir(exist_ok=True)
    hdr = ["/* GENERADO por gen_host_sdk.py - no editar */", "#ifndef HOST_SDK_OVERRIDE_H",
           "#define HOST_SDK_OVERRIDE_H", ""]
    stubs = ["/* GENERADO por gen_host_sdk.py - stubs debiles: abortan si la UI llama una API no simulada */",
             '#include "sms_v2.h"', "void host_unsimulated(const char *name);", ""]
    n = 0
    for ln in SDK.read_text(encoding="utf-8").splitlines():
        m = DEF_RE.match(ln.strip())
        if not m:
            continue
        name, ret, args = m.group(1), m.group(2).strip(), m.group(3)
        hname = "host_" + name[4:]
        a = name_args(split_args(args))
        proto = f"{ret} {hname}({', '.join(a) if a else 'void'})"
        hdr += [f"#undef {name}", f"#define {name} {hname}", proto + ";"]
        body = f'host_unsimulated("{name}");'
        if ret != "void":
            body += f" return ({ret})0;"
        stubs.append(f"__attribute__((weak)) {proto} {{ {body} }}")
        n += 1
    hdr += ["", "#endif"]
    (OUT / "host_sdk_override.h").write_text("\n".join(hdr) + "\n", encoding="utf-8")
    (OUT / "host_sdk_stubs.c").write_text("\n".join(stubs) + "\n", encoding="utf-8")
    print(f"{n} APIs Stock redirigidas")


if __name__ == "__main__":
    sys.exit(main())
