/* Sinecraft — after Flan's example.kra. Copyright (C) 2026 Flan.
 * GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
 * Lines are shared by the device and the desktop host. Units: 320 x 160. */
#include "sinecraft.h"

enum { BLACK = 0, BLUE = 0x519fff, GREEN = 0x00ed95, WHITE = 0xf5f6ff,
       RED = 0xff375d, ICE = 0xb4daff, INK = 0x465b9d, GOLD = 0xe8b578,
       COPPER = 0xad6c46, BONE = 0x989ab5 };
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

static void sky(int heat)
{
    int t = convert(heat, 0);
    int disk = mix(0x758fff, RED, t), rim = mix(0x444e88, 0x953045, t);
    int light = mix(WHITE, 0xffb060, t);
    /* Broken lunar halo. The two ends vanish behind distant peaks. */
    for (int i = -14; i < 14; i++) {
        int a = i * 128;
        stroke(orbit(51, a), orbit(51, a+128), MEDIUM, disk);
        if (i < -1 || i > 0) stroke(orbit(59, a), orbit(59, a+128), FINE, rim);
        if (i % 2 == 0 && i) stroke(orbit(55, a), orbit(i % 4 ? 57 : 62, a), FINE, disk);
    }
    star(160, 14, 4, light);
    star(35, 13, 3, light); star(83, 37, 2, ICE); star(217, 19, 3, light);
    star(299, 31, 2, light); star(19, 46, 2, ICE);
    static const uint16_t dust[][2] = {{10,24},{49,38},{68,17},{90,12},{118,20},
        {184,10},{203,30},{231,45},{254,18},{287,14},{307,53},{277,42},{97,58}};
    for (unsigned i = 0; i < sizeof dust / sizeof dust[0]; ++i) {
        int dy = (int)((clock_ms / 100 + i*5) % 9) * t >> 8;
        fill(dust[i][0], dust[i][1]-dy, 1, i % 3 ? 1 : 2, light);
    }
    int cloud = mix(0x686b86, 0xb23c4f, t);
    int drift = (op1_sin(clock_ms >> 2) * 6) >> 15;
    PATH(48+drift,25,cloud,FINE, -32,0,-8,0,-6,2,-8,4,-17,4,-19,6,-17,8,15,8, UP, 1,4,25,4);
    PATH(270-drift,15,cloud,FINE, 5,0,29,0, UP, 12,4,-9,4,-11,6,-9,8,0,8,2,10,0,12,-28,12);
    /* Angular ridges and snow cuts; subdued behind the block silhouettes. */
    int ridge = mix(0x484471, 0x773147, convert(heat, 18));
    PATH(0,0,ridge,FINE, 4,73,26,60,40,67,64,47,83,64,94,58,114,73,127,69,
        UP, 64,47,60,57,65,61,61,67, UP, 40,67,49,71, UP, 88,68,83,64);
    PATH(196,0,ridge,FINE, 0,74,21,62,31,67,54,47,75,64,93,55,120,73,
        UP, 54,47,54,56,61,63, UP, 31,67,23,73, UP, 93,55,88,64);
    int snow = mix(0x8183ad, 0xff6945, t);
    PATH(64,47,snow,FINE, -11,9,0,0,10,9, UP, -6,6,-2,6,0,9,3,7,6,8);
    PATH(250,47,snow,FINE, -10,9,0,0,10,8, UP, -5,5,0,8,3,6);
}

/* A winding river through a cutaway of grass blocks. Each ledge has its
 * own contour, depth and staggered root line. */
