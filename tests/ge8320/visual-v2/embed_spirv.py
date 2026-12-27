#!/usr/bin/env python3
"""Generate C header from little-endian SPIR-V binaries."""
from pathlib import Path
import struct
for name in ("vert","frag"):
    data=Path(f"rect.{name}.spv").read_bytes()
    words=struct.unpack("<"+"I"*(len(data)//4),data)
    assert words[0]==0x07230203
    print(f"static const uint32_t shader_{name}[] = {{")
    for i in range(0,len(words),8):
        print("    "+", ".join(f"0x{n:08x}u" for n in words[i:i+8])+",")
    print("};")
