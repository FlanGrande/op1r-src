/* Copyright (C) 2026 Flan. GPL-3.0-or-later with the OP-1 firmware permission. */
#include "demo.h"
#include <math.h>
#include <string.h>

enum { INK = 0x212426, GRAY = 0x656768, CASE = 0xdadbd8, PAPER = 0xf8f8f5,
       KEY_X = 35, KEY_Y = 516, KEY_W = 70, KEY_H = 164 };
static const int colors[] = {0x4d9eff, 0x00ed95, 0xffffff, 0xff3a5d};
static const char *names[] = {"Herobrine", "Creeper", "Skeleton", "Nether"};
static const char letters[] = "zsxdcvgbhnjmq2w3er5t6y7ui";
static const int natural[] = {0, 2, 4, 5, 7, 9, 11, 12, 14, 16, 17, 19, 21, 23, 24};
static int drag = -1, mouse_note = -1, mx, my;
static cairo_t *ctx;

static void color(int rgb)
{
    cairo_set_source_rgb(ctx, (rgb >> 16) / 255., (rgb >> 8 & 255) / 255., (rgb & 255) / 255.);
}

static void rect(double x, double y, double w, double h, double r, int rgb)
{
    cairo_new_path(ctx);
    color(rgb);
    if (!r) cairo_rectangle(ctx, x, y, w, h);
    else {
        cairo_arc(ctx, x+w-r, y+r, r, -M_PI_2, 0);
        cairo_arc(ctx, x+w-r, y+h-r, r, 0, M_PI_2);
        cairo_arc(ctx, x+r, y+h-r, r, M_PI_2, M_PI);
        cairo_arc(ctx, x+r, y+r, r, M_PI, M_PI*1.5);
        cairo_close_path(ctx);
    }
    cairo_fill(ctx);
}