static void valley(int heat)
{
    int back = convert(heat, 46), far = mix(0x307268, 0xad293f, back);
    PATH(0,0,far,FINE, 4,80,22,80,22,76,50,76,50,81,60,81,60,74,77,74,77,78,98,78,98,85,126,85,
        UP, 78,82,91,82, UP, 63,78,70,78, UP, 83,88,116,88);
    PATH(196,0,far,FINE, 0,85,22,85,22,79,38,79,38,74,57,74,57,78,80,78,80,73,94,73,94,79,120,79,
        UP, 7,89,32,89, UP, 42,78,50,78);
    int leaf = mix(0x18c588, RED, convert(heat, 61));
    int trunk = mix(0x997057, 0xb64743, back);
    fill(12,54,30,24,BLACK);
    PATH(27,52,leaf,MEDIUM, -14,21,-14,7,-9,7,-9,1,8,1,8,7,14,7,14,20,5,20,
        UP, 1,17,-6,17,-6,21,-14,21, UP, -9,7,-3,7, UP, 1,5,5,5,5,10,10,10);
    PATH(26,69,trunk,MEDIUM, -3,18,-3,0, UP, 4,18,4,0,11,-6);
    PATH(26,69,leaf,FINE, -4,-3,-8,-3,-8,-6, UP, 1,-9,1,-6);
    /* Pairs of small pines on the opposite bank. */
    for (int i = 0; i < 3; ++i) {
        int x = 281 + i*12, y = i == 1 ? 49 : 58 + i*2;
        line(x, y, x, 87, FINE, far);
        for (int j = 0; j < (i == 1 ? 4 : 3); j++) {
            int r = 3+j, top = y + j*6;
            line(x-r, top+r, x, top, MEDIUM, leaf);
            line(x, top, x+r, top+r, MEDIUM, leaf);
        }
    }
    int moss = mix(0x00c583, RED, convert(heat, 91));
    int rock = mix(0x505270, 0x9f3044, convert(heat, 115));
    int glint = mix(moss, mix(0xafffde, 0xffc66b, back), pulse >> 1);
    PATH(0,0,moss,MEDIUM, 4,87,38,87,47,82,62,82, UP, 38,87,38,99,50,99,50,105,72,105,72,111,98,111,
        UP, 4,92,12,92,12,96,16,96,16,92,25,92, UP, 32,92,38,92);
    PATH(0,0,rock,FINE, 4,116,14,116,14,113,30,113,30,120,54,120,54,127,76,127,
        UP, 10,109,10,102,14,102, UP, 19,100,23,100, UP, 38,102,38,109, UP, 50,108,50,114,
        UP, 72,114,72,119,81,119);
    PATH(220,0,moss,MEDIUM, 0,108,22,108,22,101,37,101,37,92,49,86,96,86,
        UP, 37,92,79,92,87,86, UP, 79,92,79,99,96,99);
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
    PATH(26,87,water,MEDIUM, 0,0,0,28,-3,31, UP, 7,0,7,28,10,31, UP, -5,31,13,31);
    PATH(276,92,water,MEDIUM, 0,0,0,25,-3,28, UP, 8,0,8,24,12,28, UP, -6,28,16,28);
    int flow = clock_ms / 90 % 14;
    fill(29, 89+flow, 1, 9, foam); fill(280, 94+flow, 1, 8, foam);
    int near = convert(heat, 176), grass = mix(GREEN, RED, near);
    int earth = mix(0x545674, 0xa33244, near);
    PATH(0,0,earth,FINE, 3,133,21,133,21,138,33,138,33,146,41,146,41,154,62,154,
        UP, 68,154,68,143,80,143,80,134,87,130,112,130, UP, 80,134,103,134);
    PATH(220,0,earth,FINE, 0,141,23,141,23,150,38,150,38,154, UP, 58,154,74,154,74,145,89,145,89,133,96,133);
    PATH(0,0,grass,MEDIUM, 3,133,21,133,21,138,33,138, UP, 68,143,80,143,80,134,100,134,
        UP, 6,124,11,130, UP, 14,130,14,121, UP, 17,130,20,126, UP, 72,140,69,136, UP, 75,140,76,133);
    PATH(220,0,grass,MEDIUM, 4,141,23,141,23,150,38,150, UP, 74,145,89,145,89,133,96,133,
        UP, 8,132,12,138, UP, 15,138,14,128, UP, 18,138,22,134, UP, 81,142,80,135, UP, 84,142,87,137);
    /* Two tiny stepping flowers become sparks over the lava. */
    PATH(26,137,grass,FINE, 0,0,0,-7, UP, 0,-2,4,-5);
    PATH(296,151,grass,FINE, 0,0,0,-13, UP, 0,-5,-4,-8);
    int poppy = mix(RED, 0xffb359, near);
    fill(23,127,6,3,poppy); fill(25,125,2,2,poppy);
    fill(293,135,6,3,poppy); fill(295,133,2,2,poppy);
}

