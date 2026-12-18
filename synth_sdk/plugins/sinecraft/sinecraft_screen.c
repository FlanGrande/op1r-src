/* Sinecraft — after Flan's example.kra. Copyright (C) 2026 Flan.
 * GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
 * Lines are shared by the device and the desktop host. Units: 320 x 160. */
#include "sinecraft.h"

enum { BLACK = 0, BLUE = 0x519fff, GREEN = 0x00ed95, WHITE = 0xf5f6ff,
       RED = 0xff375d, ICE = 0xb4daff, GOLD = 0xe8b578, COPPER = 0xad6c46,
       LAVA = 0xff602a, EMBER = 0xffba50, BRICK = 0xb63550 };
enum { HAIRLINE = 832, FINE = 1060, MEDIUM = 1360, BOLD = 1710 }; /* Q10 */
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

static void stroke(op1_pt a, op1_pt b, int w, int rgb)
{
    const uint8_t col[4] = {rgb >> 16, rgb >> 8, rgb, 255};
    op1_raster_line(raster, &a, &b, w, col);
}

static void line(int x, int y, int u, int v, int w, int rgb)
{
    stroke((op1_pt){OP1_Q10(x), OP1_Q10(y)}, (op1_pt){OP1_Q10(u), OP1_Q10(v)}, w, rgb);
}

/* Solid strokes only for silhouettes, tiny highlights and the eyes. */
static void fill(int x, int y, int w, int h, int rgb)
{
    int mid = OP1_Q10(y) + h * 512;
    stroke((op1_pt){OP1_Q10(x), mid}, (op1_pt){OP1_Q10(x+w), mid}, OP1_Q10(h), rgb);
}

/* Store local coordinates in ROM. Break a path with UP, avoiding hundreds
 * of individual calls and keeping the vertex lists out of the GUI stack. */
#define PEN_UP (-32768)
#define UP PEN_UP,0
#define PATH(x,y,c,w,...) do { static const int16_t points[] = {__VA_ARGS__}; \
    path(x, y, c, w, points, sizeof points / sizeof *points); } while (0)
static void path(int x, int y, int c, int w, const int16_t *p, int len)
{
    for (int i = 2; i < len; i += 2)
        if (p[i] != PEN_UP && p[i-2] != PEN_UP)
            line(x+p[i-2], y+p[i-1], x+p[i], y+p[i+1], w, c);
}

static void star(int x, int y, int r, int c)
{
    line(x-r, y, x+r, y, FINE, c);
    line(x, y-r-1, x, y+r+1, FINE, c);
    if (r > 2) fill(x-1, y-1, 2, 2, c);
}

/* Far hills change before the islands, then the foreground shoreline. */
static int convert(int heat, int depth)
{
    int t = (heat - depth) * 4;
    return t < 0 ? 0 : t > 256 ? 256 : t;
}

static op1_pt orbit(int radius, int angle)
{
    return (op1_pt){OP1_Q10(160) + ((op1_sin(angle) * radius) >> 5),
                    OP1_Q10(75) - ((op1_sin(angle + 2048) * radius) >> 5)};
}

/* Different silhouettes replace each other at different depths. Fade each
 * through black so both outlines never compete for the same few pixels. */
static int reveal(int color, int stage)
{
    int fade = stage - 128;
    return mix(BLACK, color, 2 * (fade < 0 ? -fade : fade));
}

static void moonlight(int t)
{
    int disk = reveal(0x758fff,t), rim = reveal(0x444e88,t);
    int light = reveal(WHITE,t);
    /* Broken lunar halo. The two ends vanish behind distant peaks. */
    for (int i = -14; i < 14; i++) {
        int a = i * 128;
        stroke(orbit(51, a), orbit(51, a+128), MEDIUM, disk);
        if (i < -1 || i > 0) stroke(orbit(59, a), orbit(59, a+128), FINE, rim);
        if (i % 2 == 0 && i) stroke(orbit(55, a), orbit(i % 4 ? 57 : 62, a), FINE, disk);
    }
    star(160, 14, 4, light);
    star(35, 13, 3, light); star(83, 37, 2, light); star(217, 19, 3, light);
    star(299, 31, 2, light); star(19, 46, 2, light);
    int cloud = reveal(0x686b86,t);
    int drift = (op1_sin(clock_ms >> 2) * 6) >> 15;
    PATH(48+drift,25,cloud,FINE, -32,0,-8,0,-6,2,-8,4,-17,4,-19,6,-17,8,15,8, UP, 1,4,25,4);
    PATH(270-drift,15,cloud,FINE, 5,0,29,0, UP, 12,4,-9,4,-11,6,-9,8,0,8,2,10,0,12,-28,12);
}

