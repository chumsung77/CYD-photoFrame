#!/usr/bin/env python3
"""Makes quotes.fnt (the font of the quotes shown by the frame) from any TrueType / OpenType font.

    pip install pillow
    python make_font.py MyHandwriting.ttf  [quotes.txt]  [size]

Put the result (quotes.fnt) in the root folder of the SD card, next to quotes.txt.
Included: ASCII, the 2350 common Korean syllables (KS X 1001), and every character found in quotes.txt.
Size is the pixel height of the letters (default 20; the line is about 1.25 x that).
A .ttc file is fine too (set TTC_INDEX below or pass it as  file.ttc#1 ).
"""
import struct, sys
from PIL import Image, ImageDraw, ImageFont

def main():
    if len(sys.argv) < 2:
        print(__doc__); sys.exit(1)
    path = sys.argv[1]
    idx = 0
    if '#' in path:
        path, i = path.rsplit('#', 1); idx = int(i)
    quotes = sys.argv[2] if len(sys.argv) > 2 else None
    size = int(sys.argv[3]) if len(sys.argv) > 3 else 20
    font = ImageFont.truetype(path, size, index=idx)

    chars = set(chr(c) for c in range(32, 127))
    for hi in range(0xB0, 0xC9):           # KS X 1001 Hangul syllables
        for lo in range(0xA1, 0xFF):
            try: chars.add(bytes([hi, lo]).decode('euc-kr'))
            except UnicodeDecodeError: pass
    chars.update('·…—–“”‘’「」『』《》♥♡★☆✝✿')
    if quotes:
        for ch in open(quotes, encoding='utf-8-sig').read():
            if ch >= ' ' and ord(ch) < 0x10000: chars.add(ch)

    asc, desc = font.getmetrics()
    line_h = asc + int(desc * 0.5) + 2   # a little tighter than the font's own line height
    glyphs = []
    for ch in sorted(chars, key=ord):
        code = ord(ch)
        adv = int(round(font.getlength(ch)))
        if font.getmask(ch).getbbox() is None and ch != ' ':
            continue  # the font has no glyph for it
        l, t, r, b = font.getbbox(ch, anchor='ls')  # relative to the baseline origin
        w, h = max(0, r - l), max(0, b - t)
        data = b''
        if w > 0 and h > 0 and w < 256 and h < 256:
            img = Image.new('L', (w, h), 0)
            ImageDraw.Draw(img).text((-l, -t), ch, font=font, fill=255, anchor='ls')
            px = list(img.tobytes())
            nib = [min(15, (p + 8) // 17) for p in px]
            if len(nib) % 2: nib.append(0)
            data = bytes((nib[i] << 4) | nib[i + 1] for i in range(0, len(nib), 2))
        else:
            w = h = 0
        glyphs.append((code, w, h, l, asc + t, min(255, adv), data))

    head = 16
    index_size = 12 * len(glyphs)
    off = head + index_size
    index = b''
    bitmaps = b''
    for code, w, h, xo, yo, adv, data in glyphs:
        index += struct.pack('<HBBbbBBI', code, w, h, max(-128, min(127, xo)), max(-128, min(127, yo)), adv, 0, off + len(bitmaps) if data else 0)
        bitmaps += data
    out = b'CYF1' + struct.pack('<HHII', line_h, asc, len(glyphs), head) + index + bitmaps
    open('quotes.fnt', 'wb').write(out)
    print('quotes.fnt: %d glyphs, %.1f KB, line height %d' % (len(glyphs), len(out) / 1024, line_h))
    print('Now copy quotes.fnt to the SD card (the same folder as the photos).')

main()