static void creeper(int amount)
{
    if (!amount) return;
    int size = 16 + (amount * 36 >> 8);
    int u = (size+4) >> 3, cx = 54 + (amount * 36 >> 8);
    int y = 74 - (amount * 44 >> 8), x = cx - size/2;
    int c = mix(0x3c9970, GREEN, amount), shade = mix(0x164837,0x008252,amount);
    int bottom = y+size, side = size/7;
    fill(x-2,y-side-2,size+side+4,size+side+4,BLACK);
    fill(cx-size/3-2,bottom,size*2/3+4,size+3,BLACK);
    for (int s = -1; s <= 1; s += 2) {
        int edge = cx+s*size/3;
        line(edge,bottom,edge,bottom+size,MEDIUM,shade);
        line(edge,bottom+size,edge-s*u,bottom+size,FINE,c);
        int eye = cx+s*2*u;
        fill(eye-u,y+2*u,u*2,u*2,c);
        if (u >= 4) fill(eye-u+2,y+2*u+2,2*u-4,2*u-4,shade);
    }
    line(x,y,x+size,y,MEDIUM,c); line(x,y,x,bottom,MEDIUM,c);
    line(x+size,y,x+size,bottom,MEDIUM,c); line(x,bottom,x+size,bottom,MEDIUM,c);
    line(x,y,x+side,y-side,FINE,shade); line(x+side,y-side,x+side+size,y-side,FINE,shade);
    line(x+size,y,x+size+side,y-side,FINE,c); line(x+size+side,y-side,x+size+side,bottom-side,FINE,shade);
    line(x+size+side,bottom-side,x+size,bottom,FINE,shade);
    int mouth = y+size/2;
    fill(cx-u,mouth,2*u,2*u,c);
    fill(cx-2*u,mouth+u,u,2*u,c); fill(cx+u,mouth+u,u,2*u,c);
    if (u >= 4) {
        fill(cx-u+2,mouth+2,2*u-4,u,shade);
        fill(cx-2*u+2,mouth+u+2,4*u-4,u-3,shade);
    }
    if (size >= 30) {
        PATH(cx,bottom,shade,FINE, -4,1,-4,6,2,6,2,11, UP, 6,16,0,16,0,22,-6,22,-6,27,
            UP, -9,10,-9,14,-5,14, UP, 6,4,10,4);
        PATH(x,y,shade,FINE, 3,9,3,4,9,4, UP, 13,3,13,6,18,6);
        for (int i = 0; i < 4; i++) line(x+size+2,y+4*i+3,x+size+side-1,y+4*i,FINE,shade);
    }
}

static void archer(int amount)
{
    if (!amount) return;
    int c = mix(0xbbc3d4, WHITE, amount);
    fill(264,19,30,66,BLACK);
    fill(248,35,18,31,BLACK);
    /* The angled skull, the rib cage, the two knees bent in opposition. */
    PATH(276,23,c,MEDIUM, -11,0,10,0,10,17,6,17,6,21,-7,21,-7,17,-11,17,-11,0,
        UP, -2,12,0,12,0,14, UP, -7,17,6,17);
    PATH(276,23,BONE,FINE, -11,0,-6,-3,15,-3,15,14,10,17, UP, 10,0,15,-3,
        UP, -4,17,-4,20, UP, -1,17,-1,20, UP, 2,17,2,20);
    fill(268,30,5,4,c); fill(277,30,5,4,c);
    PATH(276,44,BONE,MEDIUM, 0,0,1,21, UP, -5,21,-8,30,-8,40,-12,40,
        UP, 5,21,10,29,13,40,9,40, UP, 7,4,18,11,14,14,-9,4);
    PATH(276,44,c,MEDIUM, -6,20,7,20,5,24,-4,24,-6,20, UP, -6,25,-10,31,-10,38,
        UP, 6,24,8,30,11,37, UP, -6,3,-24,5,-24,8,-7,6);
    for (int i = 0; i < 3; ++i) {
        int y = 50+i*4;
        line(268+i,y,283-i,y,MEDIUM,c); line(268+i,y,268+i,y+2,FINE,c);
    }
    /* Bow limbs, grip, string and arrow. Tip stops eight units from temple. */
    PATH(250,51,GOLD,BOLD, 4,-20,4,-16,-2,-10,-3,-3,-1,4,3,10,10,14,12,17);
    PATH(250,51,BONE,FINE, 4,-19,16,-4,12,16);
    int x = 240 - (40 * amount >> 8), y = 53 + (11 * amount >> 8);
    /* Leave a dark gap where the arrow crosses the halo and mountains. */
    line(x-2,y,x+29,y-7,OP1_Q10(12),BLACK);
    PATH(x,y,WHITE,MEDIUM, 0,0,24,-6, UP, 0,0,5,-5,7,2,0,0,
         UP, 18,-4,21,-9,26,-10,23,-6,28,-3,23,-2,18,-4);
}

