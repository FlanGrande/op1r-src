/* Sinecraft — after Flan's example.kra. Copyright (C) 2026 Flan.
 * GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
 * Static layers in sinecraft.svg are built from these same strokes by
 * gen_svg.c. Units: 320 x 160. */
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

/* Terrain runs read left to right in whole blocks. A negative run ends
 * with one step up, positive one step down; the last run stays level. */
enum { NEAR_BLOCK = 6, FAR_BLOCK = 3 };
#define TERRAIN(x,y,unit,c,w,...) do { static const int8_t runs[] = {__VA_ARGS__}; \
    terrain(x, y, unit, c, w, runs, sizeof runs); } while (0)
static void terrain(int x, int y, int unit, int c, int w, const int8_t *runs, int n)
{
    for (int i = 0; i < n; ++i) {
        int step = runs[i] < 0 ? -unit : unit;
        int next = x + step * runs[i];
        if (next != x) line(x,y,next,y,w,c);
        x = next;
        if (i+1 < n) {
            line(x,y,x,y+step,w,c);
            y += step;
        }
    }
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

static void stars(int t)
{
    int light = reveal(WHITE,t);
    star(160, 14, 4, light);
    star(35, 13, 3, light); star(83, 37, 2, light); star(213, 19, 3, light);
    star(299, 31, 2, light); star(19, 46, 2, light); star(225, 44, 2, light);
    star(113, 47, 2, light); star(194, 9, 1, light);
}

static void clouds(int t, int drift)
{
    int cloud = reveal(0x686b86,t);
    PATH(48+drift,25,cloud,FINE, -32,0,-8,0,-6,2,-8,4,-17,4,-19,6,-17,8,15,8, UP, 1,4,25,4);
    PATH(270-drift,15,cloud,FINE, 5,0,29,0, UP, 12,4,-9,4,-11,6,-9,8,0,8,2,10,0,12,-28,12);
}

static void moon(int t, int white)
{
    /* Center y=21 at the ends and 14 above the head. A nine-unit radius
     * leaves room for the nearest Creeper directly below the rising moon. */
    int u = white - 16384;
    int x = travel(106,214,white), y = OP1_Q10(14) + ((u*u >> 10)*7 >> 8);
    fill_q(x-OP1_Q10(12),y-OP1_Q10(12),OP1_Q10(24),OP1_Q10(24),BLACK);
    square_q(x-OP1_Q10(9),y-OP1_Q10(9),OP1_Q10(18),MEDIUM,reveal(WHITE,t));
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

/* The left ceiling and its teeth cover moving ash. The right half can be
 * drawn into the same cached picture as the stationary fortress walls. */
static void ceiling_right(int t)
{
    int rock = reveal(BRICK,t), hot = reveal(LAVA,t), glow = reveal(EMBER,t);
    line(196,9,196,12,MEDIUM,rock);
    TERRAIN(196,12,FAR_BLOCK,rock,MEDIUM, 1,-3,-1,9,1,1,-4,-1,-1,9,1,4,1,3);
    PATH(0,0,hot,FINE, 280,9,280,18,286,18,286,9);
    fill(282,11,2,5,glow);
}

static void ceiling_left(int t)
{
    int rock = reveal(BRICK,t), hot = reveal(LAVA,t), glow = reveal(EMBER,t);
    TERRAIN(4,21,FAR_BLOCK,rock,MEDIUM, -4,-1,-6,-2,11,1,5,1,-2,-1,-1,-5,-2,7,1,-4,-1,8,1);
    PATH(0,0,hot,FINE, 31,15,31,24,37,24,37,15, UP, 112,18,118,18,118,21,124,21,
         UP, 154,12,154,18,160,18,160,21,166,21,166,12);
    fill(33,18,2,4,glow); fill(156,14,3,3,glow); fill(162,16,2,3,glow);
}

static void dust(int t, unsigned ash)
{
    static const uint16_t dust[][2] = {{10,28},{45,41},{68,19},{92,38},{118,26},{136,12},
        {184,26},{204,38},{231,28},{254,42},{290,34},{307,53},{277,42},{97,58},{205,55}};
    int color = mix(WHITE,EMBER,t);
    /* ash arrives in 0..11. Advance by five for the next speck. */
    for (unsigned i = 0; i < sizeof dust / sizeof dust[0]; ++i) {
        int dy = (int)ash * t >> 8;
        fill(dust[i][0], dust[i][1]-dy, 1, i % 3 ? 1 : 2, color);
        ash += 5;
        if (ash >= 12) ash -= 12;
    }
}

static void peaks(int t)
{
    int ridge = reveal(0x797998,t);
    TERRAIN(4,69,FAR_BLOCK,ridge,FINE, -5,-2,-6,-2,-2,-1,-2,-1,3,1,1,2,1,1,-2,-1,2,1,1,1,1,1);
    TERRAIN(196,72,FAR_BLOCK,ridge,FINE, -3,-1,-2,-1,3,-2,-1,-1,-2,-1,-1,4,1,1,1,1,1,1,1,7,1,2);
}

static void basalt_left(int t)
{
    TERRAIN(4,66,FAR_BLOCK,reveal(0x922942,t),MEDIUM, -19,-1,-1,-1,-1,4,1,1);
}

static void walls(int t)
{
    int basalt = reveal(0x922942,t), rim = reveal(0xe24055,t);
    line(91,57,91,60,MEDIUM,basalt);
    TERRAIN(91,60,FAR_BLOCK,basalt,MEDIUM, 1,1,-3,-1,-1,2,1,1);
    TERRAIN(196,60,FAR_BLOCK,basalt,MEDIUM, 10,1,1,-2,-1,-1,5,1,1,-2,-1,-1,12);
    for (int x = 208; x <= 292; x += 84) {
        TERRAIN(x,36,FAR_BLOCK,rim,MEDIUM, 1,-2,1,-2,1);
        PATH(x,0,basalt,FINE, 3,60,3,75, UP, 18,60,18,75);
    }
}

/* Keep these in front of the two lava dashes and drifting embers. */
static void bridge(int t)
{
    int rim = reveal(0xe24055,t), fire = reveal(EMBER,t);
    PATH(0,0,rim,FINE, 196,54,208,54, UP, 229,54,292,54, UP, 313,54,316,54);
    for (int x = 208; x <= 292; x += 84) {
        PATH(x,0,rim,MEDIUM, 0,36,0,54, UP, 21,36,21,54);
        fill(x+5,46,2,5,fire); fill(x+14,46,2,5,fire);
    }
}

enum { TRUNK_X = 23, STEM_X = 21, STEM_WIDTH = 7 };

static void grove(int t)
{
    int leaf = reveal(0x18c588,t), trunk = reveal(COPPER,t);
    fill(12,53,30,24,BLACK);
    PATH(27,52,leaf,MEDIUM, -14,21,-14,7,-9,7,-9,1,8,1,8,7,14,7,14,21,-14,21);
    PATH(TRUNK_X,73,trunk,MEDIUM, 0,14,0,0, UP, STEM_WIDTH,14,STEM_WIDTH,0);
    for (int i = 0; i < 2; ++i) {
        int x = i ? 303 : 285, y = i ? 61 : 50;
        fill(x-9,y,18,36-(y-50),BLACK);
        PATH(x,y,leaf,MEDIUM, -8,19,-8,13,-5,13,-5,6,-3,6,-3,0,3,0,3,6,5,6,5,13,8,13,8,19,-8,19);
        line(x,y+19,x,87,MEDIUM,trunk);
    }
}

static void fungi(int t)
{
    /* A crimson fungus with weeping vines; a smaller cap on the far bank. */
    int cap = reveal(RED,t), stem = reveal(0xb73960,t), light = reveal(EMBER,t);
    fill(7,42,35,36,BLACK);
    PATH(24,42,cap,MEDIUM, -16,17,-16,7,-10,7,-10,1,11,1,11,7,17,7,17,17,-16,17,
         UP, -12,17,-12,29, UP, -8,17,-8,23, UP, 13,17,13,32);
    PATH(STEM_X,59,stem,MEDIUM, 0,28,0,0, UP, STEM_WIDTH,28,STEM_WIDTH,0);
    fill(18,52,4,4,light); fill(29,47,3,3,light);
    fill(297,66,17,16,BLACK);
    PATH(305,67,cap,MEDIUM, -8,8,-8,3,-4,3,-4,0,5,0,5,3,9,3,9,8,-8,8, UP, 0,8,0,20);
    fill(307,71,2,2,light);
}

/* The two grids share an origin at (4,3). Leave channels open under the
 * waterfalls, including during the transition to lava. */
static void ledge(int heat)
{
    int back = convert(heat, 46), far = mix(0x307268, 0xad293f, back);
    /* Break the far ledge at the trunk, including when it becomes a stem. */
    int trees = convert(heat, 76);
    int trunk = trees < 128 ? TRUNK_X : STEM_X;
    line(4,81,trunk,81,FINE,far);
    line(trunk+STEM_WIDTH,81,58,81,FINE,far);
    line(58,81,58,78,FINE,far);
    TERRAIN(58,78,FAR_BLOCK,far,FINE, -1,6,7,9);
    TERRAIN(196,84,FAR_BLOCK,far,FINE, -7,-1,-5,6,7);
    line(307,78,316,78,FINE,far);
}

static void valley(int heat, int hills)
{
    if (hills < 128) peaks(hills);
    else { basalt_left(hills); walls(hills); bridge(hills); }
    ledge(heat);
    int trees = convert(heat, 76);
    if (trees < 128) grove(trees); else fungi(trees);
}

static void banks(int heat)
{
    int rock = mix(0x505270, 0x9f3044, convert(heat, 115));
    TERRAIN(4,117,NEAR_BLOCK,rock,FINE, -2,1);
    TERRAIN(40,111,NEAR_BLOCK,rock,FINE, 1,1,1,3);
    TERRAIN(226,123,NEAR_BLOCK,rock,FINE, -4,4);
    TERRAIN(286,117,NEAR_BLOCK,rock,FINE, 3,2);
}

static void highlights(int heat)
{
    int moss = mix(0x00c583, RED, convert(heat, 91));
    int glint = mix(moss, mix(0xafffde, 0xffc66b, convert(heat,46)), pulse >> 2);
    TERRAIN(4,87,NEAR_BLOCK,glint,MEDIUM, 6,1,1,3,5);
    PATH(0,0,moss,FINE, 8,83,10,86, UP, 13,86,16,81);
    TERRAIN(220,111,NEAR_BLOCK,glint,MEDIUM, -4,-2,-1,-1,8);
    TERRAIN(268,93,NEAR_BLOCK,moss,MEDIUM, 5,3);
}

static void shore(int heat)
{
    int t = convert(heat, 124);
    int water = mix(0x426cbb, 0xfb3d28, t);
    int foam = mix(0x73cbff, 0xffb338, t);
    /* Resting endpoints leave space for a two-pixel sway on each side.
     * One sine-table step per millisecond = 8.192 s per cycle. */
    static const int16_t ripples[][4] = {
        {24,34, 272,286}, {34,46, 262,286}, {36,65, 254,288},
        {39,60, 264,282}, {41,66, 253,286}, {46,61, 260,288}, {48,65, 263,287}
    };
    for (unsigned i = 0; i < sizeof ripples / sizeof *ripples; ++i) {
        int y = 121 + i*5;
        int c = i % 3 ? water : foam;
        const int16_t *r = ripples[i];
        int drift = op1_sin(clock_ms + i*1857) >> 4;
        fill_q(OP1_Q10(r[0])+drift, OP1_Q10(y), OP1_Q10(r[1]-r[0]), FINE, c);
        fill_q(OP1_Q10(r[2])-drift, OP1_Q10(y+2), OP1_Q10(r[3]-r[2]), FINE, c);
    }
    PATH(26,88,water,MEDIUM, 0,0,0,30, UP, 7,0,7,30, UP, -5,30,13,30);
    PATH(276,94,water,MEDIUM, 0,0,0,26, UP, 8,0,8,26, UP, -6,26,16,26);
    flow(29,88,118,9,0,foam);
    flow(280,94,120,8,550,foam);
    /* Draw over the bottom reflection, including its antialiased edge. */
    line(40,153,64,153,FINE,mix(0x545674, 0xa33244, convert(heat,176)));
}

static void ground(int heat)
{
    int near = convert(heat, 176), grass = mix(GREEN, RED, near);
    int earth = mix(0x545674, 0xa33244, near);
    TERRAIN(4,135,NEAR_BLOCK,grass,MEDIUM, 3,2);
    PATH(0,0,earth,FINE, 34,141,34,147,40,147,40,153, UP, 70,153,70,147);
    TERRAIN(70,147,NEAR_BLOCK,grass,MEDIUM, -1,-1,3);
    TERRAIN(220,141,NEAR_BLOCK,grass,MEDIUM, 4,2);
    PATH(0,0,earth,FINE, 256,147,256,153, UP, 292,153,292,147);
    TERRAIN(292,147,NEAR_BLOCK,grass,MEDIUM, -2,-1,1);
    if (near < 128) {
        PATH(0,0,grass,MEDIUM, 6,124,11,130, UP, 14,130,14,121, UP, 17,130,20,126,
             UP, 228,132,232,138, UP, 235,138,235,128, UP, 238,138,242,134);
        PATH(26,141,grass,FINE, 0,0,0,-11, UP, 0,-4,4,-7);
        PATH(296,147,grass,FINE, 0,0,0,-12, UP, 0,-5,4,-8);
        fill(23,127,6,3,RED); fill(25,125,2,2,RED);
        fill(293,132,6,3,RED); fill(295,130,2,2,RED);
    }
}

/* Only bake layers whose color and geometry have stopped changing. These
 * groups use the firmware's normal SVG shape cache. In particular we don't
 * attach a region cache to T1: it used to rebuild and copy the whole panel
 * on re-entry. During a crossfade the same C artwork supplies live colors. */
enum { DAY, VALLEY, GREEN_BANK, GRASS, RED_BANK, REST_CREEPER, ROCK, LAYER_COUNT };
static const char *const layer_id[LAYER_COUNT] = {
    "day", "valley", "green_bank", "grass", "red_bank", "rest_creeper", "rock"
};
static void *layer[LAYER_COUNT];
static int visible;

static void daylight(void)
{
    dust(0,0);
    stars(0);
}

static void nether_static(void *scr)
{
    /* No clock or meter inputs here. The left ridge hides falling lava,
     * the left ceiling covers ash, and the bridge crosses both. */
    (void)scr;
    ceiling_right(256);
    walls(256);
    ledge(256);
}

static void resting_skeleton(void *scr);
static void creeper(int amount);

static int backdrop(void *scr, int dt, int heat, int hills, int green, int white)
{
    int t = convert(heat,8);
    int cached_day = !t && layer[DAY] && layer[VALLEY] && layer[RED_BANK] &&
                     layer[REST_CREEPER] && layer[ROCK];
    int resting = !t && !white;
    /* The far ledge is the last cached colour to settle (46 + 64). */
    int cached_nether = heat >= 110 && layer[GREEN_BANK];
    int bank = heat <= 115 ? GREEN_BANK : heat >= 179 ? RED_BANK : -1;
    int land = heat <= 176 ? GRASS : heat >= 240 ? ROCK : -1;
    int mask = 0;
    if (!t) mask |= 1 << DAY;
    if (!hills) mask |= 1 << VALLEY;
    if (bank >= 0) mask |= 1 << bank;
    if (land >= 0) mask |= 1 << land;
    if (cached_day && !green) mask |= 1 << REST_CREEPER;
    if (mask != visible) {
        for (int i = 0; i < LAYER_COUNT; ++i)
            if (layer[i]) op1_node_set_visible(layer[i], (mask >> i) & 1);
        visible = mask;
    }
    /* Cache keys use the first live node, not visibility or the callback.
     * The two hidden Nether groups bracket the resting Creeper, giving
     * two stops on either side of it. Rebuild only on crossing zero. */
    if (!t) {
        void *live = 0;
        if (cached_day) {
            if (green) live = layer[white ? RED_BANK : REST_CREEPER];
            else if (white) live = layer[ROCK];
            if (resting) op1_screen_cached_extra(resting_skeleton);
        }
        op1_screen_draw_cached(scr,dt,live);
        if (!layer[DAY]) daylight();
    } else {
        /* op1r keys its cache by (screen, first live SVG node). The bank
         * starts the lower layers, disjoint from the fixed upper art.
         * It also distinguishes this prefix from the all-SVG day cache. */
        if (cached_nether) {
            op1_screen_cached_extra(nether_static);
            op1_screen_draw_cached(scr,dt,layer[GREEN_BANK]);
        } else op1_screen_draw(scr,dt);
        dust(t,clock_ms / 100 % 12);
        if (t < 128) stars(t);
        else {
            int open = hills > 128 ? hills-128 : 0;
            int left = 47 + (18*open >> 7), right = 43 + (10*open >> 7);
            int hot = reveal(LAVA,t), glow = reveal(EMBER,t);
            ceiling_left(t);
            if (!cached_nether) ceiling_right(t);
            line(52,10,52,left,MEDIUM,hot); line(58,10,58,left,MEDIUM,hot);
            line(247,19,247,right,MEDIUM,hot); line(253,19,253,right,MEDIUM,hot);
            flow(55,10,left,10,340,glow);
            flow(250,19,right,7,880,glow);
        }
    }
    if (cached_nether) { basalt_left(256); bridge(256); fungi(convert(heat,76)); }
    else if (hills || !layer[VALLEY]) valley(heat,hills);
    /* No SVG in the desktop demo. Keep the same order around the clouds. */
    if (resting && !cached_day) resting_skeleton(scr);
    if (t < 128) {
        clouds(t,(op1_sin(clock_ms >> 2) * 6) >> 15);
        if (!resting) moon(t,white);
    }
    if (bank < 0 || !layer[bank]) banks(heat);
    if (land < 0 || !layer[land]) ground(heat);
    if (!cached_day && !green && hills < 128) creeper(0);
    return resting;
}

static void flames(int near)
{
    if (near >= 128) {
        int flame = reveal(EMBER,near);
        int h = clock_ms / 170 % 4;
        for (int i = 0; i < 2; ++i) {
            int x = i ? 234 : 12, y = i ? 140 : 134;
            fill(x-5,y-6-h,3,6+h,LAVA);
            fill(x-1,y-12+h,3,12-h,flame);
            fill(x+3,y-5,3,5,RED);
            fill(x+4,y-10-h,2,2,flame);
        }
    }
}

static void creeper(int amount)
{
    /* One fractional unit for the entire 8x8 mask, including the face.
     * Never round the eyes independently of the head. */
    int u = travel(2,6,amount);
    int cx = travel(80,91,amount), cy = travel(86,56,amount);
    int body = 8*u/3, neck = cy+4*u, feet = cy+12*u;
    int c = mix(0x40af78, GREEN, amount >> 7);
    fill_q(cx-4*u,cy-4*u,8*u,8*u,BLACK);
    fill_q(cx-body,neck,2*body,8*u,BLACK);
    square_q(cx-4*u,cy-4*u,8*u,MEDIUM,c);
    for (int s = -1; s <= 1; s += 2) {
        int edge = cx+s*body, toe = edge-s*u;
        /* Keep two units clear of the sleeve at (98,98-lift). Clip before
         * rasterization: a black overdraw can leave green on the OP-1. */
        int hidden = s > 0 && edge >= OP1_Q10(96);
        int bottom = hidden ? OP1_Q10(96-lift) : feet;
        int heel = hidden ? OP1_Q10(96) : edge;
        stroke((op1_pt){edge,neck}, (op1_pt){edge,bottom}, MEDIUM,c);
        if (!hidden || toe < heel)
            stroke((op1_pt){heel,feet}, (op1_pt){toe,feet}, MEDIUM,c);
        fill_q(cx+s*2*u-u,cy-2*u,2*u,2*u,c);
    }
    fill_q(cx-u,cy,2*u,2*u,c);
    fill_q(cx-2*u,cy+u,u,2*u,c); fill_q(cx+u,cy+u,u,2*u,c);
}

/* Blaze uses the same fractional grid as Creeper. Move the smoke with
 * the sound clock, including while green changes the apparent distance. */
enum { FLARE = 0xffe549, OCHRE = 0xc36a16, COAL = 0x893719, CHARCOAL = 0x42424c };

static void blaze_smoke(int cx, int cy, int u)
{
    /* Both plumes repeat this 12-puff pattern. Avoid software remainders
     * in the particle loop on the BF524. Sizes are in half units. */
    static const int8_t puff[][2] = {
        {-2,3},{1,4},{0,5},{2,3},{0,4},{-3,5},
        {1,3},{0,4},{3,5},{-1,3},{2,4},{-1,5}
    };
    unsigned tick = clock_ms >> 2;
    unsigned phase = clock_ms*3u;
    int shoulder = OP1_Q10(96-lift);
    for (int i = 0; i < 24; ++i) {
        /* Two staggered plumes: between the rods and above the crown. */
        int high = i < 12;
        const int8_t *p = puff[high ? i : i-12];
        int t = (tick + i*107) & 255;
        int dx = (op1_sin(phase + i*1877) * u) >> 15;
        int x = cx + p[0]*u + dx;
        int y = cy + (high ? -4 : 15)*u - (t * (high ? 7 : 12)*u >> 8);
        int size = p[1]*u/2;
        int grey = i%2 ? 0x636370 : CHARCOAL;
        if (t > 192) grey = mix(grey,BLACK,(t-192)*4);
        int left = x-size/2, width = size;
        if (y+size/2 >= shoulder && left+width > OP1_Q10(96)) width = OP1_Q10(96)-left;
        if (width > 0) fill_q(left,y-size/2,width,size,grey);
        if (high && (i & 1)) fill_q(x+u,y-u,u,u,grey);
    }
}

/* Four rods in each of three counter-rotating rings. The back half is
 * darker and passes behind the head. Narrow black borders cut the lava
 * and fortress strokes out of the gold. */
static void blaze_rods(int cx, int cy, int u, int front, const int16_t orbit[3][4])
{
    static const int8_t radius[] = {15,11,5}, depth[] = {8,3,2};
    int w = front ? u*3/2 : u*5/4;
    int tip = front ? mix(FLARE,WHITE,pulse >> 1) : GOLD;
    int shoulder = OP1_Q10(96-lift);
    for (int ring = 0; ring < 3; ++ring) {
        int rx = radius[ring]*u, ry = depth[ring]*u;
        for (int i = 0; i < 4; ++i) {
            int z = orbit[ring][i];
            if ((z >= 0) != front) continue;
            int x = cx + ((orbit[ring][(i+1)&3] * rx) >> 16);
            int y = cy + (1+ring*5)*u + ((z * ry) >> 16);
            int h = u*9/2;
            /* Stay behind the moving sleeve, even at full green. */
            if (x+w/2 >= OP1_Q10(96) && y+h > shoulder) h = shoulder-y;
            if (h <= 0) continue;
            x -= w/2;
            /* The head will cover the entire rear rod, including its
             * border. Leave a full pixel for antialiasing on either side. */
            if (!front && !ring && x >= cx-5*u+1792 && x+w <= cx+5*u-1792 &&
                y+h <= cy+4*u-1792) continue;
            fill_q(x-768,y-768,w+1536,h+1536,BLACK);
            fill_q(x,y,w,h,front ? OCHRE : COAL);
            /* floor(2h/3) exactly for h <= 18*1024. */
            fill_q(x,y,w,(h*43691) >> 16,front ? GOLD : OCHRE);
            fill_q(x,y,w,u,tip);
        }
    }
}

static void blaze(int amount)
{
    int u = travel(2,4,amount);
    int cx = travel(76,82,amount), cy = travel(66,54,amount) + (op1_sin(clock_ms*3u) >> 4);
    int x = cx-3*u, y = cy-4*u;
    /* The next rod's depth is this one's cosine. Share all 12 samples
     * between front and back without assuming a perfectly symmetric LUT. */
    static const int8_t speed[] = {3,-4,5};
    int16_t orbit[3][4];
    for (int ring = 0; ring < 3; ++ring) {
        unsigned phase = clock_ms*speed[ring] + 350 + ring*623;
        for (int i = 0; i < 4; ++i) orbit[ring][i] = op1_sin(phase + i*2048);
    }
    blaze_smoke(cx,cy,u);
    blaze_rods(cx,cy,u,0,orbit);
    /* A shallow left face and lid mirror the Ghast's cube. */
    fill_q(x-2*u,y-u,10*u,9*u,BLACK);
    stroke((op1_pt){x,y},(op1_pt){x-2*u,y-u},MEDIUM,GOLD);
    stroke((op1_pt){x-2*u,y-u},(op1_pt){x+6*u,y-u},MEDIUM,GOLD);
    stroke((op1_pt){x+6*u,y-u},(op1_pt){x+8*u,y},MEDIUM,GOLD);
    stroke((op1_pt){x-2*u,y-u},(op1_pt){x-2*u,y+7*u},MEDIUM,OCHRE);
    stroke((op1_pt){x-2*u,y+7*u},(op1_pt){x,y+8*u},MEDIUM,COAL);
    square_q(x,y,8*u,BOLD,FLARE);
    fill_q(x+u,y,2*u,u,GOLD);
    fill_q(x+5*u,y,u,2*u,GOLD);
    fill_q(x,y+3*u,8*u,2*u,OCHRE);
    for (int i = 0; i < 2; ++i) {
        int eye = x + (1+4*i)*u;
        fill_q(eye,y+3*u,2*u,u,WHITE);
        fill_q(eye+u,y+3*u,u,u,BLACK);
    }
    fill_q(x+u,y+5*u,6*u,u,COAL);
    fill_q(x+3*u,y+5*u,2*u,2*u,BLACK);
    fill_q(x,y+6*u,2*u,u,OCHRE);
    fill_q(x+6*u,y+6*u,2*u,u,OCHRE);
    fill_q(x+2*u,y+7*u,4*u,u,COAL);
    /* A few foreground wisps break the top edge, never the eyes. */
    int rise = (clock_ms / 130) % 4;
    fill_q(x+2*u,y-(1+rise)*u,2*u,2*u,CHARCOAL);
    fill_q(x+4*u,y-((rise+2)%4)*u,u,u,0x62626c);
    fill_q(x-2*u,y+u-rise*u,u,u,0x62626c);
    blaze_rods(cx,cy,u,1,orbit);
}

/* Draw a strip parallel to the shaft. The sprite's fixed 18:7 slope
 * matches the flight path; changing scale never rotates it. */
static void arrow_strip(op1_pt tip, op1_pt axis, int row, int from, int to, int width, int color)
{
    int x = tip.x - row*axis.y, y = tip.y + row*axis.x;
    stroke((op1_pt){x+from*axis.x, y+from*axis.y},
           (op1_pt){x+to*axis.x, y+to*axis.y}, width, color);
}

static void arrow(int pos)
{
    op1_pt tip = {travel(236,200,pos), travel(57,71,pos)};
    int scale = 576 + (pos * 448 >> 15); /* Q10, 9/16 to full size */
    op1_pt axis = {scale, -(7*scale+9)/18};
    /* Keep the point and feathers solid against both landscapes. The
     * large swept-back barbs give the near end its foreshortened shape. */
    arrow_strip(tip,axis,0,0,37,3*scale + OP1_Q10(2),BLACK);
    arrow_strip(tip,axis,0,8,33,5*scale/2,GOLD);
    for (int row = -7; row <= 7; ++row) {
        int d = row < 0 ? -row : row;
        arrow_strip(tip,axis,row,2*d,10+d,5*scale/3,WHITE);
        if (d <= 4) arrow_strip(tip,axis,row,27+d,36+d,5*scale/3,WHITE);
    }
}

enum { BONE = 0xbbc3d4 };

/* Only the top of the skull crosses a drifting cloud (down to y=27).
 * Redraw that strip over the cloud without erasing the cached eyes at y=30. */
static void skull_top(int c, int height)
{
    fill(265,23,22,height,BLACK);
    PATH(276,23,c,MEDIUM, -11,0,11,0,11,16);
}

static void skeleton(int c)
{
    PATH(276,23,c,MEDIUM, 11,16,7,16,7,21,-7,21,-7,16,-11,16,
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
}

static void resting_skeleton(void *scr)
{
    (void)scr;
    moon(0,0);
    skeleton(BONE);
}

/* White keeps the same direction of travel across the terrain change.
 * Anchor the leading edge, not the centre: even the largest flame stops
 * eight units short of the portrait. The wake points back to the mouth. */
static void fireball(int amount, int mouth_x, int mouth_y)
{
    int x = travel(mouth_x-18,200,amount), y = travel(mouth_y+5,71,amount);
    int u = travel(1,2,amount);
    int flicker = (clock_ms / 90) % 3;
    int hot = mix(EMBER, WHITE, pulse);
    /* A stepped, dark silhouette keeps the bridge and lava out of the orb. */
    fill_q(x-u,y-4*u,12*u,8*u,BLACK);
    fill_q(x+u,y-6*u,8*u,12*u,BLACK);
    fill_q(x+8*u,y-6*u,7*u,7*u,BLACK);
    fill_q(x+7*u,y-6*u,(8+flicker)*u,2*u,RED);
    fill_q(x+6*u,y-4*u,7*u,6*u,RED);
    fill_q(x+10*u,y-3*u,(7-flicker)*u,2*u,LAVA);
    fill_q(x+13*u,y-8*u,2*u,2*u,LAVA);
    fill_q(x+16*u,y-6*u,u,u,EMBER);
    fill_q(x,y-3*u,10*u,6*u,LAVA);
    fill_q(x+2*u,y-5*u,6*u,10*u,LAVA);
    fill_q(x+u,y-2*u,8*u,4*u,EMBER);
    fill_q(x+3*u,y-4*u,4*u,8*u,EMBER);
    fill_q(x+6*u,y-4*u,(4+flicker)*u,2*u,EMBER);
    fill_q(x+2*u,y-u,5*u,2*u,hot);
    fill_q(x+3*u,y-2*u,2*u,4*u,WHITE);
}

/* Two staggered rows read as separate tentacles at 320 x 160. Mask each
 * stroke individually so the fortress remains visible between them. */
static void tentacles(int x, int y)
{
    static const int8_t length[] = {11, 14, 10, 15, 21, 17};
    for (int i = 0; i < 6; ++i) {
        int front = i >= 3;
        int base = x + (front ? 5 + (i-3)*12 : 11 + i*12);
        int top = y - (front ? 0 : 3);
        int sway = op1_sin(clock_ms*4u + i*1433) >> 4;
        op1_pt a = {OP1_Q10(base), OP1_Q10(top)};
        op1_pt b = {a.x + sway, a.y + OP1_Q10(length[i])};
        stroke(a,b,OP1_Q10(5),BLACK);
        stroke(a,b,OP1_Q10(3),front ? WHITE : 0x83869c);
    }
}

/* Ghast: closed lids and short mouth at rest. The white knob opens the
 * eyes and mouth, then carries the shot towards the portrait. */
static void ghast(int amount)
{
    /* Leave room for the raised corner below the ceiling at full lift. */
    int x = 260, y = 27 + ((op1_sin(clock_ms*3u) * 2) >> 15);
    int shade = 0x83869c;
    tentacles(x,y+36);
    fill(x-1,y-1,38,38,BLACK);
    fill(x+36,y-4,9,37,BLACK);
    PATH(x,y,shade,MEDIUM, 0,0,8,-4,44,-4,44,32,36,36, UP, 36,0,44,-4,
         UP, 39,10,42,9, UP, 38,24,41,23);
    square_q(OP1_Q10(x),OP1_Q10(y),OP1_Q10(36),BOLD,WHITE);
    PATH(x,y,shade,BOLD, 6,8,10,8,10,6, UP, 24,6,24,8,28,8,
         UP, 8,15,8,21, UP, 25,15,25,20, UP, 3,24,7,24, UP, 30,26,34,26);
    if (!amount) {
        fill(x+4,y+12,10,3,WHITE);
        fill(x+20,y+12,10,3,WHITE);
        fill(x+13,y+27,8,3,WHITE);
        return;
    }
    for (int i = 0; i < 2; ++i) {
        int eye = x+4+i*16;
        fill(eye,y+13,10,3,WHITE);
        fill(eye+2,y+11,6,2,WHITE);
        fill(eye+2,y+12,4,4,RED);
    }
    PATH(x+17,y+27,WHITE,MEDIUM, -5,-3,-3,-3,-3,-6,3,-6,3,-3,5,-3,5,4,3,4,
         3,6,-3,6,-3,4,-5,4,-5,-3);
    fill(x+14,y+26,6,5,RED);
    fill(x+15,y+27,4,3,mix(LAVA,EMBER,pulse));
    fireball(amount,x+17,y+27);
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
    /* Mask only the ledges that enter the silhouette. */
    fill(126,79,3,4,BLACK);
    fill(96,109,6,4,BLACK);
    fill(96,133,6,4,BLACK);
    fill(218,109,6,4,BLACK);
    fill(218,139,6,4,BLACK);
    PATH(160,y,BLUE,BOLD, -32,94,-62,94,-62,64,-32,64, UP, 32,94,62,94,62,64,32,64,
         UP, -32,76,-32,118,32,118,32,76,
         UP, -16,64,-16,71,-8,71,-8,77,8,77,8,71,16,71,16,64);
    PATH(160,y,COPPER,MEDIUM, -62,95,-62,118, UP, 62,95,62,118);
    PATH(160,y,0x754831,BOLD, -32,24,-32,0,32,0,32,24);
    PATH(160,y,COPPER,MEDIUM, -32,24,-24,24,-24,16,24,16,24,24,32,24);
    PATH(160,y,COPPER,MEDIUM, -32,24,-32,64,32,64,32,24);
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
    for (int i = 0; i < LAYER_COUNT; ++i) layer[i] = op1_find_node(scr,layer_id[i]);
    visible = -1;
    for (int i = 0; i < OP1_VOICES; ++i) { previous[i] = sc_meter[i]; age[i] = 1000; }
    clock_ms = pulse = lift = 0;
    last_green = last_white = 0;
}

/* Draw an intermediate frame between encoder detents. Keep first frame,
 * patch changes and the zero position immediate. */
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
    int hills = convert(heat,40);
    int green = movement(k[1], &last_green), white = movement(k[2], &last_white);
    int resting = backdrop(scr,dt,heat,hills,green,white);
    highlights(heat);
    shore(heat);
    flames(convert(heat,176));
    if (hills >= 128) {
        blaze(green);
        ghast(white);
    } else {
        if (green) creeper(green);
        int bone = white ? mix(BONE, WHITE, white >> 7) : BONE;
        skull_top(bone,resting ? 6 : 16);
        if (!resting) skeleton(bone);
        /* Close the outline after the jaw to preserve the antialiased corner. */
        line(265,39,265,23,MEDIUM,bone);
        if (white) arrow(white);
    }
    portrait((k[0] + 127) >> 7);
    if (active) for (int i = 0; i < OP1_VOICES; ++i) if (age[i] < 840) {
        int x = (i & 1) ? 197 + i * 5 : 119 - i * 5;
        int y = 89 - age[i] / 11 - i%3 * 3;
        int color = mix(WHITE, heat > 140 ? RED : BLUE, age[i] / 4);
        fill(x, y, 3, 3, color); fill(x + 4, y + 6, 1, 1, color);
    }
}

const op1_screen_t SCREEN_sinecraft = { init, update };