static void cavern(int t)
{
    /* Broken netherrack ceiling, glowstone teeth and two falling lava seams. */
    int rock = reveal(BRICK,t), hot = reveal(LAVA,t), glow = reveal(EMBER,t);
    PATH(0,0,rock,MEDIUM, 4,20,18,20,18,13,43,13,43,8,77,8,77,16,96,16,96,24,104,24,
         104,11,128,11,128,6,152,6,152,12,169,12,169,7,196,7,196,16,209,16,209,10,
         241,10,241,18,259,18,259,8,291,8,291,14,308,14,308,23,316,23);
    PATH(0,0,hot,FINE, 32,13,32,25,38,25,38,13, UP, 79,12,89,12, UP, 110,15,117,15,117,20,123,20,
         UP, 154,12,154,18,162,18,162,22,167,22,167,12, UP, 281,8,281,19,286,19,286,8);
    fill(34,18,2,5,glow); fill(156,14,4,3,glow); fill(163,16,2,4,glow);
    fill(283,11,2,5,glow);
    PATH(0,0,hot,MEDIUM, 52,8,52,67, UP, 58,8,58,67, UP, 244,18,244,57, UP, 248,18,248,57);
    int drop = clock_ms / 100;
    fill(54,12+drop%42,2,10,glow); fill(246,22+(drop+12)%26,1,7,glow);
}

static void sky(int heat)
{
    int t = convert(heat, 8);
    if (t < 128) moonlight(t); else cavern(t);
    static const uint16_t dust[][2] = {{10,28},{45,41},{68,27},{92,38},{118,26},
        {184,26},{204,38},{231,28},{254,42},{290,34},{307,53},{277,42},{97,58}};
    for (unsigned i = 0; i < sizeof dust / sizeof dust[0]; ++i) {
        int dy = (int)((clock_ms / 100 + i*5) % 12) * t >> 8;
        fill(dust[i][0], dust[i][1]-dy, 1, i % 3 ? 1 : 2, mix(WHITE,EMBER,t));
    }
}

static void peaks(int t)
{
    int ridge = reveal(0x58547d,t), snow = reveal(0x969bc9,t);
    PATH(0,0,ridge,FINE, 4,70,20,70,20,64,43,64,43,59,54,59,54,52,63,52,63,46,74,46,
         74,53,81,53,81,61,89,61,89,66,97,66,97,59,105,59,105,68,115,68,115,73,125,73);
    PATH(0,0,ridge,FINE, 196,73,209,73,209,67,218,67,218,59,229,59,229,63,238,63,238,54,
         246,54,246,46,260,46,260,52,267,52,267,61,275,61,275,68,303,68,303,74,316,74);
    PATH(0,0,snow,FINE, 54,52,63,52,63,46,74,46,74,53,81,53, UP, 61,56,69,56,69,59,75,59,
         UP, 238,54,246,54,246,46,260,46,260,52,267,52, UP, 248,57,256,57,256,54);
}

static void fortress(int t)
{
    int basalt = reveal(0x922942,t), rim = reveal(0xe24055,t), fire = reveal(EMBER,t);
    /* Sheer basalt columns on the left, bridge spanning the right ravine. */
    PATH(0,0,basalt,MEDIUM, 4,67,16,67,16,54,25,54,25,64,39,64,39,60,47,60,47,67,65,67,
         65,50,72,50,72,38,78,38,78,71,86,71,86,56,97,56,97,65,113,65,113,48,125,48);
    PATH(0,0,rim,FINE, 68,57,68,72, UP, 75,42,75,50, UP, 106,65,106,76, UP, 44,70,63,70);
    PATH(0,0,basalt,MEDIUM, 196,62,229,62,229,67,233,67,233,81,239,81,239,67,243,67,243,62,
         265,62,265,67,269,67,269,76,275,76,275,67,279,67,279,62,316,62);
    PATH(0,0,rim,FINE, 196,55,209,55, UP, 229,55,291,55, UP, 311,55,316,55);
    for (int x = 209; x <= 291; x += 82) {
        PATH(x,0,rim,MEDIUM, 0,55,0,36,5,36,5,40,9,40,9,36,13,36,13,40,17,40,17,36,21,36,21,55);
        PATH(x,0,basalt,FINE, 2,62,2,78, UP, 18,62,18,78, UP, 0,44,21,44);
        fill(x+5,48,2,5,fire); fill(x+13,48,2,5,fire);
    }
}

