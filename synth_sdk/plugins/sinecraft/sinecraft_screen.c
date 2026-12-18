/* Sinecraft — after Flan's example.kra. Copyright (C) 2026 Flan.
 * GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
 * All geometry in 320 x 160 screen units, including the live desktop preview. */
#include "sinecraft.h"

enum { BLACK = 0x000000, BLUE = 0x4d9eff, GREEN = 0x00ed95, WHITE = 0xffffff,
       RED = 0xff3a5d, BONE = 0xbac6cd, SKIN = 0xdf996e, HAIR = 0x97603e };
static void *raster;
static uint32_t previous[OP1_VOICES];
static int age[OP1_VOICES], pulse, lift;
static unsigned clock_ms;

static int mix(int a, int b, int t) /* 0..256 */
{
    int c = 0;
    for (int sh = 0; sh <= 16; sh += 8)
        c |= (((a >> sh & 255) * (256 - t) + (b >> sh & 255) * t) >> 8) << sh;
    return c;
}

static void line(int x, int y, int u, int v, int width, int rgb)
{
    const uint8_t col[4] = {rgb >> 16, rgb >> 8, rgb, 255};
    op1_pt a = {OP1_Q10(x), OP1_Q10(y)}, b = {OP1_Q10(u), OP1_Q10(v)};
    op1_raster_line(raster, &a, &b, OP1_Q10(width), col);
}

/* A wide, flat-ended stroke is a filled rectangle. Keep odd heights on
 * pixel edges, including the single-pixel sparks. */
static void fill(int x, int y, int w, int h, int rgb)
{
    const uint8_t col[4] = {rgb >> 16, rgb >> 8, rgb, 255};
    op1_pt a = {OP1_Q10(x), OP1_Q10(y) + h * 512}, b = {OP1_Q10(x + w), a.y};
    op1_raster_line(raster, &a, &b, OP1_Q10(h), col);
}

static void box(int x, int y, int w, int h, int edge, int face)
{
    fill(x, y, w, h, edge);
    fill(x + 2, y + 2, w - 4, h - 4, face);
}

/* March the transition from the far ridge toward the camera. */
static int convert(int heat, int depth)
{
    int t = (heat - depth) * 4;
    return t < 0 ? 0 : t > 256 ? 256 : t;
}

static void sky(int heat)
{
    int t = convert(heat, 0);
    int cloud = mix(0x55778b, 0x873344, t);
    int dx = (op1_sin(clock_ms >> 2) * 9) >> 15;
    int sun = mix(0xffdf96, RED, t);
    box(26, 19, 17, 17, sun, mix(0x452f14, 0x5c0c1b, t));
    fill(30, 23, 9, 9, sun);
    fill(47 + dx, 26, 28, 2, cloud); fill(57 + dx, 22, 12, 2, cloud);
    fill(93 - dx, 14, 19, 2, cloud);
    fill(184 + dx, 22, 40, 2, cloud); fill(199 + dx, 18, 18, 2, cloud);
    fill(235 - dx, 12, 10, 2, cloud);
    static const uint16_t stars[][2] = {{13,51},{79,40},{123,23},{163,10},{213,35},{305,17},{301,57}};
    for (unsigned i = 0; i < sizeof stars / sizeof stars[0]; i++) {
        int dy = (int)((clock_ms / 90 + i * 5) % 9) * t >> 8;
        fill(stars[i][0], stars[i][1] - dy, 2, 2, mix(0x67809b, 0xff925a, t));
    }
    /* Low-contrast ridge recedes behind the terraces. */
    static const uint8_t ridge[] = {78,68,76,76,70,61,69,79,78,68,71,77,68,74,70,64};
    for (int i = 0; i < 16; i++) {
        int c = mix(0x195446, 0x762535, convert(heat, 8 + (i * 13 % 30)));
        int y = ridge[i];
        line(i * 20, y, i * 20 + 20, y, 1, c);
        if (i) line(i * 20, ridge[i-1], i * 20, y, 1, c);
    }
    /* A block oak becomes a charred trunk against the red ridge. */
    int tree = mix(0x249767, 0xc33349, t);
    box(16, 64, 8, 22, mix(HAIR, 0x92243b, t), BLACK);
    box(5, 48, 30, 20, tree, BLACK);
    box(11, 40, 18, 10, tree, BLACK);
    fill(12, 49, 16, 2, BLACK); fill(10, 55, 4, 4, tree);
    fill(15, 54, 4, 2, tree);
}

