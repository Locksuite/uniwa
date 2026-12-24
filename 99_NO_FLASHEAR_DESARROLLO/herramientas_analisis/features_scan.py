"""Busca en el firmware stock V05 que funciones existen: Java (.jar), lector de texto/ebook, almacenamiento.
Solo lectura. Uso: python -I features_scan.py"""
import sys, os, re, collections
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import fwlib
from fwlib import *

IMGS = {'user': Img('u5'), 'kernel': Img('k5'), 'res': Img('r5', 0)}

TOPICS = collections.OrderedDict([
    ('JAVA',   r'java|midp|midlet|\.jad\b|\.jar\b|jblend|jbed|cldc|j2me|ijvm|\bjvm\b|ams_|jam_'),
    ('EBOOK',  r'ebook|e-book|\bebk|txtreader|text ?reader|book ?mark|MMIEBOOK'),
    ('STORAGE', r'udisk|u ?disk|sd ?card|t-?flash|device_sdcard|MMIFILE_DEVICE|usb ?(storage|disk)|mass ?stor|MMIUDISK'),
    ('FILETYPE', r'\.txt\b|\.jar\b|\.jad\b|\.vcf\b|\.lrc\b|\.pdf\b|\.epub|\.html?\b'),
])


def ascii_strings(buf, minlen=4):
    for m in re.finditer(rb'[\x20-\x7e]{%d,160}' % minlen, buf):
        yield m.start(), m.group(0).decode('latin1')


def utf16_strings(buf, minlen=4):
    # printable ASCII encoded as UTF-16LE
    for m in re.finditer(rb'(?:[\x20-\x7e]\x00){%d,100}' % minlen, buf):
        yield m.start(), m.group(0).decode('utf-16le', 'replace')


def run():
    for topic, pat in TOPICS.items():
        rx = re.compile(pat, re.I)
        print('=' * 100)
        print('TEMA:', topic, ' patron:', pat)
        for iname, im in IMGS.items():
            seen = collections.OrderedDict()
            for gen in (ascii_strings, utf16_strings):
                for off, s in gen(im.d):
                    if rx.search(s) and s not in seen:
                        seen[s] = im.base + off
            print('  [%s] %d coincidencias distintas' % (iname, len(seen)))
            for s, va in list(seen.items())[:22]:
                print('      0x%08x %s' % (va, s[:105]))

    print('=' * 100)
    print('Modulos .c de la imagen de usuario que parecen relevantes (java/ebook/udisk/usb/file/fmm/sd/txt/vcard):')
    names = collections.OrderedDict()
    for m in re.finditer(rb'[A-Za-z0-9_]{3,40}\.c\x00', IMGS['user'].d):
        names.setdefault(m.group(0)[:-1].decode(), IMGS['user'].base + m.start())
    rx = re.compile(r'java|jbed|jvm|ebook|udisk|usb|fmm|file|sd|txt|vcard|mp3|video|vp|camera|dc|fm|stk|wap|browser|game', re.I)
    for n, va in names.items():
        if rx.search(n):
            print('   0x%08x %s' % (va, n))


if __name__ == '__main__':
    run()