static void text(const char *s, int x, int y, int size, int rgb, int center)
{
    cairo_select_font_face(ctx, "Inter", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(ctx, size);
    cairo_text_extents_t ex;
    cairo_text_extents(ctx, s, &ex);
    cairo_move_to(ctx, center ? round(x - ex.x_advance / 2) : x, y);
    color(rgb);
    cairo_show_text(ctx, s);
}

/* Same flat line ends and Q10 coordinates as the OP-1 raster calls. */
/* The standalone demo has no SVG loader. Request the equivalent C strokes. */
void *host_find_node(void *scr, const char *id) { (void)scr; (void)id; return NULL; }
void host_node_set_visible(void *node, int on) { (void)node; (void)on; }
void host_screen_draw(void *scr, int dt)
{
    (void)scr; (void)dt;
    rect(0, 0, 320, 160, 0, 0);
}
void *host_raster(void) { return ctx; }
void host_raster_line(void *r, const void *a, const void *b, int32_t w, const uint8_t *c)
{
    const op1_pt *p = a, *q = b;
    cairo_set_source_rgba(r, c[0]/255., c[1]/255., c[2]/255., c[3]/255.);
    cairo_set_line_width(r, w / 1024.);
    cairo_move_to(r, p->x / 1024., p->y / 1024.);
    cairo_line_to(r, q->x / 1024., q->y / 1024.);
    cairo_stroke(r);
}

static int knob_x(int i) { return 806 + (i & 1) * 182; }
static int knob_y(int i) { return 151 + (i >> 1) * 181; }
static int knob_at(int x, int y)
{
    for (int i = 0; i < 4; i++) {
        double dx = x - knob_x(i), dy = y - knob_y(i);
        if (dx*dx + dy*dy < 65*65) return i;
    }
    return -1;
}

static void knob(int i)
{
    int x = knob_x(i), y = knob_y(i);
    double value = host_knobs[0][i] / 32767.;
    double start = .75*M_PI, angle = start + value * 1.5*M_PI;
    cairo_save(ctx);
    cairo_translate(ctx, x, y);
    for (int j = 0; j <= 28; j++) {
        double t = start + 1.5*M_PI*j/28;
        double d = j % 7 ? 2 : 4;
        rect(round(60*cos(t)-d/2), round(60*sin(t)-d/2), d, d, d/2,
             j <= value*28 ? INK : 0xa2a6a6);
    }
    rect(-49, -43, 98, 98, 49, 0xb8bcb9);
    rect(-48, -46, 96, 96, 48, INK);
    rect(-46, -46, 92, 92, 46, colors[i]);
    if (knob_at(mx, my) == i || drag == i) {
        cairo_arc(ctx, 0, 0, 51, 0, M_PI * 2);
        cairo_set_line_width(ctx, 2); color(INK); cairo_stroke(ctx);
    }
    cairo_rotate(ctx, angle);
    rect(24, -3, 19, 6, 2, INK);
    cairo_restore(ctx);
    char label[48];
    snprintf(label, sizeof label, "%s  %d", names[i], (int)round(value * 100));
    text(label, x, y+79, 15, INK, 1);
}

enum { DOWN = PATCHES, UP, PLAY, BUTTONS };
static const int bx[] = {35, 160, 285, 410, 535, 698, 814, 903};
static int bw(int i) { return i < PATCHES ? 117 : i == PLAY ? 182 : 46; }
static int button_at(int x, int y)
{
    if (y >= 447 && y < 493)
        for (int i = 0; i < BUTTONS; i++) if (x >= bx[i] && x < bx[i] + bw(i)) return i;
    return -1;
}

static void buttons(void)
{
    char label[48];
    for (int i = 0; i < BUTTONS; i++) {
        int active = i < PATCHES ? !memcmp(host_knobs[0], patches[i].knob, sizeof patches[i].knob)
                                 : i == PLAY && looping;
        int hover = button_at(mx, my) == i;
        int fg = active ? PAPER : INK, bg = active ? INK : hover ? 0xffffff : 0xf0f0ed;
        int x = bx[i], w = bw(i);
        rect(x, 450, w, 44, 9, 0xb1b4b2); rect(x, 447, w, 44, 9, bg);
        if (i < PATCHES) {
            snprintf(label, sizeof label, "F%d", i+1);
            text(label, x+12, 474, 12, active ? 0xaaafb2 : GRAY, 0);
            text(patches[i].name, x+39, 475, 15, fg, 0);
        } else if (i == PLAY) {
            if (active) rect(x+20, 462, 14, 14, 2, colors[3]);
            else {
                color(INK); cairo_move_to(ctx, x+20, 460); cairo_line_to(ctx, x+34, 469);
                cairo_line_to(ctx, x+20, 478); cairo_close_path(ctx); cairo_fill(ctx);
            }
            text(active ? "Stop loop" : "Play loop", x+51, 475, 16, fg, 0);
        } else text(i == DOWN ? "−" : "+", x+23, 476, 22, INK, 1);
    }
    snprintf(label, sizeof label, "C%d", octave);
    text(label, 779, 475, 16, INK, 1);
}

static int key_at(int x, int y)
{
    x -= KEY_X; y -= KEY_Y;
    if (x < 0 || x >= KEY_W*15 || y < 0 || y >= KEY_H) return -1;
    if (y < 99) for (int i = 1; i < 15; i++) {
        if (natural[i] - natural[i-1] == 2 && abs(x - i*KEY_W) < 21) return natural[i]-1;
    }
    return natural[x / KEY_W];
}

static void key(int semitone, int x, int black)
{
    int playing = lit_key(12*(octave+1) + semitone);
    int w = black ? 42 : KEY_W-3, h = black ? 99 : KEY_H;
    int hover = key_at(mx, my) == semitone;
    int face = black ? (hover ? 0x444a4d : INK) : (hover ? 0xffffff : PAPER);
    rect(x, KEY_Y, w, h, 6, black ? 0x131719 : 0xb0b3b0);
    rect(x, KEY_Y, w, h - (playing ? 1 : 5), 6, playing ? colors[0] : face);
    char letter[2] = {(char)SDL_toupper(letters[semitone]), 0};
    text(letter, x + w/2, KEY_Y + h - 21 + playing*3, 15,
         playing ? INK : (black ? 0xc7caca : GRAY), 1);
}

/* Redraw the case and controls only when something visible changes. The
 * sequencer can light keys without an input event, so sample those too. */
static int controls_changed(void)
{
    int notes = 0;
    for (int i = 0; i < 25; ++i)
        if (lit_key(12*(octave+1) + i)) notes |= 1 << i;
    const int state[] = {
        host_knobs[0][0], host_knobs[0][1], host_knobs[0][2], host_knobs[0][3],
        octave, sustain, looping, knob_at(mx,my), button_at(mx,my), key_at(mx,my), drag, notes
    };
    static int last[sizeof state / sizeof *state];
    if (!memcmp(last, state, sizeof state)) return 0;
    memcpy(last, state, sizeof state);
    return 1;
}

static void controls(void)
{
    rect(0, 0, WIDTH, HEIGHT, 0, CASE);
    for (int i = 0; i < 4; i++) rect(35 + (i&1)*14, 24 + (i>>1)*14, 12, 12, 2, colors[i]);
    text("sinecraft", 73, 49, 32, INK, 0);
    text("FLAN   /   OP-1", 964, 44, 16, GRAY, 0);
    rect(35, 70, 672, 355, 16, 0xaeb1af);
    rect(35, 70, 672, 352, 16, 0x191b1d);
    for (int i = 0; i < 4; ++i) knob(i);
    buttons();
    for (int i = 0; i < 15; i++) key(natural[i], KEY_X + i*KEY_W+1, 0);
    for (int i = 1; i < 15; i++) if (natural[i]-natural[i-1] == 2)
        key(natural[i]-1, KEY_X+i*KEY_W-21, 1);
    text("Drag or scroll knobs    /    Shift  fine", 35, 712, 14, GRAY, 0);
    text("←  →   octave", 430, 712, 14, GRAY, 0);
    text("Space  sustain", 589, 712, 14, sustain ? INK : GRAY, 0);
    rect(700, 702, 9, 9, 4, sustain ? colors[1] : 0xb6bab6);
    text("Enter  loop", 790, 712, 14, GRAY, 0);
    text("Esc  stop", 1011, 712, 14, GRAY, 0);
}

SDL_Rect panel(cairo_t *cr, int dt)
{
    const SDL_Rect display = {51, 86, 640, 320};
    ctx = cr;
    int redraw = controls_changed();
    if (redraw) controls();
    cairo_save(ctx);
    cairo_new_path(ctx);
    cairo_rectangle(ctx, display.x, display.y, display.w, display.h);
    cairo_clip(ctx);
    cairo_translate(ctx, display.x, display.y); cairo_scale(ctx, 2, 2);
    SCREEN_sinecraft.update(NULL, dt);
    cairo_restore(ctx);
    return redraw ? (SDL_Rect){0, 0, WIDTH, HEIGHT} : display;
}

static void turn(int k, int delta)
{
    int v = host_knobs[0][k] + delta;
    host_knobs[0][k] = v < 0 ? 0 : v > 32767 ? 32767 : v;
}

static void mouse_play(int n)
{
    if (n == mouse_note) return;
    release(MOUSE);
    mouse_note = n;
    if (n >= 0) press(MOUSE, 12*(octave+1) + n, 118);
}

static void action(int i)
{
    if (i < 0) return;
    if (i < PATCHES) patch(i);
    if (i == UP && octave < 6) octave++;
    if (i == DOWN && octave > 0) octave--;
    if (i == PLAY) loop(!looping);
}

void handle(const SDL_Event *e)
{
    int fine = SDL_GetModState() & KMOD_SHIFT;
    switch (e->type) {
    case SDL_MOUSEBUTTONDOWN:
        if (e->button.button != SDL_BUTTON_LEFT) return;
        mx = e->button.x; my = e->button.y;
        drag = knob_at(mx, my);
        if (drag >= 0 && e->button.clicks == 2) host_knobs[0][drag] = 0;
        action(button_at(mx, my));
        mouse_play(key_at(mx, my));
        break;
    case SDL_MOUSEBUTTONUP:
        if (e->button.button == SDL_BUTTON_LEFT) { drag = -1; mouse_play(-1); }
        break;
    case SDL_MOUSEMOTION:
        mx = e->motion.x; my = e->motion.y;
        if (drag >= 0) turn(drag, (e->motion.xrel - e->motion.yrel) * (fine ? 18 : 180));
        else if (mouse_note >= 0) mouse_play(key_at(mx, my));
        break;
    case SDL_MOUSEWHEEL: {
        int i = knob_at(mx, my);
        if (i >= 0) turn(i, e->wheel.y * (fine ? 64 : 656));
        break;
    }
    case SDL_KEYDOWN:
    case SDL_KEYUP: {
        int keycode = e->key.keysym.sym, on = e->type == SDL_KEYDOWN;
        if (e->key.repeat) return;
        const char *p = keycode > 0 && keycode < 128 ? strchr(letters, keycode) : NULL;
        if (p && on) press(1 + (p-letters), 12*(octave+1) + (p-letters), 118);
        else if (p) release(1 + (p-letters));
        else if (keycode == SDLK_SPACE) pedal(on);
        else if (on && keycode >= SDLK_F1 && keycode < SDLK_F1+PATCHES) action(keycode-SDLK_F1);
        else if (on && keycode == SDLK_LEFT) action(DOWN);
        else if (on && keycode == SDLK_RIGHT) action(UP);
        else if (on && keycode == SDLK_RETURN) action(PLAY);
        else if (on && keycode == SDLK_ESCAPE) stop_all();
        break;
    }
    case SDL_WINDOWEVENT:
        if (e->window.event == SDL_WINDOWEVENT_FOCUS_LOST) {
            drag = mouse_note = -1;
            pedal(0);
            for (int i = 1; i <= MOUSE; i++) release(i);
        }
        break;
    }
}
