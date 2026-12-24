"""Phase 2: Connectivity Audit (Wi-Fi verification, 4G PDP/Sockets/HTTP2/TLS ciphers, Bluetooth SPP/OBEX/BLE, USB/AT).
Read-only analysis. Run: python -I 02_connectivity_audit.py > logs/02_connectivity.txt"""
import os, sys, struct, re, collections
sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from fwlib import Img, U_BASE, K_BASE

u5 = Img('u5')
k5 = Img('k5')
r5 = Img('r5', 0)


def dump_section(title):
    print('\n' + '=' * 100)
    print(title)


def check_wifi():
    dump_section('1) DEFINITIVE WI-FI AUDIT (HARDWARE/DRIVER ABSENCE)')
    umods = [m.group(0)[:-1].decode() for m in re.finditer(rb'[A-Za-z0-9_]{2,50}\.c\x00', u5.d)]
    kmods = [m.group(0)[:-1].decode() for m in re.finditer(rb'[A-Za-z0-9_]{2,50}\.c\x00', k5.d)]
    w_u = sorted(set(m for m in umods if re.search(r'wifi|wlan|marlin|80211|wpa|uwe', m, re.I)))
    w_k = sorted(set(m for m in kmods if re.search(r'wifi|wlan|marlin|80211|wpa|uwe', m, re.I)))
    print(f'  Wi-Fi .c modules in User={len(w_u)} {w_u} | Kernel={len(w_k)} {w_k}')

    for s in (b'MMIENG_UITESTWIFI_WIN_ID', b'MMIENG_WIFI_IPERF_WIN_ID', b'HCI_Write_Marlin_Module_Enable', b'+VOWIFIEN', b'WIFIPARAM'):
        xr = u5.xrefs_to_string(s)
        print(f'  String {s.decode()!r}: hits={[(hex(sva), [hex(r) for r in refs]) for sva, refs in xr]}')
        for sva, refs in xr:
            for r in refs[:2]:
                # Find any nearby code referencing r
                pass


