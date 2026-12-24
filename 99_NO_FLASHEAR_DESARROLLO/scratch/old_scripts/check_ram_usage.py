with open('scratch/fw_b28b/EXEC_KERNEL_IMAGE.bin', 'rb') as f:
    k_data = f.read()

import re

# Search for memory sizes and partition memory allocation in kernel
print("=== RAM / Memory Allocation ===")
mem_matches = re.findall(rb'0x[0-9a-fA-F]{8}', k_data)
# Let's search for RAM size strings or heap size strings
for s in [b'heap', b'Heap', b'RAM', b'ram_size', b'psram', b'DDR']:
    for m in re.finditer(s, k_data):
        chunk = k_data[max(0, m.start()-40):min(len(k_data), m.start()+80)]
        if any(k in chunk.lower() for k in [b'size', b'total', b'free', b'alloc', b'mb']):
            print(f"Match for {s.decode()}: {repr(chunk)}")