static void grove(int t)
{
    int leaf = reveal(0x18c588,t), trunk = reveal(COPPER,t);
    fill(12,53,30,24,BLACK);
    PATH(27,52,leaf,MEDIUM, -14,21,-14,7,-9,7,-9,1,8,1,8,7,14,7,14,21,-14,21);
    PATH(26,73,trunk,MEDIUM, -3,14,-3,0, UP, 4,14,4,0);
    for (int i = 0; i < 2; ++i) {
        int x = i ? 303 : 285, y = i ? 61 : 50;
        fill(x-9,y,18,36-(y-50),BLACK);
        PATH(x,y,leaf,MEDIUM, -8,19,-8,13,-5,13,-5,6,-3,6,-3,0,3,0,3,6,5,6,5,13,8,13,8,19,-8,19);
        line(x,y+19,x,86,MEDIUM,trunk);
    }
}

static void fungi(int t)
{
    /* A crimson fungus with weeping vines; a smaller cap on the far bank. */
    int cap = reveal(RED,t), stem = reveal(0xb73960,t), light = reveal(EMBER,t);
    fill(7,42,35,36,BLACK);
    PATH(24,42,cap,MEDIUM, -16,17,-16,7,-10,7,-10,1,11,1,11,7,17,7,17,17,-16,17,
         UP, -12,17,-12,29, UP, -8,17,-8,23, UP, 13,17,13,32);
    PATH(24,59,stem,MEDIUM, -3,28,-3,0, UP, 4,28,4,0);
    fill(18,52,4,4,light); fill(29,47,3,3,light);
    fill(297,66,17,16,BLACK);
    PATH(305,67,cap,MEDIUM, -8,8,-8,3,-4,3,-4,0,5,0,5,3,9,3,9,8,-8,8, UP, 0,8,0,19);
    fill(307,71,2,2,light);
}

/* A winding river through a cutaway of grass blocks. Each ledge has its
 * own contour, depth and staggered root line. */
static void valley(int heat)
{
    int hills = convert(heat, 40);
    if (hills < 128) peaks(hills); else fortress(hills);
    int back = convert(heat, 46), far = mix(0x307268, 0xad293f, back);
    PATH(0,0,far,FINE, 4,80,22,80,22,76,50,76,50,81,60,81,60,74,77,74,77,78,98,78,98,85,126,85,
        UP, 78,82,91,82, UP, 63,78,70,78, UP, 83,88,116,88);
    PATH(196,0,far,FINE, 0,85,22,85,22,79,38,79,38,74,57,74,57,78,80,78,80,73,94,73,94,79,120,79,
        UP, 7,89,32,89, UP, 42,78,50,78);
    int trees = convert(heat, 76);
    if (trees < 128) grove(trees); else fungi(trees);
    int moss = mix(0x00c583, RED, convert(heat, 91));
    int rock = mix(0x505270, 0x9f3044, convert(heat, 115));
    int glint = mix(moss, mix(0xafffde, 0xffc66b, back), pulse >> 1);
    PATH(0,0,moss,MEDIUM, 4,87,43,87,43,82,62,82, UP, 38,87,38,99,50,99,50,105,72,105,72,111,98,111,
        UP, 4,92,12,92,12,96,16,96,16,92,25,92, UP, 32,92,38,92);
    PATH(0,0,rock,FINE, 4,116,14,116,14,113,30,113,30,120,54,120,54,127,76,127,
        UP, 10,109,10,102,14,102, UP, 19,100,23,100, UP, 38,102,38,109, UP, 50,108,50,114,
        UP, 72,114,72,119,81,119);
    PATH(220,0,moss,MEDIUM, 0,108,22,108,22,101,37,101,37,92,45,92,45,86,96,86,
        UP, 45,92,79,92,79,99,96,99);
    PATH(220,0,rock,FINE, 22,108,22,117, UP, 37,101,37,112, UP, 78,102,78,112,87,112,87,119,96,119,
        UP, 66,103,73,103, UP, 68,109,68,114, UP, 8,124,30,124,30,119,52,119,52,114);
    PATH(220,0,glint,FINE, 38,96,45,96,45,100,49,100,49,96,56,96, UP, 64,96,74,96, UP, 24,104,33,104);
    PATH(0,0,glint,FINE, 55,109,61,109,61,113,65,113,65,109, UP, 8,83,10,86, UP, 13,86,16,81);
}