def check_net_pdp_sockets_http_tls():
    dump_section('2) 4G LTE: PDP, SOCKETS, HTTP/2 & TLS/MATRIXSSL AUDIT')

    # Search for key function names or debug strings inside net/http/ssl/pdp modules
    topics = {
        'PDP (mmipdp_api.c)': rb'MMIAPIPDP_[A-Za-z0-9_]{2,40}|MMIPDP_[A-Za-z0-9_]{2,40}',
        'TCPIP / Sockets': rb'sci_sock_[a-z0-9_]+|TCPIP_[A-Za-z0-9_]+|nettrans_[a-z0-9_]+|gethostbyname|async_gethostbyname',
        'HTTP / HTTP2': rb'HTTP_[A-Za-z0-9_]+|nghttp2_[a-z0-9_]+',
        'TLS / MatrixSSL / CipherSuites': rb'TLS_[A-Z0-9_]{5,}|SSL_[A-Z0-9_]{4,}|ECDHE|CHACHA20|AES_128_GCM|AES_256_GCM|AES_128_CBC|SHA256|SHA384|TLSv1|SSLv3|server_name|SNI|ALPN|matrixssl|MatrixSSL',
    }
    for name, pat in topics.items():
        rx = re.compile(pat)
        hits = collections.OrderedDict()
        for m in rx.finditer(u5.d):
            s = m.group(0).decode('latin1', 'ignore')
            if s not in hits:
                # expand to full null-terminated string
                st = m.start()
                while st > 0 and 32 <= u5.d[st - 1] < 127:
                    st -= 1
                en = m.end()
                while en < len(u5.d) and 32 <= u5.d[en] < 127:
                    en += 1
                full = u5.d[st:en].decode('latin1', 'ignore')
                if len(full) <= 120:
                    hits[full] = u5.base + st
        print(f'\n  --- {name} ({len(hits)} unique strings) ---')
        for full, va in list(hits.items())[:50]:
            print(f'    0x{va:08x}: {full}')

    # Specifically inspect cipherSuite.c / ssl_api.c / tls.c for compiled TLS versions & cipher IDs!
    print('\n  --- Deep Scan of MatrixSSL / TLS Version & Cipher Suite IDs ---')
    for mod in (b'cipherSuite.c', b'tls.c', b'ssl_api.c', b'ssl_handshake.c', b'matrixssl.c', b'nghttp2_callbacks.c'):
        xr = u5.xrefs_to_string(mod)
        print(f'  Module {mod.decode()}: xrefs={[(hex(a), [hex(r) for r in rs[:6]]) for a, rs in xr]}')

    # Search for common IANA TLS cipher suite table or version constants in MatrixSSL (big-endian or little-endian u16/u32):
    # e.g. 0x002f (TLS_RSA_WITH_AES_128_CBC_SHA), 0x0035 (AES_256_CBC_SHA), 0x003c (AES_128_CBC_SHA256),
    # 0x009c (RSA_AES_128_GCM_SHA256), 0xc02f (ECDHE_RSA_AES_128_GCM_SHA256), 0xc030 (ECDHE_RSA_AES_256_GCM_SHA384),
    # 0xc013 (ECDHE_RSA_AES_128_CBC_SHA), 0xcca8 (ECDHE_RSA_CHACHA20_POLY1305)
    # Check strings mentioning ECDHE, ECDSA, GCM, TLS 1.2, TLS 1.3, x509, sha256 across u5!
    print('\n  --- TLS Capabilities & Strings in u5 ---')
    tls_rx = re.compile(rb'[\x20-\x7e]{4,100}')
    interesting = []
    for m in tls_rx.finditer(u5.d):
        s = m.group(0).decode('latin1')
        if any(k in s.lower() for k in ('tls1', 'tlsv1', 'tls 1', 'sslv3', 'ssl3', 'matrixssl', 'cipher', 'ecdhe', 'ecdsa', 'secp256', 'p-256', 'curve', 'gcm', 'chacha', 'sni', 'server_name', 'alpn', 'nghttp2')):
            if len(s) < 95:
                interesting.append((u5.base + m.start(), s))
    seen = set()
    for va, s in interesting:
        if s not in seen:
            seen.add(s)
            print(f'    0x{va:08x}: {s}')
            if len(seen) >= 70:
                break

    # Locate MMIAPIPDP_Active and socket functions by finding literal pool refs to key strings
    print('\n  --- Locating PDP / Socket / HTTP API function addresses ---')
    # Check callers of 0x88b093fe (MMIAPIPDP_Active)
    print('  Callers of MMIAPIPDP_Active (0x88b093fe):', [hex(x[0]) for x in u5.callers(0x88b093fe)[:15]])
    for key_str in (
        b'MMIAPIPDP_Active', b'MMIAPIPDP_Deactive', b'sci_sock_connect', b'sci_sock_socket',
        b'sci_sock_send', b'sci_sock_recv', b'sci_async_gethostbyname', b'HTTP_InitRequest',
        b'HTTP_GetRequest', b'HTTP_PostRequest', b'SSL_Create', b'SSL_Connect',
    ):
        hits = u5.find_all(key_str)
        if hits:
            print(f'  {key_str.decode():<26s}: {len(hits)} hits -> first {[hex(h) for h in hits[:4]]}')
        # Find where first hit is referenced
        for h in hits[:2]:
            # Backtrack to null start
            off = h - u5.base
            while off > 0 and u5.d[off - 1] != 0:
                off -= 1
            sva = u5.base + off
            refs = u5.find_all(struct.pack('<I', sva))
            if refs:
                print(f'     full={u5.cstr(sva)!r} refs={[hex(r) for r in refs[:4]]}')
                for r in refs[:1]:
                    users = u5.users_of_literal(r, 0x300)
                    for u in users[:1]:
                        fs = u5.func_start(u)
                        print(f'     -> used at 0x{u:08x} in func_start=0x{fs:08x}' if fs else f'     -> used at 0x{u:08x}')


