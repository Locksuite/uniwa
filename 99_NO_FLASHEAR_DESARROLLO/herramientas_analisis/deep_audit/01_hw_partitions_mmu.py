"""Phase 1 (Complete): Hardware, NAND partition tables (FDL2 V05 vs V09), RAM map, MMU XN/AP & Cache Sync, Backup Integrity.
Read-only analysis. Output written to logs/01_hw_partitions_mmu.txt"""
import os, sys, struct, re, hashlib

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from fwlib import Img, U_BASE, K_BASE, md
from capstone import Cs, CS_ARCH_ARM, CS_MODE_ARM

md_arm = Cs(CS_ARCH_ARM, CS_MODE_ARM)

B = r'C:\V2000\99_NO_FLASHEAR_DESARROLLO'
FW5 = B + r'\scratch\fw_b28b'
FW9 = B + r'\scratch\fw_kosher'
BK = r'C:\V2000\03_MI_BACKUP_CELULAR'
OUT = B + r'\v2000_kosher_build\out_fw'

PART_NAMES = {
    0x00000001: 'BOOT0 (SPL)',
    0x00000002: 'BOOT1 (Bootloader)',
    0x00000003: 'KERNEL_IMG',
    0x00000004: 'USER_IMG',
    0x00000008: 'FS (Internal FAT/SFS)',
    0x10000001: 'NV_FIX (Factory NV)',
    0x10000002: 'PHASE_CHECK',
    0x10000003: 'RUN_NV',
    0x10000004: 'MMI_RES',
    0x10000005: 'LTE_DSP',
    0x10000006: 'GSM_DSP',
    0x10000007: 'HIDDEN_DISK_C',
    0x1000000f: 'PROTECT_NV',
    0x10000012: 'PRODNV/MISC?',
    0x10000013: 'CM4CODE',
    0x10000018: 'CM4CODE_AB',
    0x10000019: 'DELTA_NV',
    0x1000001a: 'USER_NV (SMS/User)',
}


def dis_arm_range(img, start_va, end_va):
    off = start_va - img.base
    ln = end_va - start_va
    for insn in md_arm.disasm(img.d[off:off+ln], start_va):
        extra = ''
        if '[pc,' in insn.op_str:
            try:
                imm = int(insn.op_str.split('#')[1].split(']')[0], 0)
                pva = ((insn.address + 8) & ~3) + imm
                if img.inside(pva):
                    v = img.u32(pva)
                    extra = f'  ; =0x{v:08x}'
                    s = img.cstr(v, 48)
                    if s:
                        extra += f' "{s}"'
            except Exception:
                pass
        print(f'  0x{insn.address:08x}: {insn.mnemonic:<8s} {insn.op_str}{extra}')