/* Project each side toward the same vanishing point. Draw near blocks
 * last: the feet of a distant Creeper disappear behind the front lip. */
static void terrace(int x, int y, int w, int h, int depth, int heat)
{
    int t = convert(heat, depth);
    int edge = mix(0x25bc79, RED, t);
    int rock = mix(0x436050, 0x852b3a, t);
    int slope = x < 160 ? 1 : -1;
    int d = w / 5, back = x + d * slope;
    int top = mix(edge, mix(0x96ffbd, 0xffad42, t), pulse >> 1);
    line(back, y - d, back + w, y - d, 1, edge);
    line(x, y, back, y - d, 1, edge);
    line(x + w, y, back + w, y - d, 1, edge);
    fill(x, y, w, h, BLACK);
    fill(x, y, w, 2, top);
    fill(x, y + 2, 1, h - 2, rock); fill(x + w - 1, y + 2, 1, h - 2, rock);
    fill(x + 4, y + 2, 6, 3, edge); fill(x + w - 12, y + 2, 3, 5, edge);
    fill(x + w / 2, y + 7, 4, 3, rock);
    if (h > 18) fill(x + 7, y + 14, 5, 3, rock);
    if (h > 25) fill(x + w - 11, y + 20, 4, 4, rock);
}

static void landscape(int heat, int front)
{
    if (!front) {
        terrace(0, 86, 37, 33, 60, heat); terrace(37, 96, 29, 23, 80, heat);
        terrace(66, 91, 34, 18, 65, heat); terrace(100, 84, 30, 18, 40, heat);
        terrace(192, 93, 35, 28, 50, heat); terrace(227, 98, 27, 25, 76, heat);
        terrace(254, 94, 40, 30, 68, heat); terrace(294, 84, 26, 34, 48, heat);
        return;
    }
    int t = convert(heat, 124);
    for (int i = 0; i < 8; i++) {
        int y = 120 + i * 5;
        int x = 7 + ((i * 23 + clock_ms / 160) % 44);
        int water = mix(0x3473a8, 0xfe562b, t);
        if ((i & 3) == 0) water = mix(water, mix(0x6eedff, 0xffc354, t), 165);
        fill(x, y, 12 + (i % 3) * 7, 2, water);
        fill(298 - x, y - 2, 10 + (i % 3) * 4, 2, water);
    }
    terrace(0, 109, 44, 16, 119, heat); terrace(44, 119, 31, 17, 150, heat);
    terrace(75, 131, 40, 29, 181, heat);
    terrace(225, 140, 38, 20, 192, heat); terrace(246, 117, 35, 16, 141, heat);
    terrace(281, 105, 39, 19, 111, heat);
}