def check_bluetooth():
    dump_section('3) BLUETOOTH STACK AUDIT (Classic SPP / OBEX / OPP / A2DP / HFP vs BLE/GATT)')
    bt_strings = collections.OrderedDict()
    rx = re.compile(rb'[\x20-\x7e]{4,100}')
    for m in rx.finditer(u5.d):
        s = m.group(0).decode('latin1')
        if any(k in s.lower() for k in ('rdabt', 'bt_spp', 'spp_', 'obex', 'opp_', 'gatt', 'ble_', 'le_', 'a2dp', 'hfp', 'avrcp', 'mmibt_')):
            if any(k in s.lower() for k in ('spp', 'obex', 'opp', 'gatt', 'ble', 'rdabt_spp', 'mmibt', 'sdp', 'rfcomm')):
                if len(s) < 95 and s not in bt_strings:
                    bt_strings[s] = u5.base + m.start()

    print(f'  Found {len(bt_strings)} distinct BT SPP/OBEX/BLE/RFCOMM strings. First 65:')
    for s, va in list(bt_strings.items())[:65]:
        print(f'    0x{va:08x}: {s}')

    # Specifically check for GATT / BLE support!
    gatt_hits = [s for s in bt_strings if 'gatt' in s.lower() or 'ble_' in s.lower()]
    print(f'\n  BLE/GATT specific matches ({len(gatt_hits)}):', gatt_hits[:20])

    # Trace rdabt_spp.c functions
    print('\n  --- Tracing rdabt_spp.c & SPP API functions ---')
    for sva, refs in u5.xrefs_to_string(b'rdabt_spp.c'):
        print(f'  rdabt_spp.c @0x{sva:08x}, literal refs={[hex(r) for r in refs[:10]]}')
        for r in refs[:4]:
            for u in u5.users_of_literal(r, 0x300):
                fs = u5.func_start(u)
                print(f'    used @0x{u:08x} (func 0x{fs:08x})' if fs else f'    used @0x{u:08x}')
                if fs:
                    print(f'      callers of 0x{fs:08x}: {[hex(c[0]) for c in u5.callers(fs)[:8]]}')

    # Check SPP connect/send/data callbacks
    for pat in (b'SPP_Send', b'SPP_Connect', b'BT_Spp', b'spp_data', b'RFCOMM'):
        hits = u5.find_all(pat)
        if hits:
            print(f'  Pattern {pat.decode()!r}: {[hex(h) for h in hits[:6]]}')


def check_usb_and_at():
    dump_section('4) USB MODES (usbshare_api.c) & AT COMMANDS AUDIT')
    for sva, refs in u5.xrefs_to_string(b'usbshare_api.c'):
        print(f'  usbshare_api.c @0x{sva:08x}, refs={[hex(r) for r in refs[:6]]}')
    # Search for USB / RNDIS / VCOM / UDISK / DIAG strings in u5 and k5
    for nm, img in (('USER', u5), ('KERNEL', k5)):
        hits = []
        for m in re.finditer(rb'[\x20-\x7e]{4,80}\x00', img.d):
            s = m.group(0)[:-1].decode('latin1')
            if any(k in s.lower() for k in ('rndis', 'usbshare', 'ecm', 'acm', 'vcom', 'udisk', 'adb', 'mtp', 'mass_storage', 'mass storage')):
                hits.append((img.base + m.start(), s))
        print(f'  [{nm}] USB mode strings ({len(hits)}):')
        for va, s in hits[:25]:
            print(f'    0x{va:08x}: {s}')

    # Extract all AT+ commands in USER image (usually `AT+...` or `+CMGS`, etc.)
    at_cmds = sorted(set(m.group(0).decode('latin1') for m in re.finditer(rb'\+[A-Z][A-Z0-9_]{2,18}', u5.d)))
    print(f'\n  AT commands (+XXXX) found in USER image ({len(at_cmds)}):')
    print('   ', ', '.join(at_cmds[:120]))
    if len(at_cmds) > 120:
        print('   ', ', '.join(at_cmds[120:240]))


if __name__ == '__main__':
    check_wifi()
    check_net_pdp_sockets_http_tls()
    check_bluetooth()
    check_usb_and_at()
