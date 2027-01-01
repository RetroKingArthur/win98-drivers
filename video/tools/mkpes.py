#!/usr/bin/env python3
"""SPDX-License-Identifier: GPL-2.0-only
mkpes.py in.264 out.pes - H.264 Annex B (with access unit delimiters) to the
PES packets the BCM70015 firmware takes, one time stamp (ms) per picture, and
the end-of-stream marker libcrystalhd sends (DtsAlignSendData, DtsSendEOS)."""
import re, struct, sys
fps = float(sys.argv[3]) if len(sys.argv) > 3 else 25
def pts(v):
    return bytes([0x21 | (v >> 29) & 0x0E, (v >> 22) & 0xFF, 1 | (v >> 14) & 0xFE, (v >> 7) & 0xFF, 1 | (v << 1) & 0xFE])
def pes(d, stamp=None, private=False):
    out = b''
    while d:
        h, f = b'', 0
        if stamp is not None: h, f = pts(stamp), 0x80
        if private: h += b'\x80BRCM' + bytes(12) + b'\xff' * 3; f |= 1
        n = min(len(d), 0xFFF0 - 3 - len(h))
        out += b'\0\0\1\xE0' + struct.pack('>H', n + 3 + len(h)) + bytes([0x81, f, len(h)]) + h + d[:n]
        d, stamp, private = d[n:], None, False
    return out
d = open(sys.argv[1], 'rb').read()
cut = [m.start() for m in re.finditer(rb'\x00\x00\x00\x01\x09', d)] + [len(d)]
out = b''.join(pes(d[a:b], int((i + 1) * 1000 / fps)) for i, (a, b) in enumerate(zip(cut, cut[1:])))
eos = b'\0\0\1\x0a' * 2
m = bytearray(b'\0\0\0\0\x0c' + bytes(8) + b'\xff\xff\0\1' + b'\xff' * 12 + bytes(7) + b'\xbc')
# the marker packet is 155 bytes long, filled with FFh
m += b'\xff' * (155 - len(m))
out += pes(eos) + pes(bytes(m), private=True) + pes(eos) + pes(eos)
out += bytes(-len(out) % 4)
open(sys.argv[2], 'wb').write(out)
print(len(cut) - 1, 'pictures,', len(out), 'bytes')
