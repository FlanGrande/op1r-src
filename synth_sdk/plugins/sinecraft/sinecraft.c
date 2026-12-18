/* Sinecraft — piano, chime and synth. Copyright (C) 2026 Flan.
 * GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#include "sinecraft.h"

typedef struct {
    uint32_t reserved;             /* firmware vtable */
    uint32_t phase, twin, sub, rng;
    int32_t air, bass;
} Voice;
_Static_assert(sizeof(Voice) <= OP1_VOICE_SIZE, "voice scratch overflow");

/* Slow state lives outside the 32-byte scratchpad. Only render writes it:
 * note_on can be interrupted, so publish a new strike with a single store. */
typedef struct {
    uint32_t seen, breath;
    int32_t knob[4], ring, spark;
    int attack, hammer, mallet, gain;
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
 * as one register, low half first. */
typedef struct {
    const int16_t *sin;
    const int32_t *pitch;
    const int16_t *bend;
    int16_t second, third, twin, fourth, fifth, bar;
    int32_t gain, delta, crush, root;
    int16_t sixth, seventh, low_root, low_octave;
} Tone;
_Static_assert(OP1_BLOCK == 128 && offsetof(Voice, phase) == 4 &&
               offsetof(Voice, rng) == 16 && offsetof(Voice, bass) == 24 &&
               offsetof(Tone, second) == 12 && offsetof(Tone, gain) == 24 &&
               offsetof(Tone, fifth) == 20 && offsetof(Tone, crush) == 32 &&
               offsetof(Tone, root) == 36 && offsetof(Tone, sixth) == 40 &&
               offsetof(Tone, low_root) == 44, "Blackfin block layout");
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

/* Share a free-running /512 phase between the stretched strings, chime and
 * synth. Wrap each product to one cycle BEFORE indexing the table. */
static inline __attribute__((always_inline)) void partials(Voice *v, int16_t *out,
    const int16_t *sin, int twin_gain, int fourth, int fifth, int bar)
{
    uint32_t twin = v->twin, sub = v->sub;
    /* Even a muted oscillator tracks the exact per-sample glide. */
    for (int n = 0; n < OP1_BLOCK; ++n) {
        uint32_t step = OP1_PITCH_INC[n];
        twin += step + (step >> SC_SUB_SHIFT);
        sub += step >> SC_SUB_SHIFT;
        int y = out[n] + op1_mul16(twin_gain, op1_sin_q(sin, twin >> 19));
        if (fourth) y += op1_mul16(fourth, op1_sin_q(sin, (SC_FOURTH * sub) >> 19));
        if (fifth) y += op1_mul16(fifth, op1_sin_q(sin, (SC_FIFTH * sub) >> 19));
        if (bar) y += op1_mul16(bar, op1_sin_q(sin, (SC_BAR * sub) >> 19));
        out[n] = y;
    }
    v->twin = twin;
    v->sub = sub;
}

/* Extra pairs replay the same pitch path from the block's starting phase.
 * No oscillator state to reset or catch up when a knob brings them in. */
static void pair(uint32_t sub, int16_t *out, const int16_t *sin,
                 unsigned m, unsigned n, int a, int b)
{
    if (!(a | b)) return;
    for (int i = 0; i < OP1_BLOCK; ++i) {
        sub += (uint32_t)OP1_PITCH_INC[i] >> SC_SUB_SHIFT;
        out[i] += op1_mul16(a, op1_sin_q(sin, (m * sub) >> 19))
                + op1_mul16(b, op1_sin_q(sin, (n * sub) >> 19));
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

/* All three envelopes are nonnegative, and their sum fits in signed Q15.
 * For mixed blocks the numerator is < 2^30 and the quotient < 32768,
 * so DIVS + 15 DIVQ give the same integer quotient as the reference. */
static int share(int part, int strength)
{
    if (!part) return 0;
    if (part == strength) return 32767;
#ifdef SC_NATIVE
    int q = part * 32767 * 2;
    __asm__("DIVS(%0, %1);\n\t.rept 15\n\tDIVQ(%0, %1);\n\t.endr\n\t"
            "%0 = %0.L (Z);" : "+&d"(q) : "d"(strength) : "ASTAT");
    return q;
#else
    return part * 32767 / strength;
#endif
}

/* Sweden: relative partial amplitudes from repeated-chord subtraction.
 * Fit early and settled spectra separately, with loudness normalized out
 * so T2 can sustain the strings. One row per 2^21 phase steps (~43 Hz).
 * Smooth between registers, including on glides. */
typedef struct { int16_t hit[5], held[5]; } Key;
static const Key keys[] = {
    /* Hz       attack: fundamental .. fifth        held: fundamental .. fifth */
    /*  86 */ {{ 4900,8080,5110,5670,2440}, { 3500,8200,4430,6730,2910}},
    /* 129 */ {{ 7570,5880,5560,4860,2330}, { 7620,4890,7690,3340,2020}},
    /* 172 */ {{ 9650,5150,4720,3330,1850}, {10140,4210,5310,2360,1390}},
    /* 215 */ {{10860,4750,3360,1740,1230}, {11370,4090,2410,1900, 860}},
    /* 258 */ {{11310,4730,2210, 850, 580}, {11200,4870,1620,1970, 780}},
    /* 301 */ {{11400,4750,1840, 600, 200}, {10900,4860,3270,1520, 950}},
    /* 345 */ {{11730,4220, 940, 300, 170}, {12430,1140, 600, 190,  80}},
    /* 388 */ {{12010,3470, 290, 260, 120}, {12430,1320, 140, 260,  40}},
    /* 431 */ {{12380,1770, 310, 400,  90}, {12470, 590,  90, 160,  80}},
    /* 474 */ {{12400,1630, 370, 190,  60}, {12330,1450, 390,  80,  40}},
    /* 517 */ {{12400,1530, 360, 180,  60}, {12400,1330, 220,  80,  40}}
};

static void strings(int *out, int pitch, int hammer, int touch)
{
    int index = (pitch >> 6) - 2*32768;
    int end = (sizeof keys / sizeof *keys - 1) * 32768;
    if (index < 0) index = 0;
    if (index >= end) index = end-1;
    const Key *k = keys + (index >> 15);
    int frac = index & 32767;
    for (int i = 0; i < 5; ++i) {
        int hit = k[0].hit[i] + op1_mul16(frac, k[1].hit[i] - k[0].hit[i]);
        int hold = k[0].held[i] + op1_mul16(frac, k[1].held[i] - k[0].held[i]);
        int level = hold + op1_mul16(hammer, hit - hold);
        out[i] = i ? op1_mul16(level, touch) : level;
    }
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
        v->air = v->bass = 0;
        c->breath = 1393 * id;
        c->ring = 32767 * 256;
        c->mallet = c->hammer = 32767;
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

    /* White and red each replace piano. Split their overlap evenly, so
     * neither can evict the other. Use exact Q15 unity at the end stops. */
    white += white >> 14;
    red += red >> 14;
    int overlap = op1_mul16(white, red);
    int piano = 32768 - white - red + overlap;
    int chime = white - (overlap >> 1);
    int synth = red - (overlap - (overlap >> 1));

    /* All three age from key-down. Haggstrom's higher notes ring for
     * less time. Bound the extrapolation outside the measured register. */
    int pitch = OP1_PITCH_INC[0];
    int rate = pitch >> 17;
    if (rate > 480) rate = 480;
    if (rate < 126) rate = 126;
    int ring = c->ring >> 8;
    c->ring -= (ring * (18 + rate) + 255) >> 8;
    /* Separate the fast mallet contact (~11 ms) from the string and
     * unison bloom (~51 ms). Only the piano has a linear attack. */
    c->mallet -= (c->mallet + 7) >> 3;
    c->hammer -= (c->hammer * 29 + 1023) >> 10;
    int mallet = c->mallet, hammer = c->hammer;
    c->attack = c->attack + 2650 > 32767 ? 32767 : c->attack + 2650;
    piano = op1_mul16(piano, c->attack);
    chime = op1_mul16(op1_mul16(chime, ring), 32767 - mallet);
    synth = op1_mul16(synth, 32767 - ((mallet + hammer) >> 1));
    int strength = piano + chime + synth;
    int level = op1_mul16(strength, vel);
    int gain = c->gain * OP1_BLOCK, delta = level - c->gain;
    c->gain = level;

    /* Mix coefficients once per block, then share the oscillators and one
     * gain ramp. A fading strike leaves the sustained sound behind. */
    int w = share(chime, strength), r = share(synth, strength);
    int p = piano ? 32767 - w - r : 0;
    int body = op1_mul16(ring, ring);
    int key[5] = {0};
    if (p) strings(key, pitch, hammer, touch);
    int twin_gain = op1_mul16(p, key[0] >> 4);
    int root = op1_mul16(p, key[0]) - twin_gain;
    int contact = op1_mul16(op1_mul16(p, touch), mallet);
    int second = op1_mul16(p, key[1]) + (contact >> 6);
    int third = op1_mul16(p, key[2]) + (contact >> 7);
    int fourth = op1_mul16(p, key[3]);
    int fifth = op1_mul16(p, key[4]) + (contact >> 7);
    int bass = 36000 - (pitch >> 9);
    if (bass < 0) bass = 0;
    if (bass > 32767) bass = 32767;
    int upper = op1_mul16(op1_mul16(p, touch), bass);
    int sixth = op1_mul16(upper, 1450 + (mallet >> 6));
    int seventh = op1_mul16(upper, 730 + (mallet >> 6));

    /* The bright contact dies well before the bar. A simultaneous higher
     * note in the recording shouldn't become a sustained octave here. */
    int strike_gain = op1_mul16(w, touch);
    root += op1_mul16(w, 14000);
    second += op1_mul16(strike_gain, op1_mul16(body, 300) + (mallet >> 5));
    int bar = op1_mul16(strike_gain, 48 + op1_mul16(body, 355) +
                        op1_mul16(hammer, 620) + op1_mul16(mallet, 3000 + rate * 8));

    /* Subwoofer Lullaby: two clusters of beating lines, strongest around
     * the root and octave. A brighter reed-like third settles after onset. */
    root += op1_mul16(r, 8480 - (motion >> 6));
    twin_gain += op1_mul16(r, 2100 + (motion >> 6));
    second += op1_mul16(r, 7140 + (motion >> 6));
    third += op1_mul16(r, 1700 + (hammer >> 5));
    fourth += op1_mul16(r, 755);
    fifth += op1_mul16(r, 300);
    int low_root = op1_mul16(r, 3200);
    int low_octave = bandlimit(op1_mul16(r, 2550 - (motion >> 6)), pitch, 486000000, 12);

    second = bandlimit(second, pitch, 486000000, 12);
    third = bandlimit(third, pitch, 324000000, 11);
    fourth = bandlimit(fourth, pitch, 242000000, 11);
    fifth = bandlimit(fifth, pitch, 193000000, 10);
    bar = bandlimit(bar, pitch, 148000000, 10);
    int grit = blue > 16384 ? (blue - 16384) * 2 : 0;
    int warp = op1_mul16(blue, 680 + (blue >> 4)) + (grit >> 5);
    int crush = op1_mul16(grit, grit);
    /* A little extra air every few blocks. Filter the same noise at two
     * rates and subtract to isolate the fuse from the body of the note. */
    c->spark -= c->spark >> 3;
    if ((v->rng >> 26) == 0) c->spark = 3000;
    int hiss = op1_mul16(green, 500 + (green >> 3) + c->spark);
    if (!gain && !level) {
        /* Fully decayed bar: advance phases, but skip synthesis. */
        uint32_t ph = v->phase, twin = v->twin, sub = v->sub;
        for (int n = 0; n < OP1_BLOCK; ++n) {
            uint32_t step = OP1_PITCH_INC[n];
            ph += step;
            twin += step + (step >> SC_SUB_SHIFT);
            sub += step >> SC_SUB_SHIFT;
            out[n] = 0;
        }
        v->phase = ph; v->twin = twin; v->sub = sub;
    } else {
#ifdef SC_NATIVE
        const Tone tone = {sin, OP1_PITCH_INC, bend_table(warp, grit),
                           second, third, twin_gain, fourth, fifth, bar,
                           gain, delta, crush, root, sixth, seventh, low_root, low_octave};
        sc_tone(v, out, &tone);
#else
        if (!warp) carrier(v, out, sin, root, second, third, 0, 0);
        else if (!grit) carrier(v, out, sin, root, second, third, warp, 0);
        else carrier(v, out, sin, root, second, third, warp, grit);
        pair(v->sub, out, sin, SC_SIXTH, SC_SEVENTH, sixth, seventh);
        pair(v->sub, out, sin, SC_LOW_ROOT, SC_LOW_OCTAVE, low_root, low_octave);
        if (bar) partials(v, out, sin, twin_gain, fourth, fifth, bar);
        else if (fifth) partials(v, out, sin, twin_gain, fourth, fifth, 0);
        else if (fourth) partials(v, out, sin, twin_gain, fourth, 0, 0);
        else partials(v, out, sin, twin_gain, 0, 0, 0);
        if (crush) for (int n = 0; n < OP1_BLOCK; ++n) {
            int y = out[n], crushed = ((y + 2048) >> 12) * 4096;
            out[n] = y + op1_mul16(crushed - y, crush);
        }
        /* Fuse starts at the same gain, not at the end of this ramp. */
        int ramp = gain;
        for (int n = 0; n < OP1_BLOCK; ++n) {
            ramp += delta;
            out[n] = op1_mul16(out[n], ramp >> 7);
        }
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
