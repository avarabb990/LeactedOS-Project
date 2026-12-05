#!/usr/bin/env python3
"""Fix for the Grok-made crashtest.lapp (no sources in the repo).
The one-shot tests (Beep Flood, Bad API, File Spam, Stack Hammer, Title Spam) left the app in a state in which
its click handler ignores every click, so even "Close App" stopped working.
This patches those state stores to 0 (idle) and fixes the file checksum.
Usage: tools/patch_crashtest.py repo/pkg/crashtest.lapp"""
import struct, sys, zlib
p = sys.argv[1]; d = bytearray(open(p, 'rb').read())
isz, _, nr = struct.unpack('<3I', d[16:28]); img = d[64:64 + isz]
for off in (0x2a7, 0x314, 0x484, 0x4fe, 0x52b):   # states 2,4,5,6,7: every one-shot test
    assert img[off:off + 6] == bytes.fromhex('c705140c0000')
    d[64 + off + 6] = 0
d[28:32] = struct.pack('<I', zlib.crc32(bytes(d[64:64 + isz + nr * 4])) & 0xffffffff)
open(p, 'wb').write(d)
