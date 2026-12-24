with open('scratch/fw_b28b/mmi_res_240X320.bin', 'rb') as f:
    res = f.read()

import re

for term in ['Opera', 'Snake']:
    b_utf16 = term.encode('utf-16le')
    b_ascii = term.encode('ascii')
    print(f"'{term}' in UTF-16LE: {res.count(b_utf16)} occurrences")
    print(f"'{term}' in ASCII: {res.count(b_ascii)} occurrences")