static void creeper(int amount)
{
    if (!amount) return;
    int size = 14 + (amount * 38 >> 8);
    int unit = size >> 3, cx = 52 + (amount * 36 >> 8);
    int y = 70 - (amount * 40 >> 8), x = cx - size / 2;
    int c = mix(0x51b37b, GREEN, amount);
    int cheek = mix(0x093622, 0x107144, amount);
    int body = size * 3 / 4;
    box(cx - body / 2, y + size - 1, body, size + 5, c, 0x001c10);
    fill(cx - unit, y + size + unit, unit, unit, cheek);
    fill(cx, y + size + unit * 3, unit * 2, unit, cheek);
    box(x - 1, y - 1, size + 2, size + 2, BLACK, BLACK);
    box(x, y, size, size, c, cheek);
    fill(x + unit, y + unit, unit, unit, c);
    fill(x + size - 3 * unit, y + 2, unit * 2, unit, 0x194b32);
    fill(cx - 3 * unit, y + size / 4, 2 * unit, 2 * unit, BLACK);
    fill(cx + unit, y + size / 4, 2 * unit, 2 * unit, BLACK);
    fill(cx - unit, y + size / 2, 2 * unit, 2 * unit, BLACK);
    fill(cx - 2 * unit, y + size / 2 + unit, 4 * unit, unit, BLACK);
    fill(cx - 2 * unit, y + size / 2 + 2 * unit, unit, unit, BLACK);
    fill(cx + unit, y + size / 2 + 2 * unit, unit, unit, BLACK);
}

static void archer(int amount)
{
    if (!amount) return;
    int c = mix(0x909ea9, WHITE, amount);
    /* Legs, spine, three open ribs and the far arm. */
    line(273, 68, 267, 92, 4, BONE); line(279, 68, 285, 92, 4, BONE);
    fill(262, 90, 7, 3, BONE); fill(280, 90, 7, 3, BONE);
    fill(274, 40, 4, 31, c); fill(268, 68, 16, 4, c);
    for (int i = 0; i < 3; i++) fill(267 + i, 49 + i * 6, 18 - i * 2, 3, BONE);
    line(284, 47, 292, 58, 4, BONE); line(292, 58, 267, 47, 4, BONE);
    box(262, 18, 27, 24, c, BLACK);
    fill(264, 20, 23, 6, c); fill(264, 25, 2, 8, BONE);
    fill(272, 25, 6, 6, c); fill(284, 25, 3, 7, c);
    fill(264, 31, 23, 3, c); fill(273, 31, 3, 3, BLACK);
    fill(268, 37, 13, 6, c);
    for (int i = 0; i < 3; i++) fill(270 + i * 4, 37, 1, 3, BLACK);
    line(271, 46, 244, 52, 4, c);
    line(248, 32, 240, 41, 3, 0xe7b27b); line(240, 40, 244, 59, 3, 0xe7b27b);
    line(244, 58, 255, 65, 3, 0xe7b27b);
    line(248, 32, 263, 45, 1, BONE); line(263, 45, 255, 65, 1, BONE);
    /* The tip never crosses x=200. Steve's temple ends at x=192. */
    int x = 236 - (36 * amount >> 8), y = 52 + (9 * amount >> 8);
    line(x, y, x + 26, y - 6, 2, WHITE);
    line(x, y, x + 6, y - 6, 2, WHITE); line(x, y, x + 8, y + 3, 2, WHITE);
    line(x + 21, y - 5, x + 25, y - 10, 2, WHITE);
    line(x + 21, y - 5, x + 27, y - 2, 2, WHITE);
}

