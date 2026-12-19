/* Sinecraft desktop host. Copyright (C) 2026 Flan.
 * GPL-3.0-or-later with the OP-1 firmware permission. */
#include "demo.h"
#include <math.h>
#include <string.h>

/* The demo uses the same firmware replacements as the SDK harness. */
int16_t host_sine[8192], host_voice_vel[6], host_voice_env[128], host_knobs[8][8];
int32_t host_pitch_inc[128];
_Alignas(4) uint8_t host_voice_mem[6 * 0x24];
int host_slot;
int octave = 3, looping, sustain;
const Patch patches[PATCHES] = {
    {"Piano", {0, 0, 0, 0}},
    {"Chime", {0, 0, 32767, 0}},
    {"Fuse", {0, 32767, 0, 0}},
    {"Glitch", {32767, 0, 0, 0}},
    {"Nether", {0, 0, 0, 32767}}
};

typedef struct {
    int source, note, step, held;
    unsigned started;
    double env;
    int last, tail, fade;
} Slot;
static Slot slots[OP1_VOICES];
static unsigned serial, cursor;
enum { TAPS = 31 };
static double fir[TAPS], history[TAPS];
static int pos;

void patch(int n)
{
    memcpy(host_knobs[0], patches[n].knob, sizeof patches[n].knob);
}

void audio_init(void)
{
    for (int i = 0; i < 8192; i++) host_sine[i] = lrint(32767 * sin(2 * M_PI * i / 8192));
    /* 2:1 half-band decimator; firmware supplies this stage on hardware. */
    for (int i = 0; i < TAPS; ++i) {
        double x = i - TAPS / 2, t = 2 * M_PI * i / (TAPS - 1);
        fir[i] = (x == 0 ? .5 : sin(.5 * M_PI * x) / (M_PI * x)) * (.42 - .5 * cos(t) + .08 * cos(2*t));
    }
    patch(0);
}

void press(int source, int note, int velocity)
{
    /* Free slot first, then quietest release, then oldest sounding key. */
    int v = 0;
    for (int i = 0; i < OP1_VOICES; ++i) {
        Slot *a = &slots[i], *b = &slots[v];
        if (!a->source) { v = i; break; }
        if (a->held < b->held || (a->held == b->held &&
            (a->held ? a->started < b->started : a->env < b->env))) v = i;
    }
    int inc = lrint(4294967296.0 * 440 * exp2((note - 69) / 12.0) / OP1_VOICE_RATE);
    slots[v] = (Slot){source, note, inc, 2, ++serial, 0, 0, slots[v].last, 128};
    host_voice_vel[v] = velocity << 8;
    ENGINE_sinecraft.note_on(OP1_VOICE(v), host_knobs[0]);
}

/* T2 still owns the release. Stop accepting new sympathetic strikes
 * only when the damper returns, including on pedal-up and loop stop. */
static void damp(int slot)
{
    if (!slots[slot].held) return;
    slots[slot].held = 0;
    ENGINE_sinecraft.note_off(OP1_VOICE(slot));
}

void release(int source)
{
    for (int i = 0; i < OP1_VOICES; i++) if (slots[i].source == source && slots[i].held == 2) {
        if (sustain && source < PLAYER) slots[i].held = 1;
        else damp(i);
    }
}

void pedal(int on)
{
    sustain = on;
    if (!on) for (int i = 0; i < OP1_VOICES; i++) if (slots[i].held == 1) damp(i);
}

int lit_key(int note)
{
    for (int i = 0; i < OP1_VOICES; i++) if (slots[i].note == note && slots[i].held) return 1;
    return 0;
}

void loop(int on)
{
    looping = on;
    cursor = 0;
    for (int i = 0; i < OP1_VOICES; ++i) if (slots[i].source >= PLAYER) damp(i);
}

void stop_all(void)
{
    loop(0);
    pedal(0);
    for (int i = 0; i < OP1_VOICES; ++i) damp(i);
}

/* Four bars, three sustained voices and a little descending answer. */
static void sequence(void)
{
    static const int chords[][3] = {{50,57,64}, {46,53,62}, {48,55,65}, {43,53,58}};
    static const int tune[LOOP_STEPS] = {
        0,69,0,72,74,0,0,65, 0,0,69,0,67,65,0,0,
        64,0,67,0,0,72,0,76, 74,0,0,69,0,65,0,0
    };
    if (cursor % STEP_FRAMES == 0) {
        int i = cursor / STEP_FRAMES;
        int shift = (octave - 3) * 12;
        if (!(i % 8)) for (int j = 0; j < 3; j++) {
            release(PLAYER + j);
            press(PLAYER + j, chords[i / 8][j] + shift, 79 - 6 * j);
        }
        if (tune[i] || !(i % 2)) release(PLAYER + 3);
        if (tune[i]) press(PLAYER + 3, tune[i] + shift, 93 + 4 * (i % 5));
    }
    cursor = (cursor + FRAMES) % (STEP_FRAMES * LOOP_STEPS);
}

void audio_block(int16_t out[FRAMES])
{
    if (looping) sequence();
    int mix[OP1_BLOCK] = {0};
    for (int i = 0; i < OP1_VOICES; ++i) {
        Slot *s = &slots[i];
        if (!s->source) continue;
        int16_t buf[OP1_BLOCK];
        for (int n = 0; n < OP1_BLOCK; n++) {
            /* Short T2-style attack, full sustain, exponential release. */
            s->env = s->held ? fmin(1, s->env + 1.0 / 1058) : s->env * .999962;
            host_voice_env[n] = lrint(s->env * 32767);
            host_pitch_inc[n] = s->step;
        }
        ENGINE_sinecraft.render(OP1_VOICE(i), buf, host_knobs[0]);
        for (int n = 0; n < OP1_BLOCK; n++) {
            int y = op1_mul16(buf[n], host_voice_env[n]);
            if (s->fade) y += s->tail * s->fade-- / 128;
            mix[n] += y;
            s->last = y;
        }
        if (!s->held && s->env < .00003) *s = (Slot){0};
    }
    for (int n = 0; n < OP1_BLOCK; n++) {
        history[pos] = mix[n];
        pos = (pos + 1) % TAPS;
        if (n & 1) {
            double val = 0;
            for (int j = 0; j < TAPS; ++j) val += history[(pos + j) % TAPS] * fir[j];
            out[n / 2] = op1_sat16(lrint(val * .38));
        }
    }
}
