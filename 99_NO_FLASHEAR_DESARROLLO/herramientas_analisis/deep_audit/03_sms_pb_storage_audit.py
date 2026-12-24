"""Phase 3: Phonebook / Contacts (mmipb_*, mmivcard.c), Deep SMS V1 Audit (kosher_ar.c vs stock), and SFS Filesystem (SFS_* / D:\\ & E:\\).
Read-only analysis. Run: python -I 03_sms_pb_storage_audit.py > logs/03_sms_pb_storage.txt"""
import os, sys, struct, re, collections
sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from fwlib import Img, U_BASE

u5 = Img('u5')
k5 = Img('k5')


def dump_section(title):
    print('\n' + '=' * 100)
    print(title)


def audit_phonebook():
    dump_section('1) PHONEBOOK / CONTACTS AUDIT (mmipb_* & mmivcard.c)')
    pb_strings = collections.OrderedDict()
    rx = re.compile(rb'[\x20-\x7e]{4,100}')
    for m in rx.finditer(u5.d):
        s = m.group(0).decode('latin1')
        if any(k in s.lower() for k in ('mmipb', 'pb_', 'vcard', 'contact_max', 'nv_contact', 'pb_nv', 'max_record')):
            if len(s) < 95 and s not in pb_strings:
                pb_strings[s] = u5.base + m.start()

    print(f'  Found {len(pb_strings)} distinct MMIPB/vCard strings. Key matches:')
    shown = 0
    for s, va in pb_strings.items():
        if any(k in s.lower() for k in ('max', 'nv', 'read', 'write', 'save', 'count', 'num', 'vcard', 'file', 'sfs', 'storage', 'full', 'cap', 'search', 'import', 'export', 'group', 'photo', 'ring', 'birth', 'email')):
            print(f'    0x{va:08x}: {s}')
            shown += 1
            if shown >= 70:
                break

    # Search for phonebook storage NV IDs / SFS paths
    print('\n  --- Phonebook NV/File Storage Strings ---')
    for m in re.finditer(rb'(?:[\x20-\x7e]\x00){4,50}', u5.d):
        s = m.group(0).decode('utf-16le', 'replace')
        if any(k in s.lower() for k in ('pb', 'contact', 'vcard', '.vcf', 'phonebook')):
            print(f'    UTF16 @0x{u5.base+m.start():08x}: {s!r}')

    # Trace callers/code around mmipb_storage.c / mmipb_mem.c / mmipb_interface.c
    print('\n  --- Tracing mmipb_storage.c / mmipb_datalist.c / mmipb_mem.c ---')
    for mod in (b'mmipb_storage.c', b'mmipb_datalist.c', b'mmipb_mem.c', b'mmipb_interface.c', b'mmivcard.c'):
        xr = u5.xrefs_to_string(mod)
        print(f'  {mod.decode():<20s}: {[(hex(a), [hex(r) for r in rs[:6]]) for a, rs in xr]}')
        for a, rs in xr:
            for r in rs[:2]:
                for u in u5.users_of_literal(r, 0x300)[:2]:
                    fs = u5.func_start(u)
                    print(f'     used@0x{u:08x} func=0x{fs:08x}' if fs else f'     used@0x{u:08x}')

    # Search for constants like 500 (0x1f4), 1000 (0x3e8), 2000 (0x7d0) near mmipb code!
    # Also search for `MMIPB_NV_` strings
    for m in re.finditer(rb'MMIPB_[A-Z0-9_]{3,50}', u5.d):
        s = m.group(0).decode('latin1')
        if any(k in s for k in ('MAX', 'NV', 'NUM', 'SIZE', 'VCARD', 'SEARCH', 'ADD', 'SAVE', 'READ', 'WRITE')):
            print(f'    sym @0x{u5.base+m.start():08x}: {s}')


