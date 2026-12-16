#!/usr/bin/env python3
"""Design preview of the scene popup (docs/95), as the firmware draws it (screens/scenes.c scn_draw: the whole screen,
no frame). Shift + M1 on the tape screen opens it; blue = the crossfader between scene A (left number, green) and
scene B (right, white); green / white turn pick the scenes. Page 1: the mixer (volume, pan, aux send, EQ, master FX);
page 2 (proposal, blue push toggles): the sound, synth and drum (engine, envelope, FX, LFO, 4 knobs each). Per value
a bar: A's lock (green tick), B's (white), the range the fader covers (grey), now (blue).
Text in Iosevka (harness/iosevka.py; on the device the stock font), butt line caps.
    python3 display/scenes_preview.py [OUT.png]"""
import os, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..', 'harness'))
import cairocffi as cairo, iosevka

BLUE, GREEN, WHITE, GREY = (0x4D, 0x9E, 0xFF), (0x00, 0xED, 0x95), (255, 255, 255), (0x6F, 0x71, 0x73)
LILAC, DIM = (0xAE, 0xB1, 0xDC), (0x40, 0x42, 0x44)
def rgb(c): return tuple(v / 255 for v in c)
def line(ctx, x1, y1, x2, y2, c, w=1.5):
    ctx.set_source_rgb(*rgb(c)); ctx.set_line_width(w); ctx.set_line_cap(cairo.LINE_CAP_BUTT)
    ctx.move_to(x1, y1); ctx.line_to(x2, y2); ctx.stroke()
def text(ctx, s, x, y, size, c, align='left'):
    em = size * 0.78; w = iosevka.width(s, em)
    if align == 'right': x -= w
    elif align == 'center': x -= w / 2
    ctx.set_source_rgb(*rgb(c)); ctx.move_to(x, y); iosevka.show(ctx, s, em); ctx.fill()

X0, X1, FX0, FX1, FY = 8, 312, 70, 250, 20                     # scenes.c enum

def header(ctx, f, sa, sb, page):
    text(ctx, f'{sa:02d}', X0 + 14, FY + 6, 16, GREEN); text(ctx, f'{sb:02d}', X1 - 36, FY + 6, 16, WHITE)
    line(ctx, FX0, FY, FX1, FY, GREY, 1.5)
    for k in range(9): line(ctx, FX0 + (FX1 - FX0) * k / 8, FY - 2, FX0 + (FX1 - FX0) * k / 8, FY + 2, DIM, 1)
    x = FX0 + (FX1 - FX0) * f
    if f > 0: line(ctx, FX0, FY, x, FY, BLUE, 3)
    line(ctx, x, FY - 8, x, FY + 8, BLUE, 3)
    for p in range(2):                                          # page dots, bottom right
        cx, cy = X1 - 14 + p * 8, 146
        c = WHITE if p == page else DIM
        line(ctx, cx - 1.5, cy, cx + 1.5, cy, c, 3); line(ctx, cx, cy - 1.5, cx, cy + 1.5, c, 3)

def bars(ctx, groups, vals, f, gy0, gy1, x=X0 + 14):
    for name, n in groups:
        text(ctx, name, x, gy1 + 13, 12, GREY)
        for j in range(n):
            a, b, now = vals.pop(0); xx = x + 3 + 8 * j
            line(ctx, xx, gy0, xx, gy1, DIM, 1)
            if a is None and b is None: continue
            ya = gy1 - (gy1 - gy0) * (a if a is not None else now); yb = gy1 - (gy1 - gy0) * (b if b is not None else now)
            if abs(ya - yb) > .5: line(ctx, xx, ya, xx, yb, GREY, 2.5)
            if a is not None: line(ctx, xx - 3.5, ya, xx + 3.5, ya, GREEN, 1.5)
            if b is not None: line(ctx, xx - 3.5, yb, xx + 3.5, yb, WHITE, 1.5)
            v = (a if a is not None else now) + ((b if b is not None else now) - (a if a is not None else now)) * f
            yv = gy1 - (gy1 - gy0) * v; line(ctx, xx - 2, yv, xx + 2, yv, BLUE, 2.5)
        x += max(3 + 8 * n, 12 * len(name)) + 16
    return x

def vals(n, seed):
    out = []
    for i in range(n):
        k = (i * 7 + seed) % 5
        out.append((None, None, .5) if k == 0 else ((.2 + .1 * (i % 4), .8 - .05 * i % .5, .5) if k < 3 else (None, .3 + .1 * (i % 3), .6)))
    return out

def page1(ctx, f):
    header(ctx, f, 1, 2, 0)
    bars(ctx, [('VOL', 4), ('PAN', 4), ('SEND', 4), ('EQ', 3), ('FX', 7)], vals(22, 1), f, 38, 108)

def page2(ctx, f):
    header(ctx, f, 1, 2, 1)
    G = [('ENG', 4), ('ENV', 4), ('FX', 4), ('LFO', 4)]
    x = bars(ctx, G, vals(16, 2), f, 36, 64)
    text(ctx, 'SYNTH', X1 - 4, 64, 12, LILAC, 'right')
    bars(ctx, G, vals(16, 4), f, 92, 120)
    text(ctx, 'DRUM', X1 - 4, 120, 12, LILAC, 'right')

def main(out):
    S = 3; W, H = 320 * S, 160 * S; pad, lab = 12, 22
    frames = [('page 1: mixer (as now)', lambda c: page1(c, .4)),
              ('page 2 (blue push): the sound, synth row and drum row', lambda c: page2(c, .4))]
    surf = cairo.ImageSurface(cairo.FORMAT_RGB24, 2 * (W + pad) + pad, H + 2 * pad + lab)
    ctx = cairo.Context(surf); ctx.set_source_rgb(0.25, 0.25, 0.27); ctx.paint()
    for n, (label, fn) in enumerate(frames):
        x0, y0 = pad + n * (W + pad), pad
        ctx.save(); ctx.set_source_rgb(1, 1, 1); ctx.move_to(x0, y0 + 15); iosevka.show(ctx, label, 14); ctx.fill(); ctx.restore()
        ctx.save(); ctx.translate(x0, y0 + lab); ctx.rectangle(0, 0, W, H); ctx.clip()
        ctx.set_source_rgb(0, 0, 0); ctx.paint(); ctx.scale(S, S); fn(ctx); ctx.restore()
    surf.write_to_png(out); print('->', out)

if __name__ == '__main__':
    main(sys.argv[1] if len(sys.argv) > 1 else os.path.join(HERE, 'scenes_preview.png'))
