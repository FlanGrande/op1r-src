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
static int last_green, last_white;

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

/* Keep moving geometry in the rasterizer's native Q10 units. */
static void fill_q(int x, int y, int w, int h, int rgb)
{
    int mid = y + h/2;
    stroke((op1_pt){x, mid}, (op1_pt){x+w, mid}, h, rgb);
}

static void fill(int x, int y, int w, int h, int rgb)
{
    fill_q(OP1_Q10(x), OP1_Q10(y), OP1_Q10(w), OP1_Q10(h), rgb);
}

static void square_q(int x, int y, int size, int width, int color)
{
    op1_pt tl = {x,y}, tr = {x+size,y}, bl = {x,y+size}, br = {x+size,y+size};
    stroke(tl,tr,width,color); stroke(tr,br,width,color);
    stroke(br,bl,width,color); stroke(bl,tl,width,color);
}

/* Integer screen endpoints, Q15 position (0..32768), Q10 result. */
static int travel(int start, int end, int pos)
{
    return OP1_Q10(start) + ((end-start)*pos >> 5);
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

/* Different silhouettes replace each other at different depths. Fade each
 * through black so both outlines never compete for the same few pixels. */
static int reveal(int color, int stage)
{
    int fade = stage - 128;
    return mix(BLACK, color, 2 * (fade < 0 ? -fade : fade));
}

static void moonlight(int t, int white)
{
    int light = reveal(WHITE,t);
    star(160, 14, 4, light);
    star(35, 13, 3, light); star(83, 37, 2, light); star(213, 19, 3, light);
    star(299, 31, 2, light); star(19, 46, 2, light); star(225, 44, 2, light);
    star(113, 47, 2, light); star(194, 9, 1, light);
    int cloud = reveal(0x686b86,t);
    int drift = (op1_sin(clock_ms >> 2) * 6) >> 15;
    PATH(48+drift,25,cloud,FINE, -32,0,-8,0,-6,2,-8,4,-17,4,-19,6,-17,8,15,8, UP, 1,4,25,4);
    PATH(270-drift,15,cloud,FINE, 5,0,29,0, UP, 12,4,-9,4,-11,6,-9,8,0,8,2,10,0,12,-28,12);

    /* Shallow parabola: center y=19 at the ends and 12 above the head.
     * The moon clears both the bobbing portrait and the nearest Creeper. */
    int u = white - 16384;
    int x = travel(106,214,white), y = OP1_Q10(12) + ((u*u >> 10)*7 >> 8);
    fill_q(x-OP1_Q10(12),y-OP1_Q10(12),OP1_Q10(24),OP1_Q10(24),BLACK);
    square_q(x-OP1_Q10(10),y-OP1_Q10(10),OP1_Q10(20),MEDIUM,light);
    int crater = reveal(0x888898,t);
    square_q(x-OP1_Q10(6),y-OP1_Q10(7),OP1_Q10(3),FINE,crater);
    square_q(x+OP1_Q10(2),y-OP1_Q10(3),OP1_Q10(3),FINE,crater);
    square_q(x-OP1_Q10(5),y+OP1_Q10(3),OP1_Q10(3),FINE,crater);
}

/* One bright dash traveling inside a fall. Clip the leading segment at
 * the bottom and immediately continue the remainder at the top. */
static void flow(int x, int top, int bottom, int length, int offset, int color)
{
    int span = OP1_Q10(bottom-top);
    /* Normalized phase keeps the dash in place as the cavern opens. */
    int pos = ((clock_ms + offset) % 1024u) * (bottom-top);
    int end = pos + OP1_Q10(length);
    fill_q(OP1_Q10(x), OP1_Q10(top)+pos, FINE, (end > span ? span : end)-pos, color);
    if (end > span) fill_q(OP1_Q10(x), OP1_Q10(top), FINE, end-span, color);
}

static void cavern(int t, int hills)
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
    /* Keep the streams above the snow until the ridges recede. */
    int open = hills > 128 ? hills-128 : 0;
    int left = 50 + (16*open >> 7), right = 44 + (10*open >> 7);
    line(52,9,52,left,MEDIUM,hot); line(58,9,58,left,MEDIUM,hot);
    line(244,19,244,right,MEDIUM,hot); line(248,19,248,right,MEDIUM,hot);
    flow(54,9,left,10,340,glow);
    flow(246,19,right,7,880,glow);
}

static void sky(int heat, int hills, int white)
{
    int t = convert(heat, 8);
    static const uint16_t dust[][2] = {{10,28},{45,41},{68,19},{92,38},{118,26},{136,12},
        {184,26},{204,38},{231,28},{254,42},{290,34},{307,53},{277,42},{97,58},{205,55}};
    for (unsigned i = 0; i < sizeof dust / sizeof dust[0]; ++i) {
        int dy = (int)((clock_ms / 100 + i*5) % 12) * t >> 8;
        fill(dust[i][0], dust[i][1]-dy, 1, i % 3 ? 1 : 2, mix(WHITE,EMBER,t));
    }
    if (t < 128) moonlight(t,white); else cavern(t,hills);
}

