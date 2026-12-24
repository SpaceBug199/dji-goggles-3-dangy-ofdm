#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""osd_png2bmp.py FONT.png [-o OUT.bmp | --fc BTFL|INAV|ARDU|QUIC]

An OSD font made for Walksnail (Avatar) or for msp-osd (DJI goggles with wtfos) as a BMP of the HDZero goggles' format,
which OpenOFDM reads from the SD card's folder OpenOFDM/fonts. Needs Python 3 only.

The PNGs are 24 dots wide a character (36 high) or 36 (54 high), 256 characters below each other. Further pages are
beside the first (msp-osd) or below it (Walksnail, 512 characters). Pages 1 and 2 are taken: msp-osd's pages 3 and 4 are
Betaflight's colours, which the HDZero link does not carry.

--fc names the file after the flight controller, as the goggles look for it: BTFL_000.bmp (24x36), BTFL_FHD_000.bmp (36x54).
A BMP has no transparency but one colour that is clear: soft edges become hard ones."""
import argparse
import os
import struct
import sys
import zlib

CLEAR = 127                         # RGB 127,127,127: clear
CELLS = {24: 36, 36: 54}
CHANNELS = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}


def unfilter(kind, line, above, bpp):
    if kind == 1:
        for i in range(bpp, len(line)):
            line[i] = (line[i] + line[i - bpp]) & 255
    elif kind == 2:
        for i in range(len(line)):
            line[i] = (line[i] + above[i]) & 255
    elif kind == 3:
        for i in range(len(line)):
            line[i] = (line[i] + ((line[i - bpp] if i >= bpp else 0) + above[i]) // 2) & 255
    elif kind == 4:
        for i in range(len(line)):
            a, b, c = (line[i - bpp], above[i], above[i - bpp]) if i >= bpp else (0, above[i], 0)
            pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
            line[i] = (line[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
    elif kind:
        raise ValueError('a damaged PNG (filter)')


def read_png(data):
    """(width, height, rows of (r, g, b, a) as flat bytearrays)"""
    if data[:8] != b'\x89PNG\r\n\x1a\n':
        raise ValueError('not a PNG')
    at, head, packed, palette, trans = 8, None, b'', b'', b''
    while at + 8 <= len(data):
        n, kind = struct.unpack_from('>I4s', data, at)
        body = data[at + 8:at + 8 + n]
        at += 12 + n
        if kind == b'IHDR':
            head = struct.unpack('>IIBBBBB', body)
        elif kind == b'PLTE':
            palette = body
        elif kind == b'tRNS':
            trans = body
        elif kind == b'IDAT':
            packed += body
    if not head:
        raise ValueError('a damaged PNG')
    w, h, depth, colour, _, _, interlaced = head
    if depth != 8 or interlaced or colour not in CHANNELS:
        raise ValueError('only PNGs of 8 bits a channel, not interlaced: save it again as RGBA')
    if w not in (24, 36, 48, 72, 96, 144) or h > 512 * 54:      # before anything is unpacked
        raise ValueError(f'{w}x{h} is not a font of Walksnail or msp-osd')
    bpp = CHANNELS[colour]
    raw = zlib.decompressobj().decompress(packed, (w * bpp + 1) * h)
    if len(raw) < (w * bpp + 1) * h:
        raise ValueError('a damaged PNG (cut short)')
    rows, above = [], bytearray(w * bpp)
    for y in range(h):
        start = y * (w * bpp + 1)
        line = bytearray(raw[start + 1:start + 1 + w * bpp])
        unfilter(raw[start], line, above, bpp)
        above = line
        if colour == 6:
            rows.append(line)
            continue
        out = bytearray()
        for x in range(w):
            p = line[x * bpp:x * bpp + bpp]
            if colour == 3:
                i = p[0]
                out += palette[3 * i:3 * i + 3] + bytes([trans[i] if i < len(trans) else 255])
            elif colour == 2:
                out += p + b'\xff'
            else:
                out += bytes([p[0]] * 3) + (p[1:2] if colour == 4 else b'\xff')
        rows.append(out)
    return w, h, rows


def convert(data):
    """(cell width, BMP file, characters on page 1, on page 2)"""
    w, h, rows = read_png(data)
    for gw, gh in CELLS.items():
        across, down = w // gw, h // (256 * gh)
        if w == across * gw and h == down * 256 * gh and (across, down) in ((1, 1), (2, 1), (3, 1), (4, 1), (1, 2)):
            break
    else:
        raise ValueError(f'{w}x{h} is not a font of Walksnail or msp-osd (24 or 36 wide a page, 256 characters of 36 or 54 high)')
    bw, bh = 16 * gw, 32 * gh
    stride = (bw * 3 + 3) & ~3
    out = bytearray([CLEAR]) * (stride * bh)
    seen = [0, 0]
    for v in range(512):
        page, c = divmod(v, 256)
        if page and across == 1 and down == 1:
            break
        x0 = page * gw if across > 1 else 0
        y0 = (c if across > 1 else v) * gh
        any_dot = False
        for y in range(gh):
            line = rows[y0 + y]
            to = (bh - 1 - (v // 16) * gh - y) * stride + (v % 16) * gw * 3
            for x in range(gw):
                r, g, b, a = line[4 * (x0 + x):4 * (x0 + x) + 4]
                if a < 128:
                    continue
                if max(abs(r - CLEAR), abs(g - CLEAR), abs(b - CLEAR)) <= 2:
                    r = g = b = CLEAR - 4           # this grey is meant to be seen
                out[to + 3 * x:to + 3 * x + 3] = bytes((b, g, r))
                any_dot = True
        seen[page] += any_dot
    size = 54 + len(out)
    head = struct.pack('<2sIHHI', b'BM', size, 0, 0, 54) + struct.pack('<IiiHHIIiiII', 40, bw, bh, 1, 24, 0, len(out), 2834, 2834, 0, 0)
    return gw, bytes(head + out), seen[0], seen[1]


def main():
    a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    a.add_argument('png')
    to = a.add_mutually_exclusive_group()
    to.add_argument('-o', '--out', help='the file to write (default: as the PNG, .bmp, here)')
    to.add_argument('--fc', choices=['BTFL', 'INAV', 'ARDU', 'QUIC', 'EMUF'], help="name it as this flight controller's font")
    o = a.parse_args()
    try:
        with open(o.png, 'rb') as f:
            gw, bmp, one, two = convert(f.read())
    except (OSError, ValueError, zlib.error, struct.error) as e:
        sys.exit(f'{o.png}: {e}')
    name = o.out or (f"{o.fc}{'_FHD' if gw == 36 else ''}_000.bmp" if o.fc else os.path.splitext(os.path.basename(o.png))[0] + '.bmp')
    with open(name, 'wb') as f:
        f.write(bmp)
    print(f'{name}: {gw}x{CELLS[gw]}, {one} characters on page 1, {two} on page 2. Copy it to OpenOFDM/fonts on the SD card.')


if __name__ == '__main__':
    main()
