import sys
sys.path.insert(0, r'C:\Users\israe\AppData\Local\Temp\claude\1320b9b61d631be1\73de1acb-5a4c-4f90-82b8-0cefb619af65\scratchpad')
from fwlib import *

u = Img('u5')
NAMES = {
    0x8809e1fc: 'SCI_ALLOCA', 0x8809e444: 'SCI_FREE', 0x8809e484: 'SCI_MEMCPY',
    0x885fac34: 'MMINV_READ', 0x885fad18: 'MMINV_WRITE',
    0x88b3cdc0: 'SMS_GetBoxCount', 0x88b3be1a: 'SMS_GetOrderByBox', 0x88b3c362: 'SMS_GetInfoByOrder',
    0x88388ffc: 'SMS_GetAddrByOrder', 0x88b3b80c: 'SMS_GetPBName', 0x88b3d24c: 'SMS_GetIconByState',
    0x880c37c6: 'SMS_Second2Tm', 0x880b84e8: 'SMS_ReadByOrder', 0x885e9018: 'SMS_GetReadContent',
    0x88390930: 'SMS_OpenShowMsg', 0x88389410: 'SMS_Reply', 0x8836f6d2: 'SMS_EnterClassic',
    0x885e7dce: 'SMS_IsInit', 0x885e8a6e: 'SMS_IsOrderReady',
}
targets = [
    ('SMS_IsInit', 0x885e7dce),
    ('SMS_IsOrderReady', 0x885e8a6e),
    ('SMS_GetBoxCount', 0x88b3cdc0),
    ('SMS_GetOrderByBox', 0x88b3be1a),
    ('SMS_GetInfoByOrder', 0x88b3c362),
    ('SMS_GetAddrByOrder', 0x88388ffc),
    ('SMS_EnterClassic', 0x8836f6d2),
]
for nm, va in targets:
    print('=' * 100)
    print('%s @ 0x%08x   (callers: %d)' % (nm, va, len(u.callers(va))))
    u.func(va, 0x300, NAMES)