def audit_sms_v1_and_entrypoints():
    dump_section('2) DEEP SMS AUDIT (kosher_ar.c state_is_unread, Entry Points, Full-Text & Delete/MarkRead APIs)')

    # Disassemble stock functions that check unread / folder / icon in MMISMS
    for va, desc in [
        (0x88b3d24c, 'MMISMS_GetIconByOrder (0x88b3d24c)'),
        (0x885c779c, 'SMS state/unread check region (0x885c7780..0x885c7820)'),
        (0x8838c13c, 'SMS state/unread check 2 (0x8838c120..0x8838c1b0)'),
        (0x8838b124, 'MMISMS_EnterMessageBoxWin (0x8838b124)'),
        (0x8836f6d2, 'MMIAPISMS_EnterSmsMainMenu (0x8836f6d2)'),
    ]:
        print(f'\n  --- {desc} ---')
        u5.dis(va & ~1, 0x90)

    # Find callers of EnterSmsMainMenu (0x8836f6d2) and EnterMessageBoxWin (0x8838b124)
    print('\n  --- ALL SMS Entry Point Callers ---')
    for va, lbl in [
        (0x8836f6d2, 'EnterSmsMainMenu'),
        (0x8838b124, 'EnterMessageBoxWin'),
        (0x88b72ce6, 'MMISMS_EnterSMSMainMenuWin'),
        (0x88389410, 'MMISMS_Reply'),
        (0x88390930, 'MMISMS_OpenShowMsg'),
        (0x883909ac, 'MMISMS_OpenShowChatSmsWin'),
    ]:
        cs = u5.callers(va)
        print(f'  {lbl:<28s} (0x{va:08x}): {len(cs)} callers -> {[hex(x[0]) for x in cs[:12]]}')

    # Search for MMISMS APIs for: Delete, SetStatus/MarkRead, ReadContent, SendSms, NewSmsInd/Popup, Idle shortcut
    print('\n  --- Locating SMS Delete, MarkRead, Multi-part Read & NewSMS Notification APIs ---')
    for m in re.finditer(rb'MMI(?:API)?SMS_[A-Za-z0-9_]{3,50}', u5.d):
        s = m.group(0).decode('latin1')
        if any(k in s.lower() for k in ('delete', 'read', 'status', 'update', 'send', 'chat', 'new', 'box', 'entry', 'write', 'edit', 'save', 'long', 'concat')):
            sva = u5.base + m.start()
            # Only print unique names
            print(f'    0x{sva:08x}: {s}')


def audit_sfs_filesystem():
    dump_section('3) SFS FILESYSTEM & STORAGE APIs (D:\\ Internal & E:\\ microSD)')
    # Search for SFS_ and MMIAPIFMM_ strings in u5 and k5
    for img, nm in ((u5, 'USER'), (k5, 'KERNEL')):
        sfs_hits = collections.OrderedDict()
        for m in re.finditer(rb'(?:SFS|MMIFILE|MMIAPIFMM)_[A-Za-z0-9_]{2,40}', img.d):
            s = m.group(0).decode('latin1')
            if s not in sfs_hits:
                sfs_hits[s] = img.base + m.start()
        print(f'  [{nm}] SFS/MMIFILE/MMIAPIFMM strings ({len(sfs_hits)}):')
        for s, va in list(sfs_hits.items())[:60]:
            print(f'    0x{va:08x}: {s}')

    # Find User->Kernel veneers or Thumb functions for SFS_CreateFile, SFS_ReadFile, SFS_WriteFile, SFS_CloseFile, SFS_GetFileSize, SFS_DeleteFile, SFS_FindFirstFile
    print('\n  --- Locating exact VAs of SFS_* functions ---')
    for fn_str in (b'SFS_CreateFile', b'SFS_ReadFile', b'SFS_WriteFile', b'SFS_CloseFile', b'SFS_DeleteFile', b'SFS_GetFileSize', b'SFS_FindFirstFile', b'SFS_CreateDirectory'):
        hits = u5.find_all(fn_str)
        # Check kernel too
        khits = k5.find_all(fn_str)
        print(f'  {fn_str.decode():<22s}: U_hits={len(hits)} {[hex(h) for h in hits[:3]]} | K_hits={len(khits)} {[hex(h) for h in khits[:3]]}')
        for h in hits[:2]:
            off = h - u5.base
            while off > 0 and u5.d[off-1] != 0:
                off -= 1
            sva = u5.base + off
            refs = u5.find_all(struct.pack('<I', sva))
            for r in refs[:1]:
                for u in u5.users_of_literal(r, 0x350)[:1]:
                    fs = u5.func_start(u)
                    print(f'    U literal->0x{u:08x} func=0x{fs:08x}' if fs else f'    U literal->0x{u:08x}')

    # Check drive letters D:\ and E:\ in UTF-16LE in user image
    print('\n  --- Drive letters & system paths in USER image (UTF-16LE) ---')
    paths = set()
    for m in re.finditer(rb'(?:[C-Fc-f]\x00:\x00\\\x00(?:[\x20-\x7e]\x00){2,40})', u5.d):
        s = m.group(0).decode('utf-16le', 'ignore')
        if s not in paths:
            paths.add(s)
    for p in sorted(paths)[:45]:
        print(f'    {p!r}')


if __name__ == '__main__':
    audit_phonebook()
    audit_sms_v1_and_entrypoints()
    audit_sfs_filesystem()
