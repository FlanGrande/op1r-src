/* Sinecraft — felt and glass. Copyright (C) 2026 Flan.
 * GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#include "sinecraft.h"

typedef struct {
    uint32_t reserved;             /* firmware vtable */
    uint32_t phase, twin, bar, rng;
    int32_t air, bass, pole1, pole2;
} Voice;
_Static_assert(sizeof(Voice) <= OP1_VOICE_SIZE, "voice scratch overflow");

/* Slow state lives outside the 32-byte scratchpad. Only render writes it:
 * note_on can be interrupted, so publish a new strike with a single store. */
typedef struct {
    uint32_t seen, breath;
    int32_t knob[4], ring, spark;
    int attack, gain;
} Control;
static Control controls[OP1_VOICES];
static volatile uint32_t strikes[OP1_VOICES];
volatile uint32_t sc_meter[OP1_VOICES];

static void start(void *self, const int16_t *params)
{
    (void)params;
    strikes[op1_voice_index(self)]++;
}

static int approach(int old, int target)
{
    int d = target - old;
    return old + (d < 0 ? -((-d + 7) >> 3) : (d + 7) >> 3);
}

/* Short passes over the existing output buffer keep each set of live
 * coefficients small enough for Blackfin registers. The sum of the absolute
 * oscillator gains is below 30,000, so the intermediate mix fits in int16_t. */
static inline __attribute__((always_inline)) void carrier(Voice *v, int16_t *out,
    const int16_t *sin, int root, int second, int third, int warp, int grit)
{
    uint32_t ph = v->phase;
    for (int n = 0; n < OP1_BLOCK; ++n) {
        ph += (uint32_t)OP1_PITCH_INC[n];
        int p = ph >> 19;
        int h2 = op1_sin_q(sin, p * 2);
        int index = p;
        if (warp) {
            int stair = ((h2 + 2048) >> 12) * 4096;
            if (grit) {
                int coarse = ((h2 + 8192) >> 14) * 16384;
                stair += op1_mul16(coarse - stair, grit);
            }
            index += op1_mul16(warp, stair);
        }
        out[n] = op1_mul16(root, op1_sin_q(sin, index))
               + op1_mul16(second, h2) + op1_mul16(third, op1_sin_q(sin, p * 3));
    }
    v->phase = ph;
}

/* Select one of three fixed mixes per block. There is no octave above
 * the pitch where the bar drops out. */
static inline __attribute__((always_inline)) void partials(Voice *v, int16_t *out,
    const int16_t *sin, int twin_gain, int bell, int octave, int modes)
{
    uint32_t twin = v->twin, bar = v->bar;
    /* Even a muted oscillator tracks the exact per-sample glide. */
    for (int n = 0; n < OP1_BLOCK; ++n) {
        uint32_t step = OP1_PITCH_INC[n];
        twin += step + (step >> 11);
        bar += 4u * step + (step >> 4);
        int y = out[n] + op1_mul16(twin_gain, op1_sin_q(sin, twin >> 19));
        if (modes >= 1) y += op1_mul16(bell, op1_sin_q(sin, bar >> 19));
        if (modes == 2) y += op1_mul16(octave, op1_sin_q(sin, bar >> 18));
        out[n] = y;
    }
    v->twin = twin;
    v->bar = bar;
}

static void envelope(Voice *v, int16_t *out, int gain, int delta, int cutoff)
{
    if (cutoff == 32768) {
        for (int n = 0; n < OP1_BLOCK; ++n) {
            gain += delta;
            out[n] = op1_mul16(out[n], gain >> 7);
        }
        /* At unity both poles follow the last sample exactly, retaining
         * their fractional residue for when red is turned back up. */
        int last = out[OP1_BLOCK-1] * 32768;
        v->pole1 = last + (v->pole1 & 32767);
        v->pole2 = last + (v->pole2 & 32767);
    } else {
        int a = v->pole1, b = v->pole2;
        for (int n = 0; n < OP1_BLOCK; ++n) {
            gain += delta;
            int y = op1_mul16(out[n], gain >> 7);
            a += (y - (a >> 15)) * cutoff;
            b += ((a >> 15) - (b >> 15)) * cutoff;
            out[n] = b >> 15;
        }
        v->pole1 = a;
        v->pole2 = b;
    }
}

