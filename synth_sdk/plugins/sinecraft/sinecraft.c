/* Sinecraft — felt and struck wood. Copyright (C) 2026 Flan.
 * GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#include "sinecraft.h"

typedef struct {
    uint32_t reserved;             /* firmware vtable */
    uint32_t phase, twin, sub, rng;
    int32_t air, bass, pole1, pole2;
} Voice;
_Static_assert(sizeof(Voice) <= OP1_VOICE_SIZE, "voice scratch overflow");

/* Slow state lives outside the 32-byte scratchpad. Only render writes it:
 * note_on can be interrupted, so publish a new strike with a single store. */
typedef struct {
    uint32_t seen, breath;
    int32_t knob[4], ring, spark;
    int attack, mallet, gain;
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

#if defined(__bfin__) && !defined(SC_C_REF)
#define SC_NATIVE
#include <stddef.h>

/* Layout shared with sinecraft_dsp.S. Two consecutive 16-bit gains load
 * as one register, low half first. Keep filter coefficients 32-bit: an
 * open filter has coefficient 32768, not a positive signed halfword. */
typedef struct {
    const int16_t *sin;
    const int32_t *pitch;
    const int16_t *bend;
    int16_t second, third, twin, bar, knock, mallet;
    int32_t gain, delta, cutoff, crush, root;
} Tone;
_Static_assert(OP1_BLOCK == 128 && offsetof(Voice, phase) == 4 &&
               offsetof(Voice, rng) == 16 && offsetof(Voice, pole2) == 32 &&
               offsetof(Tone, second) == 12 && offsetof(Tone, gain) == 24 &&
               offsetof(Tone, knock) == 20 && offsetof(Tone, crush) == 36 &&
               offsetof(Tone, root) == 40, "Blackfin block layout");
extern void sc_tone(Voice *, int16_t *, const Tone *);
extern void sc_hiss(Voice *, int16_t *, int hiss, int gain, int delta);

/* Both quantizers change only at multiples of 2048. Index by the signed
 * top five bits of h2, with zero at the middle of the table. Only the
 * audio interrupt uses this cache; a different voice's LFO can change it. */
static const int16_t *bend_table(int warp, int grit)
{
    static int16_t offsets[32];
    static int last_warp, last_grit;
    if (!warp) return NULL;
    if (warp != last_warp || grit != last_grit) {
        for (int i = -16; i < 16; ++i) {
            int stair = ((i + 1) >> 1) * 4096;
            int coarse = ((i + 4) >> 3) * 16384;
            stair += op1_mul16(coarse - stair, grit);
            offsets[i+16] = op1_mul16(warp, stair);
        }
        last_warp = warp;
        last_grit = grit;
    }
    return offsets + 16;
}
#else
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

/* One free-running /16 phase gives three bar modes without three
 * accumulators. Wrap each product to one cycle BEFORE indexing the table. */
static inline __attribute__((always_inline)) void partials(Voice *v, int16_t *out,
    const int16_t *sin, int twin_gain, int bar, int knock, int mallet)
{
    uint32_t twin = v->twin, sub = v->sub;
    /* Even a muted oscillator tracks the exact per-sample glide. */
    for (int n = 0; n < OP1_BLOCK; ++n) {
        uint32_t step = OP1_PITCH_INC[n];
        twin += step + (step >> 11);
        sub += step >> 4;
        int y = out[n] + op1_mul16(twin_gain, op1_sin_q(sin, twin >> 19));
        if (bar) y += op1_mul16(bar, op1_sin_q(sin, (SC_BAR * sub) >> 19));
        if (knock) y += op1_mul16(knock, op1_sin_q(sin, (SC_KNOCK * sub) >> 19));
        if (mallet) y += op1_mul16(mallet, op1_sin_q(sin, (SC_MALLET * sub) >> 19));
        out[n] = y;
    }
    v->twin = twin;
    v->sub = sub;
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
#endif

static void fuse(Voice *v, int16_t *out, int gain, int delta, int hiss)
{
    if (!hiss) {
        /* 128 applications of x -> 1664525*x + 1013904223, modulo 2^32.
         * Preserve the sequence (including the next spark) for green sweeps. */
        _Static_assert(OP1_BLOCK == 128, "recompute the LCG jump for this block size");
        v->rng = v->rng * 0x8969e201u + 0x7b1ed280u;
        return;
    }
#ifdef SC_NATIVE
    sc_hiss(v, out, hiss, gain, delta);
#else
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
#endif
}

/* Roll each mode off before it reaches 20 kHz on the 44.1 kHz output. */
static int bandlimit(int gain, int pitch, int limit, int shift)
{
    if (pitch >= limit) return 0;
    int fade = (limit - pitch) >> shift;
    return fade >= 32768 ? gain : op1_mul16(gain, fade);
}

/* Both envelopes are nonnegative, and their sum fits in signed Q15.
 * For mixed blocks the numerator is < 2^30 and the quotient < 32768,
 * so DIVS + 15 DIVQ give the same integer quotient as the reference. */
static int wood_share(int wood, int strength)
{
    if (!wood) return 0;
    if (wood == strength) return 32767;
#ifdef SC_NATIVE
    int q = wood * 32767 * 2;
    __asm__("DIVS(%0, %1);\n\t.rept 15\n\tDIVQ(%0, %1);\n\t.endr\n\t"
            "%0 = %0.L (Z);" : "+&d"(q) : "d"(strength) : "ASTAT");
    return q;
#else
    return wood * 32767 / strength;
#endif
}

static void render(void *self, int16_t *out, const int16_t *params)
{
    Voice *v = self;
    int id = op1_voice_index(self);
    Control *c = &controls[id];
    uint32_t strike = strikes[id];
    if (c->seen != strike) {
        c->seen = strike;
        v->phase = v->twin = v->sub = 0;
        v->rng = 0x34ce21u + 0x9e3779b9u * (id + strike * 7u);
        v->air = v->bass = v->pole1 = v->pole2 = 0;
        c->breath = 1393 * id;
        c->ring = 32767 * 256;
        c->mallet = 32767;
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

    /* Age both sounds from key-down, even at either end of the crossfade.
     * The felt swells in 35 ms. The bar reaches full strength in two blocks.
     * Cubing the felt transient gives the wood about 30 dB of decay in
     * half a second at C5, with a longer resonance on lower notes. */
    int rate = OP1_PITCH_INC[0] >> 18;
    if (rate > 110) rate = 110;
    if (rate < 0) rate = 0;
    int ring = c->ring >> 8;
    c->ring -= ((c->ring >> 8) * (120 + rate) + 255) >> 8;
    int mallet = c->mallet;
    c->mallet -= (mallet + 15) >> 4;
    c->attack = c->attack + 1350 > 32767 ? 32767 : c->attack + 1350;
    int strike_attack = c->attack < 2048 ? c->attack * 16 : 32767;
    int felt = op1_mul16(32767 - white, 21300 + op1_mul16(11000, ring) + (motion >> 6));
    felt = op1_mul16(felt, c->attack);
    int decay = op1_mul16(op1_mul16(ring, ring), ring);
    int wood = op1_mul16(op1_mul16(white, decay), strike_attack);
    int strength = felt + wood;
    int level = op1_mul16(strength, vel);
    int gain = c->gain * OP1_BLOCK, delta = level - c->gain;
    c->gain = level;

    /* Factor the crossfade into one ramped gain and one spectral mix. Use
     * the bar's share of the current level, not the knob a second time:
     * the ringing modes must die away even over a sustaining pad. Only
     * mixed blocks need a division. Keep the original Q15 pad endpoint. */
    int mix = wood_share(wood, strength);
    int pad = 32767 - mix;
    int pitch = OP1_PITCH_INC[0];
    int twin_gain = op1_mul16(pad, 2350 + (motion >> 6));
    int second = op1_mul16(pad, 950 + op1_mul16(touch, 500 + (ring >> 4)));
    int third = op1_mul16(pad, 260 + op1_mul16(touch, ring >> 5));
    /* Tune the first overtone to a twelfth (3x). The two higher bending
     * modes (6.375x and 10.5x) only sound during mallet contact. Harder
     * hits excite them more strongly; a soft hit leaves mostly the root. */
    int shine = op1_mul16(mix, touch);
    int impact = op1_mul16(shine, mallet);
    int hard = op1_mul16(impact, touch);
    int bar = op1_mul16(shine, op1_mul16(6600, op1_mul16(decay, ring)));
    int knock = op1_mul16(hard, 4600);
    mallet = op1_mul16(op1_mul16(hard, mallet), 3200);
    bar = bandlimit(bar, pitch, 324000000, 11);
    knock = bandlimit(knock, pitch, 152000000, 10);
    mallet = bandlimit(mallet, pitch, 92000000, 10);
    if (pitch > 320000000) third = 0;
    if (pitch > 480000000) second = 0;
    int root = 13500 - twin_gain + op1_mul16(impact, 2000);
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
        /* Fully decayed bar: advance phases, but skip synthesis. */
        uint32_t ph = v->phase, twin = v->twin, sub = v->sub;
        for (int n = 0; n < OP1_BLOCK; ++n) {
            uint32_t step = OP1_PITCH_INC[n];
            ph += step;
            twin += step + (step >> 11);
            sub += step >> 4;
            out[n] = 0;
        }
        v->phase = ph; v->twin = twin; v->sub = sub;
    } else {
#ifdef SC_NATIVE
        const Tone tone = {sin, OP1_PITCH_INC, bend_table(warp, grit),
                           second, third, twin_gain, bar, knock, mallet,
                           gain, delta, cutoff, crush, root};
        sc_tone(v, out, &tone);
#else
        if (!warp) carrier(v, out, sin, root, second, third, 0, 0);
        else if (!grit) carrier(v, out, sin, root, second, third, warp, 0);
        else carrier(v, out, sin, root, second, third, warp, grit);
        if (mallet) partials(v, out, sin, twin_gain, bar, knock, mallet);
        else if (knock) partials(v, out, sin, twin_gain, bar, knock, 0);
        else if (bar) partials(v, out, sin, twin_gain, bar, 0, 0);
        else partials(v, out, sin, twin_gain, 0, 0, 0);
        if (crush) for (int n = 0; n < OP1_BLOCK; ++n) {
            int y = out[n], crushed = ((y + 2048) >> 12) * 4096;
            out[n] = y + op1_mul16(crushed - y, crush);
        }
        envelope(v, out, gain, delta, cutoff);
#endif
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