static void portrait(int blue)
{
    int y = 34 - lift;
    /* Foreground knockout and drop shoulders. The staggered seams carry
     * the knob blue; leave the planes of the shirt and face almost black. */
    fill(96,y+62,128,64+lift,BLACK);
    fill(124,y-3,72,70,BLACK);
    PATH(160,y,BLUE,BOLD, -62,93,-62,69,-53,63,-24,63, UP, 24,63,53,63,62,69,62,93,
         UP, -62,93,-32,93,-32,115, UP, 62,93,32,93,32,115,
         UP, -32,93,-32,71, UP, 32,93,32,71);
    PATH(160,y,INK,MEDIUM, -62,69,-38,69,-32,73, UP, 62,69,38,69,32,73,
         UP, -56,73,-56,88,-47,88, UP, 56,73,56,88,47,88,
         UP, -28,88,-28,109,-20,109,-20,114, UP, 28,79,28,101,21,101,21,111);
    PATH(160,y,ICE,FINE, -58,69,-39,69, UP, 58,69,39,69, UP, -62,89,-33,89, UP, 33,89,62,89);
    PATH(160,y,GOLD,MEDIUM, -60,95,-60,114, UP, -34,95,-34,108, UP, 60,95,60,114, UP, 34,95,34,108);
    PATH(160,y,COPPER,FINE, -56,99,-56,109, UP, 56,99,56,109, UP, 43,101,43,105,48,105);
    PATH(160,y,BLUE,MEDIUM, -22,64,-22,70,-14,70,-14,76,-7,76,-7,81,7,81,7,76,14,76,14,70,22,70,22,64,
         UP, -31,116,-4,116,-4,112,15,112,15,116,30,116);
    PATH(160,y,ICE,FINE, -17,65,-17,67,-10,67,-10,72,10,72,10,67,17,67,17,65);
    PATH(160,y,INK,FINE, -11,88,-11,98,-6,98,-6,106, UP, 15,87,15,94,10,94,10,100);
    for (int i = 0; i < 4; ++i) {
        int d = i*4;
        line(133+d, y+71+d, 133+d, y+77+d, FINE,INK);
        line(187-d, y+71+d, 187-d, y+77+d, FINE,INK);
    }
    /* Crown and temple edges, with short cuts in the hair. */
    PATH(160,y,BLUE,BOLD, -32,24,-32,0,32,0,32,24);
    PATH(160,y,COPPER,MEDIUM, -32,24,-25,24,-25,15,-9,15,-9,18,6,18,6,15,25,15,25,24,32,24);
    PATH(160,y,INK,FINE, -28,19,-28,4,-12,4, UP, 0,4,27,4,27,11, UP, -17,4,-17,10,-10,10);
    for (int i = 0; i < 4; i++) line(171+4*i,y+7,171+4*i,y+12,FINE,COPPER);
    PATH(160,y,GOLD,MEDIUM, -32,24,-32,62,-17,62, UP, 32,24,32,62,17,62,
         UP, -7,39,-7,45,7,45,7,39, UP, -8,51,8,51);
    PATH(160,y,COPPER,MEDIUM, -16,62,-16,46,-8,46,-8,50, UP, 16,62,16,46,8,46,8,50,
         UP, -28,28,-10,28, UP, 10,28,28,28, UP, -3,41,5,41);
    PATH(160,y,BLUE,MEDIUM, -18,62,-18,64,18,64,18,62, UP, -25,44,-25,49,-20,49, UP, 25,44,25,49,20,49);
    for (int i = -3; i <= 3; ++i) line(160+i*4, y+55, 160+i*4, y+60,FINE,COPPER);
    int iris = mix(BLUE,WHITE,blue);
    for (int s = -1; s <= 1; s += 2) {
        int x = 160 + s*16;
        fill(x-8,y+32,16,7,WHITE);
        fill(x-4-s*4,y+32,8,7,iris);
        fill(x-2-s*4,y+34,4,5,mix(0x193b9b,WHITE,blue));
    }
    if (blue > 100) {
        int cut = (blue - 96) / 8;
        int r = (clock_ms / 95 * 13u) % 9;
        fill(136-cut,y+34,cut,1,iris); fill(184,y+37,cut/2,1,iris);
        if (blue > 160) {
            fill(121+r,y+15,12,2,BLACK); fill(116+r,y+14,cut,2,BLUE);
            fill(179,y+46,15,2,BLACK); fill(183+r,y+45,cut,1,WHITE);
            fill(132+r,y+85,cut*2,3,BLACK); fill(121+r,y+86,cut,1,BLUE);
        }
        if (blue > 220) {
            fill(158+r,y+8,cut,1,WHITE); fill(198-r,y+28,7,1,BLUE);
            fill(119,y+42,12,1,WHITE); fill(172+r,y+104,cut,2,BLUE);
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