static void shore(int heat)
{
    int t = convert(heat, 124);
    int water = mix(0x426cbb, 0xfb3d28, t);
    int foam = mix(0x73cbff, 0xffb338, t);
    /* Broken reflections drift by at different speeds under the falls. */
    for (int i = 0; i < 7; ++i) {
        int y = 121 + i*5;
        int drift = (op1_sin((clock_ms >> 1) + i*1857) * 4) >> 15;
        int span = 6 + (i*7 % 15);
        int c = i % 3 ? water : foam;
        int x = 29 + drift + i*4;
        line(x-span, y, x+span, y, FINE, c);
        line(278-span-drift, y+2, 278+span-drift, y+2, FINE, c);
        if (i > 1) line(x+span+4, y, x+span+13, y, HAIRLINE, water);
    }
    PATH(26,87,water,MEDIUM, 0,0,0,31, UP, 7,0,7,31, UP, -5,31,13,31);
    PATH(276,92,water,MEDIUM, 0,0,0,28, UP, 8,0,8,28, UP, -6,28,16,28);
    int flow = clock_ms / 90 % 14;
    fill(29, 89+flow, 1, 9, foam); fill(280, 94+flow, 1, 8, foam);
    int near = convert(heat, 176), grass = mix(GREEN, RED, near);
    int earth = mix(0x545674, 0xa33244, near);
    PATH(0,0,earth,FINE, 3,133,21,133,21,138,33,138,33,146,41,146,41,154,62,154,
        UP, 68,154,68,143,80,143,80,134,100,134);
    PATH(220,0,earth,FINE, 0,141,23,141,23,150,38,150,38,154, UP, 58,154,74,154,74,145,89,145,89,133,96,133);
    PATH(0,0,grass,MEDIUM, 3,133,21,133,21,138,33,138, UP, 68,143,80,143,80,134,100,134);
    PATH(220,0,grass,MEDIUM, 4,141,23,141,23,150,38,150, UP, 74,145,89,145,89,133,96,133);
    if (near < 128) {
        PATH(0,0,grass,MEDIUM, 6,124,11,130, UP, 14,130,14,121, UP, 17,130,20,126,
             UP, 228,132,232,138, UP, 235,138,235,128, UP, 238,138,242,134);
        PATH(26,137,grass,FINE, 0,0,0,-7, UP, 0,-2,4,-5);
        PATH(296,145,grass,FINE, 0,0,0,-10, UP, 0,-3,4,-6);
        fill(23,127,6,3,RED); fill(25,125,2,2,RED);
        fill(293,132,6,3,RED); fill(295,130,2,2,RED);
    } else {
        int flame = reveal(EMBER,near);
        int h = clock_ms / 170 % 4;
        for (int i = 0; i < 2; ++i) {
            int x = i ? 234 : 12, y = i ? 140 : 132;
            fill(x-5,y-6-h,3,6+h,LAVA);
            fill(x-1,y-12+h,3,12-h,flame);
            fill(x+3,y-5,3,5,RED);
            fill(x+4,y-10-h,2,2,flame);
        }
    }
}

static void creeper(int amount)
{
    if (!amount) return;
    /* A single flat mask. Scale and shoulder overlap give the depth. */
    int half = 8 + (amount * 16 >> 8), u = (half+2) >> 2;
    int cx = 55 + (amount * 36 >> 8), cy = 82 - (amount * 26 >> 8);
    int x = cx-half, y = cy-half, size = 2*half, body = half*2/3;
    int c = mix(0x40af78, GREEN, amount);
    fill(x-2,y-2,size+4,size+4,BLACK);
    fill(cx-body-2,cy+half,2*body+4,size+2,BLACK);
    line(x,y,x+size,y,MEDIUM,c); line(x,y,x,y+size,MEDIUM,c);
    line(x+size,y,x+size,y+size,MEDIUM,c); line(x,y+size,x+size,y+size,MEDIUM,c);
    for (int s = -1; s <= 1; s += 2) {
        int edge = cx+s*body;
        line(edge,y+size,edge,y+size*2,MEDIUM,c);
        line(edge,y+size*2,edge-s*u,y+size*2,MEDIUM,c);
        fill(cx+s*2*u-u,cy-2*u,2*u,2*u,c);
    }
    fill(cx-u,cy,2*u,2*u,c);
    fill(cx-2*u,cy+u,u,2*u,c); fill(cx+u,cy+u,u,2*u,c);
}

