import re

def inspect_hebrew_content():
    with open('scratch/fw_kosher/EXEC_USER_IMAGE.bin', 'rb') as f:
        u_kosh = f.read()
    with open('scratch/fw_b28b/EXEC_USER_IMAGE.bin', 'rb') as f:
        u_b28 = f.read()

    # Search for functions or modules in kosher user image that are absent in b28b
    # Look for functions / identifiers
    words_kosh = set(re.findall(rb'[A-Za-z0-9_]{5,}', u_kosh))
    words_b28 = set(re.findall(rb'[A-Za-z0-9_]{5,}', u_b28))

    only_kosh = sorted(list(words_kosh - words_b28))
    print(f"Total unique identifiers only in Kosher: {len(only_kosh)}")
    
    # Filter by interesting categories
    jewish_kosh = [w.decode(errors='ignore') for w in only_kosh if any(k in w.lower() for k in [b'tora', b'tachanun', b'chatzot', b'tehil', b'siddur', b'zman', b'kosher', b'jew', b'shabat', b'yom', b'prayer', b'mincha', b'arvit', b'shacharit'])]
    print("Jewish / Prayer identifiers:", len(jewish_kosh), jewish_kosh[:25])

    sms_kosh = [w.decode(errors='ignore') for w in only_kosh if any(k in w.lower() for k in [b'sms', b'msg', b'chat', b'thread', b'box'])]
    print("SMS / Chat identifiers:", len(sms_kosh), sms_kosh[:25])

inspect_hebrew_content()