static void peaks(int t)
{
    int ridge = reveal(0x797998,t);
    PATH(0,0,ridge,FINE, 4,70,20,70,20,64,43,64,43,59,54,59,54,52,63,52,63,46,74,46,
         74,53,81,53,81,61,89,61,89,66,97,66,97,59,105,59,105,68,115,68,115,73,125,73);
    PATH(0,0,ridge,FINE, 196,73,209,73,209,67,218,67,218,59,229,59,229,63,238,63,238,54,
         246,54,246,46,260,46,260,52,267,52,267,61,275,61,275,68,303,68,303,74,316,74);
}

static void fortress(int t)
{
    int basalt = reveal(0x922942,t), rim = reveal(0xe24055,t), fire = reveal(EMBER,t);
    /* Sheer basalt columns on the left, bridge spanning the right ravine. */
    PATH(0,0,basalt,MEDIUM, 4,67,65,67,65,50,72,50,72,38,80,38,80,70,90,70,90,56,101,56,
         101,65,113,65,113,48,125,48);
    PATH(0,0,basalt,MEDIUM, 196,62,229,62,229,67,233,67,233,75,239,75,239,67,243,67,243,62,
         265,62,265,67,269,67,269,74,275,74,275,67,279,67,279,62,316,62);
    PATH(0,0,rim,FINE, 196,55,209,55, UP, 229,55,291,55, UP, 311,55,316,55);
    for (int x = 209; x <= 291; x += 82) {
        PATH(x,0,rim,MEDIUM, 0,55,0,36,5,36,5,40,9,40,9,36,13,36,13,40,17,40,17,36,21,36,21,55);
        PATH(x,0,basalt,FINE, 2,62,2,75, UP, 18,62,18,75);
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
static void valley(int heat, int hills)
{
    if (hills < 128) peaks(hills); else fortress(hills);
    int back = convert(heat, 46), far = mix(0x307268, 0xad293f, back);
    PATH(0,0,far,FINE, 4,80,60,80,60,74,77,74,77,78,98,78,98,85,126,85);
    PATH(196,0,far,FINE, 0,85,22,85,22,79,38,79,38,74,57,74,57,78,80,78, UP, 111,79,120,79);
    int trees = convert(heat, 76);
    if (trees < 128) grove(trees); else fungi(trees);
    int moss = mix(0x00c583, RED, convert(heat, 91));
    int rock = mix(0x505270, 0x9f3044, convert(heat, 115));
    int glint = mix(moss, mix(0xafffde, 0xffc66b, back), pulse >> 1);
    PATH(0,0,moss,MEDIUM, 4,87,38,87,38,99,50,99,50,105,72,105,72,111,98,111);
    PATH(0,0,glint,FINE, 4,92,12,92,12,96,16,96,16,92,23,92, UP, 35,92,38,92,
         UP, 55,109,61,109,61,113,65,113,65,109, UP, 8,83,10,86, UP, 13,86,16,81);
    /* Leave channels open at x=26..33 and 276..284, even in the Nether. */
    PATH(0,0,rock,FINE, 4,116,14,116,14,113,23,113, UP, 36,113,43,113,43,116,54,116,54,126,76,126);
    PATH(220,0,moss,MEDIUM, 0,108,22,108,22,101,37,101,37,92,45,92,45,86,96,86,
         UP, 45,92,79,92,79,99,96,99);
    PATH(220,0,rock,FINE, 8,124,30,124,30,119,52,119, UP, 67,119,87,119,87,123,96,123);
}

static void shore(int heat)
{
    int t = convert(heat, 124);
    int water = mix(0x426cbb, 0xfb3d28, t);
    int foam = mix(0x73cbff, 0xffb338, t);
    /* Each reflection has two pixels of play inside its own bank. */
    static const int16_t ripples[][4] = {
        {23,32,269,282}, {33,46,273,289}, {35,68,255,288}, {36,59,264,282},
        {39,63,256,286}, {45,61,263,285}, {48,64,262,290}
    };
    for (int i = 0; i < 7; ++i) {
        int y = 121 + i*5;
        int drift = op1_sin((clock_ms >> 1) + i*1857) >> 4;
        int c = i % 3 ? water : foam;
        const int16_t *r = ripples[i];
        fill_q(OP1_Q10(r[0])+drift, OP1_Q10(y), OP1_Q10(r[1]-r[0]), FINE, c);
        fill_q(OP1_Q10(r[2])-drift, OP1_Q10(y+2), OP1_Q10(r[3]-r[2]), FINE, c);
    }
    PATH(26,88,water,MEDIUM, 0,0,0,30, UP, 7,0,7,30, UP, -5,30,13,30);
    PATH(276,93,water,MEDIUM, 0,0,0,27, UP, 8,0,8,27, UP, -6,27,16,27);
    flow(29,88,118,9,0,foam);
    flow(280,93,120,8,550,foam);
    int near = convert(heat, 176), grass = mix(GREEN, RED, near);
    int earth = mix(0x545674, 0xa33244, near);
    PATH(0,0,earth,FINE, 33,138,33,146,41,146,41,154,62,154, UP, 68,154,68,143);
    PATH(220,0,earth,FINE, 38,150,38,154, UP, 74,154,74,145);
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
    /* One fractional unit for the entire 8x8 mask, including the face.
     * Never round the eyes independently of the head. */
    int u = travel(2,6,amount);
    int cx = travel(55,91,amount), cy = travel(82,56,amount);
    int body = 8*u/3, neck = cy+4*u, feet = cy+12*u;
    int c = mix(0x40af78, GREEN, amount >> 7);
    fill_q(cx-4*u,cy-4*u,8*u,8*u,BLACK);
    fill_q(cx-body,neck,2*body,8*u,BLACK);
    square_q(cx-4*u,cy-4*u,8*u,MEDIUM,c);
    for (int s = -1; s <= 1; s += 2) {
        int edge = cx+s*body;
        stroke((op1_pt){edge,neck}, (op1_pt){edge,feet}, MEDIUM,c);
        stroke((op1_pt){edge,feet}, (op1_pt){edge-s*u,feet}, MEDIUM,c);
        fill_q(cx+s*2*u-u,cy-2*u,2*u,2*u,c);
    }
    fill_q(cx-u,cy,2*u,2*u,c);
    fill_q(cx-2*u,cy+u,u,2*u,c); fill_q(cx+u,cy+u,u,2*u,c);
}

static void arrow(int pos)
{
    /* Two projections of the same arrow. Its near end moves farther than
     * the feathers, exposing a wide, tilted head as it comes out of the screen.
     * Tip stays eight units from the temple at the closest setting. */
    static const int16_t points[][4] = { /* far x,y -> near x,y */
        {236,53, 200,67}, {240,48, 208,48}, {241,52, 211,61}, {243,55, 222,67},
        {254,49, 229,50}, {257,45, 229,43}, {262,44, 236,39}, {259,48, 236,46},
        {264,50, 244,47}, {259,51, 237,51}
    };
    static const uint8_t edges[][2] = {
        {0,1},{1,2},{2,3},{3,0},{0,2}, /* barbs and central ridge */
        {2,7},{4,5},{5,6},{6,7},{7,8},{8,9},{9,4}
    };
    op1_pt p[sizeof points / sizeof *points];
    for (unsigned i = 0; i < sizeof points / sizeof *points; ++i) {
        const int16_t *v = points[i];
        p[i] = (op1_pt){travel(v[0],v[2],pos), travel(v[1],v[3],pos)};
    }
    for (int mask = 1; mask >= 0; --mask) {
        /* A second bevel opens up on the near face as the point turns. */
        if (!mask && pos > 8192) {
            op1_pt bevel = {travel(240,210,pos), travel(52,56,pos)};
            stroke(p[0],bevel,pos >> 4,BLUE);
        }
        for (unsigned i = 0; i < sizeof edges / sizeof *edges; ++i) {
            int width = i < 6 ? FINE + (pos >> 5) : HAIRLINE + (pos >> 6);
            int color = i == 4 ? ICE : i == 5 ? GOLD : WHITE;
            stroke(p[edges[i][0]], p[edges[i][1]], width + mask*OP1_Q10(2), mask ? BLACK : color);
        }
    }
}

static void archer(int amount)
{
    if (!amount) return;
    int c = mix(0xbbc3d4, WHITE, amount >> 7);
    /* Only the skull is solid; the scenery shows between bones and bow. */
    fill(265,23,22,16,BLACK);
    PATH(276,23,c,MEDIUM, -11,0,11,0,11,16,7,16,7,21,-7,21,-7,16,-11,16,-11,0,
         UP, -3,18,-3,21, UP, 3,18,3,21);
    fill(268,30,5,4,c); fill(278,30,5,4,c); fill(274,35,2,2,c);
    for (int mask = 1; mask >= 0; --mask) {
        int margin = mask * OP1_Q10(2);
        PATH(276,44,mask ? BLACK : c,BOLD+margin, 0,0,0,22, UP, -7,10,7,10, UP, -6,16,6,16,
             UP, -6,40,-6,22,6,22,6,40, UP, -10,40,-6,40, UP, 2,40,6,40,
             UP, -26,7,-8,4,8,4,13,10);
        PATH(250,51,mask ? BLACK : GOLD,BOLD+margin, 4,-20,4,-16,-2,-10,-3,-3,-1,4,3,10,10,14,12,17);
        PATH(250,51,mask ? BLACK : ICE,FINE+margin, 4,-19,16,-4,12,16);
    }
    arrow(amount);
}

static void glitch(int y, int blue, int iris)
{
    /* Rebuild the same noise pattern until the playing clock advances.
     * The eye trails stay legible even during a strong burst. */
    int strength = blue - 100;
    uint32_t bits = (clock_ms / 80 + 1u) * 0x9e3779b9u;
    int trail = 1 + (strength >> 3);
    fill(136-trail, y+34, trail, 1, iris);
    fill(184, y+37, 1+trail/2, 1, iris);
    if (blue > 200) {
        /* Slip a single scanline of both eyes sideways. */
        int row = y + 33 + (bits >> 30);
        int slip = 3 + ((bits >> 25) & 3);
        if (bits & 0x100) slip = -slip;
        fill(136, row, 48, 1, BLACK);
        fill(136+slip, row, 16, 1, WHITE);
        fill(168+slip, row, 16, 1, WHITE);
    }

    /* Scatter tears across hair, jaw and shirt. Short satellite pixels
     * break off the moving ends rather than filling the whole scene. */
    static const uint8_t rows[] = {13, 46, 84, 7, 54, 105, 22, 71};
    int count = strength / 24;
    if (blue > 200 && (bits >> 30) == 2) count += 2;
    for (int i = 0; i < count; ++i) {
        bits ^= bits << 13; bits ^= bits >> 17; bits ^= bits << 5;
        int x = ((i ^ (bits >> 20)) & 1) ? 192 : 128;
        int row = y + rows[i] + (int)(bits & 7) - 3;
        int w = 5 + ((bits >> 4 & 31) * strength >> 8);
        int left = x - (w >> 1) + (int)(bits >> 9 & 7) - 3;
        int color = (bits & 0x1000) ? BLUE : WHITE;
        fill(x-2, row-1, 4, 4, BLACK);
        fill(left, row, w, 1 + (bits >> 31), color);
        if (blue > 160) {
            fill(left-5, row+2, 2, 1, ICE);
            fill(left+w+2, row-2, 1+(bits >> 14 & 3), 1, BLUE);
        }
    }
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
    PATH(160,y,0x754831,BOLD, -32,24,-32,0,32,0,32,24);
    PATH(160,y,COPPER,MEDIUM, -32,24,-24,24,-24,16,24,16,24,24,32,24);
    PATH(160,y,GOLD,MEDIUM, -32,24,-32,64,32,64,32,24, UP, -8,40,-8,46,8,46,8,40);
    PATH(160,y,COPPER,MEDIUM, -16,64,-16,48,-8,48,-8,54,8,54,8,48,16,48,16,64);
    int iris = mix(BLUE,WHITE,blue);
    for (int s = -1; s <= 1; s += 2) {
        int x = 160 + s*16;
        fill(x-8,y+32,16,7,WHITE);
        fill(x-4-s*4,y+32,8,7,iris);
    }
    if (blue > 100) glitch(y, blue, iris);
}

static void init(void *scr)
{
    (void)scr;
    for (int i = 0; i < OP1_VOICES; ++i) { previous[i] = sc_meter[i]; age[i] = 1000; }
    clock_ms = pulse = lift = 0;
    last_green = last_white = 0;
}

/* Draw an intermediate frame between encoder detents. Keep first frame,
 * patch changes and the monster-free zero position immediate. */
static int movement(int knob, int *previous_pos)
{
    int pos = knob + (knob >> 14); /* 0..32767 -> 0..32768 */
    int prev = *previous_pos;
    *previous_pos = pos;
    if (!prev || !pos || pos-prev > 4096 || prev-pos > 4096) return pos;
    return (pos+prev)/2;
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
    int green = movement(k[1], &last_green), white = movement(k[2], &last_white);
    int hills = convert(heat,40);
    sky(heat,hills,white);
    valley(heat,hills);
    shore(heat);
    creeper(green);
    archer(white);
    portrait((k[0] + 127) >> 7);
    if (active) for (int i = 0; i < OP1_VOICES; ++i) if (age[i] < 840) {
        int x = (i & 1) ? 197 + i * 5 : 119 - i * 5;
        int y = 89 - age[i] / 11 - i%3 * 3;
        int color = mix(WHITE, heat > 140 ? RED : BLUE, age[i] / 4);
        fill(x, y, 3, 3, color); fill(x + 4, y + 6, 1, 1, color);
    }
}

const op1_screen_t SCREEN_sinecraft = { init, update };
