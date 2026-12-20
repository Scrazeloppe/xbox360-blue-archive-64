#!/usr/bin/env python3
"""Make loading.bin, the 360's loading picture, from any picture (x78).

Usage: py scripts/gen-splash-image.py picture.png [loading.bin]
   (picture: PNG/JPG/WebP...; default output: loading.bin beside the picture)

Put loading.bin beside default.xex. The game shows it while it starts (src/xsdk_splash.c); without it, xsdk's
logo shows. The picture is scaled and cropped to fill 1280x720 (the middle is kept).

File: "XSPL", big-endian u32 width 1280, height 720, run count N, then N runs 0xRRGGBBnn (a colour and its
length - 1), left to right and top to bottom. Pictures with many colours give bigger files (a photo ~3 MB).
"""
import os
import struct
import sys
from PIL import Image

W, H = 1280, 720
if len(sys.argv) < 2:
    raise SystemExit(__doc__)
src = sys.argv[1]
out = sys.argv[2] if len(sys.argv) > 2 else os.path.join(os.path.dirname(os.path.abspath(src)), 'loading.bin')

im = Image.open(src).convert('RGB')
if im.size != (W, H):
    scale = max(W / im.size[0], H / im.size[1])
    size = (max(W, round(im.size[0] * scale)), max(H, round(im.size[1] * scale)))
    im = im.resize(size, Image.LANCZOS)
    left, top = (size[0] - W) // 2, (size[1] - H) // 2
    im = im.crop((left, top, left + W, top + H))
    print(f'{os.path.basename(src)}: scaled and cropped to {W}x{H}')

raw = im.tobytes()
runs = []
i, total = 0, W * H
while i < total:
    c = raw[i * 3:i * 3 + 3]
    n = 1
    while n < 256 and i + n < total and raw[(i + n) * 3:(i + n) * 3 + 3] == c:
        n += 1
    runs.append((c[0] << 24) | (c[1] << 16) | (c[2] << 8) | (n - 1))
    i += n

with open(out, 'wb') as f:
    f.write(b'XSPL' + struct.pack('>3I', W, H, len(runs)))
    f.write(struct.pack(f'>{len(runs)}I', *runs))
print(f'{out}: {len(runs)} runs, {os.path.getsize(out) / 1e6:.1f} MB')
