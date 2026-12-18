# SPDX-License-Identifier: GPL-3.0-or-later
"""Make TWENTY20.RSC, Twenty20's icons, and src/glasses.h from the PNGs in
this folder.

    python3 art/mkrsc.py

TWENTY20.RSC is for users, to add the icon to their desktop's collection:
object 1 is the 16x16 icon, object 2 the 32x32. src/glasses.h is the 32x32
glasses as the program draws them itself (in the main window's strip). Each has a 256-colour, a
16-colour and a mono version. The PNGs use colours of the NVDI palette
(nvdi-pal.txt: the 256-colour VDI palette, read from XaAES) and a
transparent background.
"""
import os
import struct
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
ICONS = [('twenty20-16.png', 'Twenty20'), ('twenty20-32.png', 'Twenty20')]

# VDI pen -> colour register (TOS/NVDI standard tables)
PEN2REG16 = [0, 15, 1, 2, 4, 6, 3, 5, 7, 8, 9, 10, 12, 14, 11, 13]
PEN2REG256 = PEN2REG16[:] + list(range(16, 256))
PEN2REG256[1] = 255
PEN2REG256[255] = 15


def palette():
    pal = {}
    for line in open(os.path.join(HERE, 'nvdi-pal.txt')):
        f = line.split()
        if f[0] == 'planes':
            continue
        p, r, g, b = map(int, f)
        pal[p] = tuple(round(v * 255 / 1000) for v in (r, g, b))
    return [pal[i] for i in range(256)]


PAL = palette()


def nearest(rgb, pens):
    r, g, b = rgb
    return min(pens, key=lambda p: (PAL[p][0] - r) ** 2 * 3 + (PAL[p][1] - g) ** 2 * 4 +
               (PAL[p][2] - b) ** 2 * 2)


def load(name):
    img = Image.open(os.path.join(HERE, name)).convert('RGBA')
    w, h = img.size
    assert w % 16 == 0, name
    pens = [[0] * w for _ in range(h)]
    mask = [[0] * w for _ in range(h)]
    for y in range(h):
        for x in range(w):
            r, g, b, a = img.getpixel((x, y))
            if a >= 128:
                pens[y][x] = nearest((r, g, b), range(256))
                mask[y][x] = 1
    return w, h, pens, mask


def bitmap(rows, w, h):
    out = bytearray(w // 8 * h)
    for y in range(h):
        for x in range(w):
            if rows[y][x]:
                out[y * (w // 8) + (x >> 3)] |= 0x80 >> (x & 7)
    return bytes(out)


def planes_of(pens, mask, w, h, planes, table):
    size = w // 8 * h
    out = bytearray(size * planes)
    for y in range(h):
        for x in range(w):
            if mask[y][x]:
                reg = table[pens[y][x]]
                for p in range(planes):
                    if reg >> p & 1:
                        out[p * size + y * (w // 8) + (x >> 3)] |= 0x80 >> (x & 7)
    return bytes(out)


def lum(p):
    r, g, b = PAL[p]
    return r * 3 + g * 6 + b


def ciconblk(w, h, pens, mask, text):
    mono = [[1 if mask[y][x] and lum(pens[y][x]) < 1280 else 0 for x in range(w)]
            for y in range(h)]
    p16 = [[p if p < 16 else nearest(PAL[p], range(16)) for p in row] for row in pens]
    # ICONBLK: pmask pdata ptext (0 in the file), char, xchar ychar, xicon yicon
    # wicon hicon, xtext ytext wtext htext (no text: it isn't shown)
    b = bytearray(struct.pack('>3I11h', 0, 0, 0, 0x1000, 0, 0, 0, 0, w, h, 0, h, 0, 0))
    b += struct.pack('>I', 2)                       # two colour versions
    b += bitmap(mono, w, h) + bitmap(mask, w, h)
    b += text.encode('latin-1')[:11].ljust(12, b'\0')
    for k, (planes, data, table) in enumerate(((4, p16, PEN2REG16), (8, pens, PEN2REG256))):
        b += struct.pack('>h5I', planes, 1, 1, 0, 0, 1 if k == 0 else 0)
        b += planes_of(data, mask, w, h, planes, table) + bitmap(mask, w, h)
    return bytes(b)


def write(icons, out):
    n = len(icons)
    hdr = 36
    o_obj = hdr
    nobs = n + 1
    o_tr = o_obj + nobs * 24
    rssize = o_tr + 4
    objs = bytearray(struct.pack('>3h3HI4h', -1, 1, n, 20, 0, 0x10, 0x00021100,
                                 0, 0, 10, 3))
    x = 0
    for i, (w, h, _, _, _) in enumerate(icons):
        nxt = i + 2 if i + 1 < n else 0
        flags = 0x20 if i + 1 == n else 0           # LASTOB
        objs += struct.pack('>3h3HI4h', nxt, -1, -1, 33, flags, 0, i,
                            x, 0, w // 8, h << 8)    # height: 0 chars + h pixels
        x += w // 8 + 1
    head = struct.pack('>18H', 4, o_obj, o_tr, o_tr, o_tr, o_tr, o_tr, o_tr, o_tr, o_tr,
                       nobs, 1, 0, 0, 0, 0, 0, rssize)
    body = bytearray(head) + objs + struct.pack('>I', o_obj)
    assert len(body) == rssize
    table_at = len(body) + 12
    blocks = b''.join(ciconblk(*ic) for ic in icons)
    table = b'\0\0\0\0' * n + b'\xff\xff\xff\xff'
    total = table_at + len(table) + len(blocks)
    body += struct.pack('>3I', total, table_at, 0) + table + blocks
    with open(out, 'wb') as f:
        f.write(body)
    return total


# the colours the program can draw, as letters in glasses.h
LETTERS = {(0, 0, 0): 'K', (255, 255, 255): 'W', (0x99, 0xcc, 0xff): 'L', (0x66, 0x99, 0xff): 'M',
           (0x66, 0x99, 0xcc): 'D', (0xcc, 0xff, 0xff): 'G'}


def write_h(png, out):
    """the picture's rows that have pixels, one letter a pixel ('.' clear)"""
    img = Image.open(os.path.join(HERE, png)).convert('RGBA')
    w, h = img.size
    rows = []
    for y in range(h):
        row = ''
        for x in range(w):
            r, g, b, a = img.getpixel((x, y))
            row += LETTERS[(r, g, b)] if a >= 128 else '.'
        rows.append(row)
    while rows and set(rows[0]) == {'.'}:
        rows.pop(0)
    while rows and set(rows[-1]) == {'.'}:
        rows.pop()
    with open(out, 'w', newline='\n') as f:
        f.write('/* Twenty20\'s glasses, drawn by the program itself (made by art/mkrsc.py\n'
                ' * from art/%s). K black, W white, L light blue, M blue,\n'
                ' * D the faint 20s, G the glare on them, . clear.\n'
                ' * SPDX-License-Identifier: GPL-3.0-or-later */\n' % png)
        f.write('#define GLASSES_W %d\n#define GLASSES_H %d\n' % (w, len(rows)))
        f.write('static const char *const glasses[GLASSES_H] = {\n')
        for r in rows:
            f.write('    "%s",\n' % r)
        f.write('};\n')


if __name__ == '__main__':
    icons = [load(f) + (text,) for f, text in ICONS]
    out = os.path.join(HERE, 'TWENTY20.RSC')
    print('%s: %d bytes' % (out, write(icons, out)))
    write_h('twenty20-32.png', os.path.join(HERE, '..', 'src', 'glasses.h'))
