import struct
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB

with open('scratch/fw_b28b/EXEC_USER_IMAGE.bin', 'rb') as f:
    u = f.read()

U_BASE = 0x88000000
md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)

def read_pool_at_ldr(va, imm):
    pool_va = ((va + 4) & ~3) + imm
    return struct.unpack_from('<I', u, pool_va - U_BASE)[0]

def disasm_fn(va_thumb, length=120):
    addr = va_thumb & ~1
    off = addr - U_BASE
    print(f"--- Function at 0x{addr:08x} (file 0x{off:06x}) ---")
    for insn in md.disasm(u[off:off+length], addr):
        extra = ""
        if insn.mnemonic.startswith('ldr') and '[pc,' in insn.op_str:
            try:
                imm = int(insn.op_str.split('#')[1].split(']')[0], 0)
                val = read_pool_at_ldr(insn.address, imm)
                extra = f" ; =0x{val:08x} ({val})"
            except Exception:
                pass
        print(f"  0x{insn.address:08x} (0x{insn.address-U_BASE:06x}): {insn.mnemonic:<10} {insn.op_str}{extra}")
        if insn.mnemonic in ('bx', 'pop') and ('lr' in insn.op_str or 'pc' in insn.op_str):
            if insn.address > addr + 4:
                break

cb1 = read_pool_at_ldr(0x885e81d6, 0x2b8)
cb2 = read_pool_at_ldr(0x885e81dc, 0x2b4)
cb3 = read_pool_at_ldr(0x885e81e2, 0x2b4)
cb4 = read_pool_at_ldr(0x885e81e8, 0x2b0)
g_sms = read_pool_at_ldr(0x885e81be, 0xa8)
print(f"g_mmisms_global = 0x{g_sms:08x} (size = 0x2704 = {0x2704} bytes)")
print(f"CB1 (Read/Write?): 0x{cb1:08x}")
print(f"CB2 (Read/Write?): 0x{cb2:08x}")
print(f"CB3 (SetMaxNVSms): 0x{cb3:08x}")
print(f"CB4 (Del/Other):   0x{cb4:08x}")

print("\n=== CB3 (SetMaxNVSmsNumFunc) ===")
disasm_fn(cb3, 100)
print("\n=== CB1 ===")
disasm_fn(cb1, 140)
print("\n=== CB2 ===")
disasm_fn(cb2, 140)
print("\n=== CB4 ===")
disasm_fn(cb4, 140)
