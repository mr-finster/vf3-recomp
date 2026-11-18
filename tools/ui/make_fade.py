# Makes assets/ui/fade.png: Customize's panel dark (customise.rcss .cu-fade), all one image across 1100dp, a texel a
# dp: even (#070b1c at 0.8) under the words to 400dp, then fading out over 700dp at 0.8 x (1 - smoothstep). One image,
# so no edge shows at any window size (boxes side by side, each rounded on its own, left a pixel's gap between two at
# some sizes: a faint light seam). No game data: run it again to change the curve.
#   python3 tools/ui/make_fade.py assets/ui/fade.png
import struct, sys, zlib

W, H, FLAT = 1100, 2, 400
rows = b''
for _ in range(H):
    rows += b'\0'
    for x in range(W):
        t = max(0, x - FLAT) / (W - 1 - FLAT)
        a = round(0xCC * (1 - t * t * (3 - 2 * t)))
        rows += bytes((0x07, 0x0B, 0x1C, a))
def chunk(kind, data):
    return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data) & 0xFFFFFFFF)
png = b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', W, H, 8, 6, 0, 0, 0)) + chunk(b'IDAT', zlib.compress(rows, 9)) + chunk(b'IEND', b'')
open(sys.argv[1], 'wb').write(png)