static void portrait(int blue)
{
    int y = 30 - lift;
    /* Dark knockout behind the shoulders isolates the silhouette even in lava. */
    fill(94, y + 61, 132, 69 + lift, BLACK);
    box(96, y + 63, 128, 36, BLUE, 0x092142);
    box(96, y + 96, 32, 34 + lift, SKIN, 0x341d15); box(192, y + 96, 32, 34 + lift, SKIN, 0x341d15);
    fill(101, y + 101, 5, 13, 0x6c3e29); fill(211, y + 109, 5, 14, 0x6c3e29);
    box(127, y + 63, 66, 67 + lift, BLUE, 0x103878);
    fill(130, y + 66, 5, 37, 0x1957a9); fill(184, y + 87, 6, 30, 0x0a2956);
    fill(144, y + 64, 32, 6, BLUE); fill(151, y + 70, 18, 6, BLUE);
    fill(152, y + 64, 16, 5, 0x995033);
    fill(129, y + 124, 32, 4, BLUE); fill(158, y + 120, 32, 4, BLUE);
    fill(126, y - 2, 68, 67, BLACK);
    box(128, y, 64, 64, SKIN, 0x45271e);
    fill(128, y, 64, 16, HAIR); fill(128, y + 15, 8, 9, HAIR); fill(184, y + 15, 8, 9, HAIR);
    fill(130, y + 2, 60, 12, 0x201612); fill(136, y + 6, 8, 8, 0x40261d);
    fill(166, y + 2, 14, 6, 0x40261d);
    fill(136, y + 25, 16, 3, 0xa56444); fill(168, y + 25, 16, 3, 0xa56444);
    int iris = mix(BLUE, WHITE, blue);
    fill(136, y + 32, 8, 8, WHITE); fill(144, y + 32, 8, 8, iris);
    fill(168, y + 32, 8, 8, iris); fill(176, y + 32, 8, 8, WHITE);
    fill(152, y + 40, 16, 8, 0x9d523b);
    fill(144, y + 48, 32, 14, 0x21110e); fill(152, y + 48, 16, 6, 0xd1805a);
    fill(144, y + 47, 2, 15, HAIR); fill(174, y + 47, 2, 15, HAIR);
    if (blue > 100) {
        int cut = (blue - 96) / 8;
        int r = (clock_ms / 95 * 13u) % 9;
        fill(136 - cut, y + 34, cut, 2, iris); fill(184, y + 37, cut / 2, 2, iris);
        if (blue > 160) {
            fill(121 + r, y + 15, 12, 2, BLACK); fill(116 + r, y + 14, cut, 2, BLUE);
            fill(179, y + 46, 15, 2, BLACK); fill(183 + r, y + 45, cut, 2, WHITE);
            fill(132 + r, y + 85, cut * 2, 3, BLACK); fill(121 + r, y + 86, cut, 2, BLUE);
        }
        if (blue > 220) {
            fill(158 + r, y + 8, cut, 2, WHITE); fill(198 - r, y + 28, 7, 2, BLUE);
            fill(119, y + 42, 12, 2, WHITE); fill(172 + r, y + 104, cut, 2, BLUE);
        }
    }
}

static void init(void *scr)
{
    (void)scr;
    for (int i = 0; i < OP1_VOICES; ++i) { previous[i] = sc_meter[i]; age[i] = 1000; }
    clock_ms = pulse = lift = 0;
}

static void update(void *scr, int dt)
{
    int16_t k[4];
    op1_synth_knobs_live(OP1_SCREEN_SLOT & 7, k);
    op1_screen_draw(scr, dt);
    raster = op1_raster();
    int delta = dt < 1 || dt > 100 ? 33 : dt;
    int loud = 0, youngest = 1000;
    for (int i = 0; i < OP1_VOICES; ++i) {
        uint32_t m = sc_meter[i];
        if (m != previous[i]) loud += m & 65535;
        if ((m ^ previous[i]) & 0xff0000) age[i] = 0;
        else if (age[i] < 900) age[i] += delta;
        if (age[i] < youngest) youngest = age[i];
        previous[i] = m;
    }
    int active = loud > 12;
    if (active) clock_ms += delta;
    pulse = loud > 16384 ? 256 : loud >> 6;
    lift = active && youngest < 180 ? 3 - youngest / 60 : 0;
    int heat = (k[3] + 127) >> 7;
    sky(heat);
    landscape(heat, 0);
    creeper((k[1] + 127) >> 7);
    archer((k[2] + 127) >> 7);
    landscape(heat, 1);
    portrait((k[0] + 127) >> 7);
    if (active) for (int i = 0; i < OP1_VOICES; ++i) if (age[i] < 840) {
        int x = (i & 1) ? 200 + i * 4 : 116 - i * 4;
        int y = 89 - age[i] / 11;
        int color = mix(WHITE, heat > 140 ? RED : BLUE, age[i] / 4);
        fill(x, y, 4, 4, color); fill(x + 6, y + 6, 2, 2, color);
    }
}

const op1_screen_t SCREEN_sinecraft = { init, update };