static void archer(int amount)
{
    if (!amount) return;
    int c = mix(0xbbc3d4, WHITE, amount);
    fill(262,20,28,65,BLACK);
    fill(245,32,19,38,BLACK);
    PATH(276,23,c,MEDIUM, -11,0,11,0,11,16,7,16,7,21,-7,21,-7,16,-11,16,-11,0,
         UP, -3,18,-3,21, UP, 3,18,3,21);
    fill(268,30,5,4,c); fill(278,30,5,4,c); fill(274,35,2,2,c);
    PATH(276,44,c,BOLD, 0,0,0,22, UP, -7,10,7,10, UP, -6,16,6,16,
         UP, -6,40,-6,22,6,22,6,40, UP, -10,40,-6,40, UP, 2,40,6,40,
         UP, -26,7,-8,4,8,4,13,10);
    /* Bow limbs, grip, string and arrow. Tip stops eight units from temple. */
    PATH(250,51,GOLD,BOLD, 4,-20,4,-16,-2,-10,-3,-3,-1,4,3,10,10,14,12,17);
    PATH(250,51,ICE,FINE, 4,-19,16,-4,12,16);
    int x = 240 - (40 * amount >> 8), y = 53 + (11 * amount >> 8);
    /* Leave a dark gap where the arrow crosses the halo and mountains. */
    line(x-2,y,x+29,y-7,OP1_Q10(12),BLACK);
    PATH(x,y,WHITE,MEDIUM, 0,0,24,-6, UP, 0,0,5,-5,7,2,0,0,
         UP, 18,-4,21,-9,26,-10,23,-6,28,-3,23,-2,18,-4);
}

static void portrait(int blue)
{
    int y = 34 - lift;
    /* One outline per plane, with the blue concentrated in the shirt. */
    fill(96,y+62,128,64+lift,BLACK);
    fill(124,y-3,72,70,BLACK);
    PATH(160,y,BLUE,BOLD, -32,94,-62,94,-62,64,-32,64, UP, 32,94,62,94,62,64,32,64,
         UP, -32,76,-32,118,32,118,32,76,
         UP, -16,64,-16,71,-8,71,-8,77,8,77,8,71,16,71,16,64);
    PATH(160,y,GOLD,MEDIUM, -62,95,-62,118, UP, 62,95,62,118);
    PATH(160,y,BLUE,BOLD, -32,24,-32,0,32,0,32,24);
    PATH(160,y,COPPER,MEDIUM, -32,24,-24,24,-24,16,24,16,24,24,32,24);
    PATH(160,y,GOLD,MEDIUM, -32,24,-32,64,32,64,32,24, UP, -8,40,-8,46,8,46,8,40);
    PATH(160,y,COPPER,MEDIUM, -16,64,-16,48,-8,48,-8,54,8,54,8,48,16,48,16,64);
    int iris = mix(BLUE,WHITE,blue);
    for (int s = -1; s <= 1; s += 2) {
        int x = 160 + s*16;
        fill(x-8,y+32,16,7,WHITE);
        fill(x-4-s*4,y+32,8,7,iris);
    }
    if (blue > 100) {
        int cut = (blue - 92) / 8;
        int r = (clock_ms / 95 * 13u) % 9;
        fill(136-cut,y+34,cut,1,iris); fill(184,y+37,(cut+1)/2,1,iris);
        if (blue > 160) {
            fill(121+r,y+15,12,2,BLACK); fill(116+r,y+14,cut,2,BLUE);
            fill(179,y+46,15,2,BLACK); fill(183+r,y+45,cut,1,WHITE);
            if (blue > 220) {
                fill(124,y+85,9,3,BLACK); fill(119+r,y+86,cut,2,BLUE);
            }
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
    valley(heat);
    creeper((k[1] + 127) >> 7);
    archer((k[2] + 127) >> 7);
    shore(heat);
    portrait((k[0] + 127) >> 7);
    if (active) for (int i = 0; i < OP1_VOICES; ++i) if (age[i] < 840) {
        int x = (i & 1) ? 197 + i * 5 : 119 - i * 5;
        int y = 89 - age[i] / 11 - i%3 * 3;
        int color = mix(WHITE, heat > 140 ? RED : BLUE, age[i] / 4);
        fill(x, y, 3, 3, color); fill(x + 4, y + 6, 1, 1, color);
    }
}

const op1_screen_t SCREEN_sinecraft = { init, update };