static void fuse(Voice *v, int16_t *out, int gain, int delta, int hiss)
{
    if (!hiss) {
        /* 128 applications of x -> 1664525*x + 1013904223, modulo 2^32.
         * Preserve the sequence (including the next spark) for green sweeps. */
        _Static_assert(OP1_BLOCK == 128, "recompute the LCG jump for this block size");
        v->rng = v->rng * 0x8969e201u + 0x7b1ed280u;
        return;
    }
    uint32_t rng = v->rng;
    int air = v->air, bass = v->bass;
    for (int n = 0; n < OP1_BLOCK; ++n) {
        rng = rng * 1664525u + 1013904223u;
        int noise = (int)(rng >> 16) - 32768;
        air += (noise - air) >> 1;
        bass += (noise - bass) >> 3;
        gain += delta;
        int sample = out[n] + op1_mul16(op1_mul16(air - bass, hiss), gain >> 7);
        out[n] = op1_sat16(sample);
    }
    v->rng = rng;
    v->air = air;
    v->bass = bass;
}

static void render(void *self, int16_t *out, const int16_t *params)
{
    Voice *v = self;
    int id = op1_voice_index(self);
    Control *c = &controls[id];
    uint32_t strike = strikes[id];
    if (c->seen != strike) {
        c->seen = strike;
        v->phase = v->twin = v->bar = 0;
        v->rng = 0x34ce21u + 0x9e3779b9u * (id + strike * 7u);
        v->air = v->bass = v->pole1 = v->pole2 = 0;
        c->breath = 1393 * id;
        c->ring = 32767 * 256;
        c->attack = c->gain = c->spark = 0;
        for (int k = 0; k < 4; k++) c->knob[k] = params[k];
    }
    for (int k = 0; k < 4; k++) c->knob[k] = approach(c->knob[k], params[k]);
    int blue = c->knob[0], green = c->knob[1], white = c->knob[2], red = c->knob[3];
    const int16_t *sin = op1_sin_tab();
    int vel = op1_voice_vel_gain(self);
    int touch = 11264 + op1_mul16(vel, 21504);
    int motion = op1_sin_q(sin, c->breath);
    c->breath += 2 + (id & 1);

    /* The two timbres age in parallel, even when one isn't being heard. At C5
     * the bar loses about 10 dB in 0.5 s. Lower bars ring longer. */
    int rate = OP1_PITCH_INC[0] >> 18;
    if (rate > 110) rate = 110;
    if (rate < 0) rate = 0;
    int ring = c->ring >> 8;
    c->ring -= ((c->ring >> 8) * (120 + rate) + 255) >> 8;
    int pad = 32767 - white;
    int felt = op1_mul16(pad, 21300 + op1_mul16(11000, ring) + (motion >> 6));
    int glass = op1_mul16(white, ring);
    int strength = felt + glass;
    /* Short attack ramp, with no steps between audio blocks. T2 still
     * controls the overall volume and release. */
    int speed = 1350 + (white >> 5);
    c->attack = c->attack + speed > 32767 ? 32767 : c->attack + speed;
    int level = op1_mul16(op1_mul16(strength, c->attack), vel);
    int gain = c->gain * OP1_BLOCK, delta = level - c->gain;
    c->gain = level;

    /* Above halfway, white brings up the stretched bar and its octave.
     * Leave some shimmer after the strike. Fade out the octave as it
     * approaches the output band edge (about 15 to 20 kHz). */
    int bright = white > 16384 ? (white - 16384) * 2 : 0;
    int shine = op1_mul16(bright, touch);
    int pitch = OP1_PITCH_INC[0];
    int twin_gain = op1_mul16(pad, 2350 + (motion >> 6));
    int second = op1_mul16(pad, 950 + op1_mul16(touch, 500 + (ring >> 4)));
    int third = op1_mul16(pad, 260 + op1_mul16(touch, ring >> 5));
    int bell = op1_mul16(white, op1_mul16(touch, 1050 + (ring >> 4)))
             + op1_mul16(shine, 3000 + (ring >> 5));
    int octave = op1_mul16(shine, 1300 + op1_mul16(ring, 2650));
    if (pitch >= 120000000) octave = 0;
    else if (pitch > 120000000 - (1 << 25)) octave = op1_mul16(octave, (120000000 - pitch) >> 10);
    if (pitch > 235000000) bell = 0;
    if (pitch > 320000000) third = 0;
    if (pitch > 480000000) second = 0;
    /* Trade some fundamental for the new partials rather than simply
     * raising the output level. No trim where the modes are disabled. */
    int root = 13500 - twin_gain - (octave >> 2) - (bell ? shine >> 5 : 0);
    int grit = blue > 16384 ? (blue - 16384) * 2 : 0;
    int warp = op1_mul16(blue, 680 + (blue >> 4)) + (grit >> 5);
    int crush = op1_mul16(grit, grit);
    /* A little extra air every few blocks. Filter the same noise at two
     * rates and subtract to isolate the fuse from the body of the note. */
    c->spark -= c->spark >> 3;
    if ((v->rng >> 26) == 0) c->spark = 3000;
    int hiss = op1_mul16(green, 500 + (green >> 3) + c->spark);
    /* Two poles in series. Full red keeps a little key tracking; at zero
     * the coefficient is unity (transparent). */
    int open = 32768 - red;
    int floor = 1050 + (OP1_PITCH_INC[0] >> 14);
    if (floor > 17000) floor = 17000;
    int cutoff = floor + op1_mul16(32768 - floor, op1_mul16(open, op1_mul16(open, open)));

    if (!gain && !level && !(v->pole1 >> 15) && !(v->pole2 >> 15)) {
        /* Fully decayed chime: advance phases, but skip synthesis. */
        uint32_t ph = v->phase, twin = v->twin, bar = v->bar;
        for (int n = 0; n < OP1_BLOCK; ++n) {
            uint32_t step = OP1_PITCH_INC[n];
            ph += step;
            twin += step + (step >> 11);
            bar += 4u * step + (step >> 4);
            out[n] = 0;
        }
        v->phase = ph; v->twin = twin; v->bar = bar;
    } else {
        if (!warp) carrier(v, out, sin, root, second, third, 0, 0);
        else if (!grit) carrier(v, out, sin, root, second, third, warp, 0);
        else carrier(v, out, sin, root, second, third, warp, grit);
        if (octave) partials(v, out, sin, twin_gain, bell, octave, 2);
        else if (bell) partials(v, out, sin, twin_gain, bell, 0, 1);
        else partials(v, out, sin, twin_gain, 0, 0, 0);
        if (crush) for (int n = 0; n < OP1_BLOCK; ++n) {
            int y = out[n], crushed = ((y + 2048) >> 12) * 4096;
            out[n] = y + op1_mul16(crushed - y, crush);
        }
        envelope(v, out, gain, delta, cutoff);
    }
    fuse(v, out, gain, delta, hiss);
    int peak = 0;
    for (int n = 0; n < OP1_BLOCK; n += 8) {
        int audible = op1_mul16(out[n] < 0 ? -out[n] : out[n], OP1_VOICE_ENV[n]);
        if (audible > peak) peak = audible;
    }
    sc_meter[id] = ((sc_meter[id] + 0x01000000u) & 0xff000000u) | ((strike & 255u) << 16) | peak;
}

const op1_engine_t ENGINE_sinecraft = { start, render, 0, {0, 0, 0, 0} };
