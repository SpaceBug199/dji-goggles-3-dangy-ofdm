# SPDX-License-Identifier: AGPL-3.0-or-later
"""Synthetic test of osd_png2bmp.py: the layouts of msp-osd (pages side by side) and Walksnail (below each other), every
PNG filter and pixel format, clear and nearly clear dots, damaged files. Usage: test_osd_png2bmp.py"""
import os
import struct
import sys
import zlib

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
import osd_png2bmp as t

fails = 0


def check(cond, what):
    global fails
    if not cond:
        print('FAIL', what)
        fails += 1


def dot(v, x, y):
    """Character v: its number as 9 dots in line 3, a grey of exactly 127 in line 5, a faint one in line 6"""
    if y == 3 and x < 9:
        return (255, 128, 0, 255) if v >> x & 1 else (0, 0, 0, 255)
    if v and y == 5 and x == 2:
        return 127, 127, 127, 255
    if y == 6:
        return 255, 255, 255, 90
    return 0, 0, 0, 0


def png(w, h, at, colour=6, filters=(0, 1, 2, 3, 4), cut=0, interlaced=0):
    bpp = t.CHANNELS[colour]
    raw, above = bytearray(), bytes(w * bpp)
    palette = [(0, 0, 0, 0), (255, 128, 0, 255), (0, 0, 0, 255), (127, 127, 127, 255), (255, 255, 255, 90)]
    for y in range(h):
        line = bytearray()
        for x in range(w):
            p = at(x, y)
            line += bytes(p) if colour == 6 else bytes([palette.index(p)])
        f = filters[y % len(filters)]
        raw.append(f)
        for i, b in enumerate(line):
            a, u, c = (line[i - bpp] if i >= bpp else 0), above[i], (above[i - bpp] if i >= bpp else 0)
            q = a + u - c
            best = min((abs(q - a), 0, a), (abs(q - u), 1, u), (abs(q - c), 2, c))[2]
            raw.append((b - (0, a, u, (a + u) // 2, best)[f]) & 255)
        above = line
    def chunk(k, d):
        return struct.pack('>I', len(d)) + k + d + struct.pack('>I', zlib.crc32(k + d))
    out = b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, colour, 0, 0, interlaced))
    if colour == 3:
        out += chunk(b'PLTE', b''.join(bytes(p[:3]) for p in palette)) + chunk(b'tRNS', bytes(p[3] for p in palette))
    z = zlib.compress(bytes(raw[:len(raw) - cut]))
    return out + chunk(b'IDAT', z[:9]) + chunk(b'IDAT', z[9:]) + chunk(b'IEND', b'')


def look(bmp, gw, chars, what):
    gh = t.CELLS[gw]
    w, h = struct.unpack_from('<ii', bmp, 18)
    check((w, h) == (16 * gw, 32 * gh) and len(bmp) == 54 + w * 3 * h and struct.unpack_from('<I', bmp, 2)[0] == len(bmp), f'{what}: size')

    def px(v, x, y):
        o = 54 + (h - 1 - v // 16 * gh - y) * w * 3 + (v % 16 * gw + x) * 3
        return tuple(bmp[o:o + 3])
    for v in range(512):
        got = sum((px(v, x, 3) == (0, 128, 255)) << x for x in range(9))
        check(got == (v if v < chars else 0), f'{what}: character {v} is {got}')
        check(px(v, 0, 6) == (127,) * 3 and px(v, 12, 3) == (127,) * 3, f'{what}: {v} is not clear')
        check(px(v, 2, 5) == ((123,) * 3 if 0 < v < chars else (127,) * 3), f'{what}: {v} grey')


for gw, gh in t.CELLS.items():
    one = png(gw, 256 * gh, lambda x, y: dot(y // gh, x, y % gh))
    look(t.convert(one)[1], gw, 256, f'{gw} one page')
    look(t.convert(png(gw, 512 * gh, lambda x, y: dot(y // gh, x, y % gh)))[1], gw, 512, f'{gw} Walksnail, two pages')
    beside = t.convert(png(2 * gw, 256 * gh, lambda x, y: dot(256 * (x // gw) + y // gh, x % gw, y % gh)))
    look(beside[1], gw, 512, f'{gw} msp-osd, two pages')
    check(beside[0] == gw and beside[2:] == (256, 256), 'counts')
look(t.convert(png(24, 256 * 36, lambda x, y: dot(y // 36, x, y % 36), colour=3))[1], 24, 256, 'palette')
look(t.convert(png(96, 256 * 36, lambda x, y: dot(256 * (x // 24 % 2) + y // 36, x % 24, y % 36), filters=(4,)))[1], 24, 512, 'four pages')
for bad, what in ((one[:200], 'cut'), (b'BM' + one, 'no PNG'), (one[:-60], 'no end'), (b'', 'nothing'),
                  (png(24, 100, lambda x, y: (0, 0, 0, 0)), 'height'), (png(30, 100, lambda x, y: (0, 0, 0, 0)), 'width'),
                  (png(24, 256 * 36, lambda x, y: (0, 0, 0, 0), cut=50), 'short'), (png(24, 256 * 36, lambda x, y: (0, 0, 0, 0), interlaced=1), 'interlaced')):
    try:
        t.convert(bad)
        check(what == 'no end', f'taken: {what}')      # its pixels may all be there
    except (ValueError, zlib.error, struct.error):
        pass
print('osd_png2bmp:', 'FAIL' if fails else 'ok')
sys.exit(fails != 0)