def audit_fdl2_partitions():
    print('=' * 100)
    print('1) BOOTLOADER & FDL2 PARTITION TABLES (V05 vs V09)')
    for fname in ('fdl1.bin', 'fdl2.bin', 'boot0.bin', 'boot1.bin'):
        d5 = open(os.path.join(FW5, fname), 'rb').read()
        d9 = open(os.path.join(FW9, fname), 'rb').read()
        print(f'  {fname:<10s}: V05={len(d5):6d}B ({hashlib.sha256(d5).hexdigest()[:12]}) | '
              f'V09={len(d9):6d}B ({hashlib.sha256(d9).hexdigest()[:12]}) | diff={len(d9)-len(d5):+d}B')

    for tag, fw, ptr_off in [('V05', FW5, 0xf2f0), ('V09', FW9, 0xf408)]:
        d = open(os.path.join(fw, 'fdl2.bin'), 'rb').read()
        print(f'\n--- FDL2 {tag} Partition Selector @0x{ptr_off:x} ---')
        for k in range(3):
            blk_sz, pva = struct.unpack_from('<II', d, ptr_off + k * 8)
            off = pva - 0x80100000
            cnt = struct.unpack_from('<I', d, off)[0]
            print(f'  [Table blk_sz={blk_sz//1024}KB] @0x{off:x} (VA=0x{pva:08x}) count={cnt}:')
            for i in range(cnt):
                pid, attr, start_b, size_b = struct.unpack_from('<4I', d, off + 4 + i * 16)
                name = PART_NAMES.get(pid, f'UNK_0x{pid:08x}')
                if size_b == 0xFFFFFFFF:
                    sz_str = 'REMAINDER_OF_NAND'
                else:
                    kb = size_b * (blk_sz // 1024)
                    sz_str = f'{size_b:4d} blk = {kb:6d} KB ({kb/1024:6.2f} MiB)'
                print(f'    [{i:2d}] 0x{pid:08x} ({name:<22s}) attr=0x{attr:04x} start={start_b:4d} {sz_str}')


def audit_ram_and_mmu():
    print('\n' + '=' * 100)
    print('2) MMU PAGE TABLE SETUP, XN/AP ATTRIBUTES, CACHE SYNC & RAM MAP')
    k5 = Img('k5')
    u5 = Img('u5')

    print('\n--- A) 0x80cfb57c (MMU descriptor writer called from 0x80cfb99e & 0x80cfb940) ---')
    k5.dis(0x80cfb560, 0x1e0)

    print('\n--- B) 0x80cfb940..0x80cfbd00 (MMU init / region mapping loop) ---')
    k5.dis(0x80cfbb70, 0x160)

    # Check 0x80c48b10..0x80c48cb0 (mem_prod.c) and look for static table initializing 0x817001e0 in k5!
    print('\n--- C) mem_prod.c @0x80c48b10..0x80c48cc0 ---')
    k5.dis(0x80c48be0, 0xd0)

    # Find references to 0x817001e0 or 0x81700000 in k5!
    for ptr in (0x817001e0, 0x81700000):
        hits = k5.find_all(struct.pack('<I', ptr))
        print(f'\nRefs to 0x{ptr:08x} in kernel: {[hex(x) for x in hits[:16]]}')

    # Check if 0x817001e0 is in .data copy table or built dynamically!
    # Look for 0x80020000 / 0x80448000 / 0x88000000 / 0x83000000 in k5 data tables (e.g. near 0x814ce9fc)
    print('\n--- D) Kernel global RAM pointers & region tables near 0x80c48c80 / 0x814ce9f0 / 0x80a06200 ---')
    for base_va, count in [(0x80c48c60, 24), (0x814ce9e0, 16)]:
        for i in range(count):
            va = base_va + i * 4
            if k5.inside(va + 4):
                v = k5.u32(va)
                s = k5.cstr(v, 48)
                print(f'  0x{va:08x}: 0x{v:08x}' + (f' "{s}"' if s else ''))

    # Search for static MMU mem_region table (tuples of [vaddr, paddr/len, ...] containing 0x80000000 or 0x88000000 and 0x03000000/0x04000000)
    print('\n--- E) Searching kernel for static MMU/RAM region struct containing 0x88000000 ---')
    for h in k5.find_all(struct.pack('<I', 0x88000000)):
        # Print 24 bytes around it if it looks like a table (aligned to 4)
        if (h % 4) == 0:
            vals = [k5.u32(h - 8 + j * 4) for j in range(10) if k5.inside(h - 8 + j * 4 + 4)]
            # Filter out literal pools inside code by checking if nearby words are also small ints (0..8) or 0x0xxxxxxx sizes
            if any(x in (1, 2, 3, 4, 5, 6, 7) for x in vals) and any((x & 0xFFF00000) in (0x01000000, 0x02000000, 0x03000000, 0x04000000, 0x80000000) for x in vals):
                print(f'  Candidate @0x{h:08x}: ' + ' '.join(f'{x:08x}' for x in vals))

    # Also check ALL User->Kernel veneers around 0x8809da7c (cache sync) & SCI_ALLOCA
    print('\n--- F) User->Kernel Cache & Alloc veneers ---')
    for off in range(0x200, len(u5.d) - 8, 4):
        w0, w1 = struct.unpack_from('<II', u5.d, off)
        if w0 == 0xe51ff004 and (0x80cf0000 <= w1 <= 0x80d00000 or 0x814cc000 <= w1 <= 0x814cd000 or 0x810e3500 <= w1 <= 0x810e3800):
            print(f'  User 0x{u5.base+off:08x} -> Kernel 0x{w1:08x}')


def audit_backup_and_hdrs():
    print('\n' + '=' * 100)
    print('3) BACKUP & DHTB INTEGRITY SUMMARY')
    for bname, spath in [
        ('kernel_COM11.bin', FW5 + r'\EXEC_KERNEL_IMAGE.bin'),
        ('userimg_COM11.bin', FW5 + r'\EXEC_USER_IMAGE.bin'),
        ('mmires_COM11.bin', FW5 + r'\mmi_res_240X320.bin'),
    ]:
        b = open(os.path.join(BK, bname), 'rb').read()
        s = open(spath, 'rb').read()
        print(f'  {bname:<20s}: dump_sz={len(b):10,d}B | stock_sz={len(s):10,d}B | free_in_dump={len(b)-len(s):8,d}B | match={b[:len(s)]==s}')
    for nvf in ('nv_full_COM11.bin', 'nv_imei_cali_COM11.bin', 'phasecheck_COM11.bin'):
        d = open(os.path.join(BK, nvf), 'rb').read()
        print(f'  {nvf:<22s}: size={len(d):7,d}B (0x{len(d):x}) sha256={hashlib.sha256(d).hexdigest()[:12]} (private data omitted)')


if __name__ == '__main__':
    audit_fdl2_partitions()
    audit_ram_and_mmu()
    audit_backup_and_hdrs()
