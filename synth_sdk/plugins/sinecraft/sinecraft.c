/* Sinecraft — piano, chime and synth. Copyright (C) 2026 Flan.
 * GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#include "sinecraft.h"
#include <stddef.h>

typedef struct {
    uint32_t reserved;             /* firmware vtable */
    uint32_t phase, twin, sub, rng;
    int32_t air, bass, edge;
} Voice;
_Static_assert(sizeof(Voice) <= OP1_VOICE_SIZE, "voice scratch overflow");

/* Skeleton's mallet and resonator sit outside the bar's amplitude envelope.
 * They still follow its white/red mix and the firmware's T2 envelope. */
enum { TAP_BAR, TAP_WOOD, TAP_EDGE, TAP_BODY, OCTAVE, GLASS, SHIMMER, UNISON, MODES };
typedef struct {
    uint64_t cycles;                 /* accumulated input pitch, 32 fractional bits */
    uint32_t rng;
    int tap, bloom, tail, rise, noise, active, spacing;
    int gain[MODES];
} Resonator;

typedef struct {
    uint32_t phase, step;
    int gain, delta;
    const uint32_t *glide;
} Layer;

/* One contact per strike, never per block. Balanced pairs keep repeated
 * notes centred on the original voicing. Offset the six physical slots so
 * that both retriggering one voice and rotating the allocator vary the hit. */
typedef struct { int8_t hardness, position; } Contact;
static const Contact contacts[] = {
    {  2,-12}, {  9,  4}, { -7,  8}, {  5, -5},
    {-10, -3}, {  3, 10}, { -4,-11}, {  8, -6},
    { -2, 12}, { -9, -4}, {  7, -8}, { -5,  5},
    { 10,  3}, { -3,-10}, {  4, 11}, { -8,  6}
};
_Static_assert(sizeof contacts / sizeof *contacts == SC_CONTACTS, "contact cycle");

typedef struct {
    int pitch;
    int16_t drive[4], level[4]; /* sympathetic energy in the first four modes */
    int active;
} Strings;

/* Slow state lives outside the 32-byte scratchpad. Only render writes it:
 * note_on can be interrupted, so publish a new strike with a single store. */
typedef struct {
    uint32_t seen, breath, drift;
    int32_t knob[4], ring, spark;
    int attack, hammer, mallet, gain;
    int age, board, seam;
    int bar, ratio;
    uint32_t felt;
    Contact contact;
    uint32_t string_phase;
    Strings strings;
    Resonator res;
} Control;
static Control controls[OP1_VOICES];
static volatile uint32_t strikes[OP1_VOICES];
static volatile uint32_t released[OP1_VOICES];
volatile uint32_t sc_meter[OP1_VOICES];

static void start(void *self, const int16_t *params)
{
    (void)params;
    strikes[op1_voice_index(self)]++;
}

static void stop(void *self)
{
    int id = op1_voice_index(self);
    released[id] = strikes[id];
}

static int approach(int old, int target)
{
    int d = target - old;
    return old + (d < 0 ? -((-d + 7) >> 3) : (d + 7) >> 3);
}

#if defined(__bfin__) && !defined(SC_C_REF)
#define SC_NATIVE

/* Layout shared with sinecraft_dsp.S. Two consecutive 16-bit gains load
 * as one register, low half first. */
typedef struct {
    const int16_t *sin;
    const int32_t *pitch;
    const int16_t *bend;
    int16_t second, third, twin, fourth;
    int32_t fifth;
    int32_t gain, delta, crush, root;
    int16_t sixth, seventh, low_root, low_octave;
    int32_t bar, bar_delta, ratio;
    uint32_t drift, drift_step;
    int32_t slew;
} Tone;
_Static_assert(OP1_BLOCK == 128 && offsetof(Voice, phase) == 4 &&
               offsetof(Voice, rng) == 16 && offsetof(Voice, bass) == 24 &&
               offsetof(Tone, second) == 12 && offsetof(Tone, gain) == 24 &&
               offsetof(Tone, fifth) == 20 && offsetof(Tone, crush) == 32 &&
               offsetof(Tone, root) == 36 && offsetof(Tone, sixth) == 40 &&
               offsetof(Tone, low_root) == 44 && offsetof(Tone, bar) == 48 &&
               offsetof(Tone, ratio) == 56 && offsetof(Tone, drift) == 60 &&
               offsetof(Tone, drift_step) == 64 && offsetof(Tone, slew) == 68 &&
               offsetof(Voice, edge) == 28,
               "Blackfin block layout");
/* Return the pitch scan result: steady /512 increment, or -1 for a glide. */
extern int sc_tone(Voice *, int16_t *, const Tone *);
extern void sc_hiss(Voice *, int16_t *, int hiss, int gain, int delta);
extern uint32_t sc_contact(uint32_t rng, int16_t *out, int gain, int delta);
_Static_assert(sizeof(Layer) == 20 && offsetof(Layer, glide) == 16, "Blackfin layer layout");
extern void sc_layers(const Layer *, int16_t *, const int16_t *, int count);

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
 * oscillator gains stays below 31,000 so the intermediate mix fits in int16_t. */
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
    const int16_t *sin, int twin_gain, int fourth, int fifth, uint32_t drift_step)
{
    uint32_t twin = v->twin, sub = v->sub;
    /* Even a muted oscillator tracks the exact per-sample glide. */
    for (int n = 0; n < OP1_BLOCK; ++n) {
        uint32_t step = OP1_PITCH_INC[n];
        twin += step + (step >> SC_SUB_SHIFT) + drift_step;
        sub += step >> SC_SUB_SHIFT;
        int y = out[n] + op1_mul16(twin_gain, op1_sin_q(sin, twin >> 19));
        if (fourth) y += op1_mul16(fourth, op1_sin_q(sin, (SC_FOURTH * sub) >> 19));
        if (fifth) y += op1_mul16(fifth, op1_sin_q(sin, (SC_FIFTH * sub) >> 19));
        out[n] = y;
    }
    v->twin = twin;
    v->sub = sub;
}

/* The strike fades much faster than the note. Interpolate its gain at
 * audio rate to keep the block edges out of the top of the spectrum. */
static void bar_mode(uint32_t sub, int16_t *out, const int16_t *sin, unsigned ratio,
                     int bar, int bar_delta)
{
    if (!(bar | bar_delta)) return;
    for (int n = 0; n < OP1_BLOCK; ++n) {
        sub += (uint32_t)OP1_PITCH_INC[n] >> SC_SUB_SHIFT;
        bar += bar_delta;
        out[n] = op1_sat16(out[n] + op1_mul16(bar >> 7, op1_sin_q(sin, (ratio * sub) >> 19)));
    }
}

/* Extra pairs replay the same pitch path from the block's starting phase.
 * No oscillator state to reset or catch up when a knob brings them in. */
static inline __attribute__((always_inline)) void pair(uint32_t sub, int16_t *out, const int16_t *sin,
                 unsigned m, unsigned n, int a, int b, uint32_t drift, uint32_t drift_step)
{
    if (!(a | b)) return;
    for (int i = 0; i < OP1_BLOCK; ++i) {
        sub += (uint32_t)OP1_PITCH_INC[i] >> SC_SUB_SHIFT;
        drift += drift_step;
        out[i] += op1_mul16(a, op1_sin_q(sin, (m * sub - 3u * drift) >> 19))
                + op1_mul16(b, op1_sin_q(sin, (n * sub - 7u * drift) >> 19));
    }
}

static void sc_layers(const Layer *k, int16_t *out, const int16_t *sin, int count)
{
    for (; count; --count, ++k) {
        uint32_t phase = k->phase;
        int gain = k->gain;
        for (int n = 0; n < OP1_BLOCK; ++n) {
            phase = k->glide ? k->glide[n] * k->step : phase + k->step;
            gain += k->delta;
            out[n] = op1_sat16(out[n] + op1_mul16(op1_sin_q(sin, phase >> 19), gain >> 7));
        }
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

/* Octaves share articulation, not oscillator pitch. Use the same continuous
 * coordinate for notes an octave apart, including bends between keys. The
 * voicing tables interpolate back to their first row at the octave seam. */
#define PHASE_HZ(f) ((f) * 48696) /* rounded 2^32 / 88200 */
#define KEY_HZ(f) (PHASE_HZ(f) >> 12)
static int voice_pitch(int pitch)
{
    if (pitch <= 0) return PHASE_HZ(220);
    while (pitch < PHASE_HZ(220)) pitch *= 2;
    while (pitch >= PHASE_HZ(440)) pitch >>= 1;
    return pitch;
}

/* Sweden: relative string levels estimated at contact, bloom and sustain.
 * Repeated-chord subtraction isolates the melody in the reference mix.
 * Normalize spectra independently: changing overtone balance, T2 in charge
 * of decay. Closer spacing around middle C follows the change of register.
 * Rise is Q15 per block, bloom the fraction of level arriving more slowly. */
typedef struct {
    int32_t pitch;
    int16_t rise, bloom, impact;
    int16_t hit[7], body[7], held[7];
} Key;
static const Key keys[] = {
    {KEY_HZ(220), 2280, 4100, 1550, {10200,6200,2890,1830,1270, 670, 310},
        {11250,4380,2460,1530, 980, 550, 260}, {11400,4030,2040,1950, 830, 540, 250}},
    {KEY_HZ(247), 4070, 1350, 1710, { 6530,10300, 860,1170, 840, 330, 180},
        {11320,4520,2130,1440, 820, 380, 170}, {11640,3910,1310,1970, 710, 470, 200}},
    {KEY_HZ(277), 3400, 1600, 1700, { 9190,8060,2110,1340, 600, 200, 220},
        {11050,5320,1820,1420, 580, 120, 260}, { 9910,6500,2690,2170,1130, 110, 290}},
    {KEY_HZ(294), 3240, 2450, 1690, { 9330,7930,2140,1190, 590, 190, 270},
        {11150,4890,2460,1210, 590, 140, 260}, { 9590,6300,4310,2000,1320, 150, 310}},
    {KEY_HZ(330), 2980, 8900, 1280, {11540,4110,2300, 530, 300, 240,  90},
        {12030,2690,2020, 350, 280, 150,  80}, {12330,1740, 950, 450, 350, 100,  60}},
    {KEY_HZ(370), 2380, 3200, 1380, {10960,5550,1710, 810, 470, 210, 100},
        {11830,3450,1340, 780, 380, 160,  70}, {12040,2750,1120, 880, 390, 130,  60}},
    {KEY_HZ(392), 2450, 3900, 1580, { 9660,7020,2400,1450, 810, 410, 220},
        {11230,4160,2060,1310, 770, 420, 210}, {11390,3890,1810,1650, 680, 390, 180}}
};

/* Each table stores one octave. The interval above its last point ends
 * on the first point at twice its frequency, without a duplicate row. */
static int interval(int pitch, int a, int b)
{
    if (b < a) b *= 2;
    return pitch <= a ? 0 : pitch >= b ? 32768 : share(pitch - a, b - a);
}

static int blend(int a, int b, int amount)
{
    return a + (((b - a) * amount + 16384) >> 15);
}

/* Interpolate the register in pitch space, including during glides. */
static const Key *key_at(int pitch, const Key **next, int *frac)
{
    int lo = 0, hi = sizeof keys / sizeof *keys;
    pitch >>= 12;
    while (lo + 1 < hi) {
        int mid = (lo + hi) / 2;
        if (pitch < keys[mid].pitch) hi = mid;
        else lo = mid;
    }
    *next = hi == sizeof keys / sizeof *keys ? keys : &keys[hi];
    *frac = interval(pitch, keys[lo].pitch, (*next)->pitch);
    return &keys[lo];
}

enum { SETTLED = 168 };

/* Only the audio thread touches the resonators. At a new hammer strike,
 * look for the lowest partial shared with each already held piano key.
 * A 1/128 tolerance admits tempered fifths and fourths, not semitones.
 * Use reduced pitch units to leave headroom for the harmonic products. */
static void excite(int id, int pitch, int force)
{
    if (pitch <= 0 || !force) return;
    int incoming = pitch >> 6;
    for (int i = 0; i < OP1_VOICES; ++i) {
        Control *other = &controls[i];
        Strings *s = &other->strings;
        if (i == id || other->age < 2 || !s->pitch || other->seen != strikes[i] ||
            released[i] == other->seen) continue;
        int match = 0;
        for (int h = 1; h <= 4 && !match; ++h) {
            int target = h * s->pitch;
            for (int n = 1; n <= 4; ++n) {
                int diff = n * incoming - target;
                if (diff < -(target >> 7)) continue;
                if (diff <= (target >> 7)) {
                    int kick = op1_mul16(force, 1650 - 150*h - 200*n);
                    int total = s->drive[h-1] + kick;
                    s->drive[h-1] = total > 1500 ? 1500 : total;
                    s->active = match = 1;
                }
                break;
            }
        }
    }
}

/* A shared string blooms over ~20 ms and fades over ~350 ms. Its own
 * voice still supplies phase, pitch tracking, band limiting and T2. */
static void sympathetic(Strings *s, int *key)
{
    s->active = 0;
    for (int i = 0; i < 4; ++i) {
        int d = s->drive[i], y = s->level[i];
        y += (d-y) >> 4;
        s->drive[i] = d - ((d+255) >> 8);
        s->level[i] = y;
        s->active |= y | d;
        key[i] += y;
    }
}

/* Let the octave speak before the string body, then let each partial
 * settle at its own level. The upper strings beat at different rates
 * derived from the running sub phase, not a global LFO. */
static void strings(int *out, const Key *k, const Key *next, int frac, int age, int touch,
                    const int16_t *sin, uint32_t sub)
{
    const int16_t *a0 = age < 40 ? k->hit : k->body;
    const int16_t *a1 = age < 40 ? next->hit : next->body;
    const int16_t *b0 = age < 40 ? k->body : k->held;
    const int16_t *b1 = age < 40 ? next->body : next->held;
    int t = (age-40)*256;
    if (age < 40) {
        /* Where the octave leads the root, the hammer spectrum gives way
         * to the body in about 15 ms rather than the treble's 45 ms. */
        int octave = blend(a0[1], a1[1], frac);
        int lead = octave - 5300;
        int rate = 1024 + (lead > 0 ? lead >> 1 : 0);
        t = age > 8 ? (age-8)*rate : 0;
        if (t > 32768) t = 32768;
    }
    int hard = op1_mul16(touch, touch);
    for (int i = 0; i < 7; ++i) {
        int level = blend(b0[i], b1[i], frac);
        if (t < 32768) level = blend(blend(a0[i], a1[i], frac), level, t);
        if (i) level = op1_mul16(level, i < 3 ? touch : hard);
        out[i] = level;
    }
    int beat = age * 28;
    out[1] += op1_mul16(out[1], op1_mul16(beat, op1_sin_q(sin, (sub >> 18) + 2048)));
    out[2] += op1_mul16(out[2], op1_mul16(beat, op1_sin_q(sin, (sub >> 17) + 6144)));
}

/* Keep motion in seconds. Follow the Nether melody's A4–E5 beat speeds,
 * returning smoothly to A4 by the next A. Limit cents in the sub-bass:
 * the lowest of the unison voices is three spread units below the root. */
static int motion_pitch(int voice, int pitch)
{
    int center = voice <= PHASE_HZ(330) ? voice : PHASE_HZ(660) - voice;
    return pitch <= 0 ? 0 : pitch < center / 2 ? pitch * 4 : center * 2;
}

/* Round blue's abrupt steps over a fixed fraction of a cycle. The pole
 * (1 - 4*f/Fs)^48 approximates exp(-192*f/Fs), about 30 harmonics. */
static int glitch_slew(int blue, int pitch)
{
    if (!blue || pitch >= (1 << 30)) return 32768;
    int pole = 32768 - (pitch > 0 ? pitch >> 15 : 0);
    for (int i = 0; i < 4; ++i) pole = op1_mul16(pole, pole);
    pole = op1_mul16(pole, op1_mul16(pole, pole));
    if (blue < 16384) pole = op1_mul16(pole, blue * 2);
    return pole > 32448 ? 320 : 32768 - pole;
}

/* A fast exchange of energy between partials (especially around B3) can
 * step at a block boundary even while the overall gain ramps. Extrapolate
 * half a sample from each side and fade out just the mismatch in 16 samples.
 * Use only on smooth, low-frequency strings, before adding felt and hiss. */
static void join_strings(Control *c, int16_t *out)
{
    if (c->seam != INT32_MIN) {
        int jump = c->seam - (3 * out[0] - out[1]);
        if (jump < -16 || jump > 16) {
            for (int n = 0; n < 16; ++n)
                out[n] = op1_sat16(out[n] + ((jump * (16-n)) >> 5));
        }
    }
    c->seam = 3 * out[OP1_BLOCK-1] - out[OP1_BLOCK-2];
}

/* A felt hammer excites the board before the strings reach full level.
 * Fixed body resonances near 147, 209 and 448 Hz plus a short, quiet rustle.
 * Generate at 11.025 kHz and interpolate to the voice rate. Separate random
 * state keeps the Creeper's spark sequence independent of this transient. */
static void soundboard(Control *c, int16_t *out, const int16_t *sin, int gain)
{
    int prev = c->board;
    uint32_t rng = c->felt;
    int tick = (c->age - 1) * (OP1_BLOCK / 8);
    for (int n = 0; n < OP1_BLOCK; n += 8) {
        ++tick;
        rng = rng * 1664525u + 1013904223u;
        int noise = (int)(rng >> 16) - 32768;
        int tap = (op1_sin_q(sin, tick*109) >> 2) + (op1_sin_q(sin, tick*155) >> 1)
                + (op1_sin_q(sin, tick*333) >> 1) + (noise >> 3);
        int next = op1_mul16(tap, gain);
        int y = prev * 8, step = next - prev;
        for (int j = 0; j < 8; ++j) {
            y += step;
            out[n+j] = op1_sat16(out[n+j] + (y >> 3));
        }
        prev = next;
    }
    c->board = prev;
    c->felt = rng;
}

/* Haggstrom, 15–25 s. Carry the C5–B5 strike profiles to every octave.
 * The mallet excites a high bending mode before the pitch blooms.
 * Each row gives levels at 4, 8, 16, 32, 64 and 128 blocks (6–186 ms).
 * The root is a Q15 envelope; other gains are relative to a 14000 root. */
typedef struct { int16_t level, octave, bar; } Strike;
typedef struct {
    int32_t pitch;
    int16_t decay, ratio;
    Strike stages[6];
} Chime;
static const Chime chimes[] = {
    {KEY_HZ(523), 255, 3366, {{14600, 440, 5670}, {21200, 610, 3120}, {26120, 330,  910},
                                   {27400, 220, 1640}, {32270, 210,  435}, {26380,  65,  310}}},
    {KEY_HZ(659), 297, 3369, {{18100, 590, 4930}, {25600, 460, 2690}, {30100, 270, 1310},
                                   {31500, 290, 1060}, {32270, 160,  245}, {27080, 150,  193}}},
    {KEY_HZ(784), 278, 3360, {{14300,1600, 7020}, {26440, 405, 3300}, {31830, 245, 1180},
                                   {32270, 245,  500}, {27900, 350,  385}, {21800, 350,  325}}},
    {KEY_HZ(880), 210, 3348, {{12300,1900, 4950}, {25600, 880, 1380}, {25300,  85,  755},
                                   {29100, 105,  500}, {32270, 105,  220}, {25280,  53,  100}}},
    {KEY_HZ(988), 320, 3371, {{16800,2150, 8160}, {26590,1170, 4500}, {32270, 440, 1680},
                                   {32270, 510,  285}, {29340, 320,  335}, {23000, 160,  185}}}
};

static Strike strike_at(const Chime *c, int age)
{
    if (age >= 128) return c->stages[5];
    if (age < 4) {
        Strike s = c->stages[0];
        s.level = s.level * age >> 2;
        /* Lead the swelling root by a few ms. Limit the pre-gain peak
         * so a hard strike still leaves space for its octave. */
        s.bar += s.bar * (4-age) / 3;
        if (s.bar > 14200) s.bar = 14200;
        return s;
    }
    int i = 0;
    while (age >= (8 << i)) ++i;
    int t = (age - (4 << i)) << (13 - i);
    const Strike *a = &c->stages[i], *b = a + 1;
    /* The slower bars keep blooming after contact, peaking near 90 ms. */
    int rise = i == 3 && b->level > a->level ? op1_mul16(t, t) : t;
    return (Strike){blend(a->level, b->level, rise), blend(a->octave, b->octave, t),
                    blend(a->bar, b->bar, t)};
}

/* Track the strike and decay even with white at zero. Keep the original
 * bar's tuning during pitch bends; changing the phase multiplier halfway
 * through a note would cause discontinuities. */
static Strike chime_at(Control *c, int voice, int active)
{
    if (!active && c->age > 1 && c->age < 128) return (Strike){0};
    int pitch = voice * 2;
    if (pitch < PHASE_HZ(523)) pitch *= 2;
    pitch >>= 12;
    const int count = sizeof chimes / sizeof *chimes;
    int i = 0;
    while (i+1 < count && pitch >= chimes[i+1].pitch) ++i;
    const Chime *a = &chimes[i], *b = i+1 < count ? a+1 : chimes;
    int t = interval(pitch, a->pitch, b->pitch);
    if (c->age == 1) c->ratio = blend(a->ratio, b->ratio, t);
    int ring = c->ring >> 8;
    if (c->age >= 128) c->ring -= (ring * blend(a->decay, b->decay, t) + 255) >> 8;
    if (!active || !ring) return (Strike){0};
    Strike x = strike_at(a, c->age), y = strike_at(b, c->age);
    return (Strike){op1_mul16(blend(x.level, y.level, t), ring),
                    op1_mul16(blend(x.octave, y.octave, t), op1_mul16(ring, ring)),
                    op1_mul16(blend(x.bar, y.bar, t), ring)};
}

/* Fast mallet contact and two slower resonances. The pitched
 * decays keep eight guard bits, with rates in Q16 per 128-sample block. */
static int decay(int value, int rate)
{
    return value - (((value >> 8) * rate + 255) >> 8);
}

/* Keep render within Blackfin's short branch range. */
static __attribute__((noinline)) void resonate(Control *c, int16_t *out, const int16_t *sin, int mix,
                     int vel, int touch, uint32_t sub, int steady, int motion)
{
    /* Scratch shared by sequential voice renders, never touched by note_on.
     * For glides, compute the fractional turns once for all eight modes. */
    static Layer layers[MODES];
    static uint32_t turns[OP1_BLOCK], barsub[OP1_BLOCK];
    /* Q16: bar, 2.773, 3.32, fixed body, 2, 4.0625, 4.0625, 1. */
    static const uint32_t ratios[MODES] = {0, 181731, 217580, 0, 131072, 266240, 266240, 65536};
    static const int16_t offsets[MODES] = {0, 0, 0, 0, 131, 0, 1536, 315};
    Resonator *s = &c->res;
    int pitch = OP1_PITCH_INC[0];
    int age = c->age;
    if (!(s->tail >> 8) && !s->active) return;

    /* (1-exp(-t/1.4ms))*exp(-t/14ms): tabulate just the leading edge. */
    static const int16_t contact[] = {0,19064,23282,22938,21303,19404,17557,15849};
    s->tap = age < 8 ? contact[age] : s->tap - ((s->tap * 6453 + 65535) >> 16);
    s->rise += ((32767 - s->rise) * 2589 + 65535) >> 16; /* 36 ms */
    /* Keep both the shimmer's decay and its beat period in real time.
     * Set spacing only once: changing a phase multiplier mid-note clicks. */
    int freq = motion >> 12;
    if (age == 1) {
        int base = pitch >> 12;
        s->spacing = base > 0 ? (freq * 32768) / base : 32768;
    }
    s->bloom = decay(s->bloom, 247 + op1_mul16(freq, 891)); /* 2.6 + .0034 f */
    s->tail = decay(s->tail, 162 + op1_mul16(freq, 734));   /* 1.7 + .0028 f */
    uint64_t start = s->cycles;
    int audible = mix || s->active;
    if (steady >= 0) {
        s->cycles += (uint64_t)(uint32_t)pitch * OP1_BLOCK;
    } else if (audible) {
        uint64_t pos = start;
        uint32_t ph = sub;
        for (int n = 0; n < OP1_BLOCK; ++n) {
            uint32_t step = OP1_PITCH_INC[n];
            pos += step;
            ph += step >> SC_SUB_SHIFT;
            turns[n] = (uint32_t)(pos >> 16);
            barsub[n] = ph;
        }
        s->cycles = pos;
    } else {
        for (int n = 0; n < OP1_BLOCK; ++n) s->cycles += (uint32_t)OP1_PITCH_INC[n];
    }
    if (!audible) {
        if (s->tap) s->rng = s->rng * 0x8969e201u + 0x7b1ed280u;
        return;
    }
    int level = op1_mul16(mix, vel);
    int tap = op1_mul16(op1_mul16(level, 9830 + op1_mul16(22938, touch)), s->tap);
    /* A harder mallet adds bite. Moving the contact point trades the two
     * woody modes against each other without changing the bar's pitch. */
    int pos = c->contact.position;
    tap += op1_mul16(tap, c->contact.hardness * 384);
    int bloom = op1_mul16(op1_mul16(level, touch), op1_mul16(32767-c->mallet, s->bloom >> 8));
    int tail = op1_mul16(level, op1_mul16(s->rise, s->tail >> 8));
    s->active = tap | bloom | tail;
    /* As the bending mode reaches 20 kHz hand its attack to the wood
     * modes, then the fixed body. Carry shimmer into the audible octave. */
    int lost_bar = 32768 - bandlimit(32768, pitch, 147000000, 10);
    int lost_glass = 32768 - bandlimit(32768, pitch, 239000000, 11);
    int lost_wood = 32768 - bandlimit(32768, pitch, 351000000, 11);
    int target[MODES] = {
        op1_mul16(op1_mul16(tap, 4508), 32768-lost_bar),
        bandlimit(op1_mul16(tap, 3780 + pos*45 + (lost_bar >> 4)), pitch, 351000000, 11),
        bandlimit(op1_mul16(tap, 2142 - pos*30 + (lost_bar >> 4)), pitch, 293000000, 11),
        op1_mul16(tap, 1540 + (lost_bar >> 5) + (lost_wood >> 4)),
        bandlimit(op1_mul16(bloom, 3570 + (lost_glass >> 5)), pitch, 486000000, 12),
        bandlimit(op1_mul16(bloom, 2688), pitch, 239000000, 11),
        bandlimit(op1_mul16(bloom, 1176), pitch, 238000000, 11),
        op1_mul16(tail, 1610 + (lost_wood >> 5))
    };
    int count = 0;
    for (int i = 0; i < MODES; ++i) {
        int prev = s->gain[i];
        if (!(prev | target[i])) continue;
        Layer *l = &layers[count++];
        l->gain = prev * OP1_BLOCK;
        l->delta = target[i] - prev;
        s->gain[i] = target[i];
        l->glide = NULL;
        if (i == TAP_BODY) {
            l->step = 75234971u; /* 1545 Hz */
            l->phase = (age-1) * OP1_BLOCK * l->step;
        } else {
            uint32_t ratio = ratios[i] + op1_mul16(offsets[i], s->spacing);
            if (steady < 0) {
                l->glide = i == TAP_BAR ? barsub : turns;
                l->step = i == TAP_BAR ? (uint32_t)c->ratio : ratio;
            } else if (i == TAP_BAR) {
                l->phase = sub * c->ratio;
                l->step = (uint32_t)steady * c->ratio;
            } else {
                l->phase = (uint32_t)((start * ratio) >> 16);
                l->step = (uint32_t)(((uint64_t)(uint32_t)pitch * ratio + 32768) >> 16);
            }
        }
    }
    if (count) sc_layers(layers, out, sin, count);

    /* Keep the short contact noise independent from Creeper's sparks. */
    int noise = op1_mul16(tap, 434);
    if (noise || s->noise) {
        int gain = s->noise * OP1_BLOCK, delta = noise - s->noise;
#ifdef SC_NATIVE
        s->rng = sc_contact(s->rng, out, gain, delta);
#else
        uint32_t rng = s->rng;
        for (int n = 0; n < OP1_BLOCK; ++n) {
            rng = rng * 1664525u + 1013904223u;
            gain += delta;
            out[n] = op1_sat16(out[n] + op1_mul16((int)(rng >> 16)-32768, gain >> 7));
        }
        s->rng = rng;
#endif
        s->noise = noise;
    } else if (s->tap) s->rng = s->rng * 0x8969e201u + 0x7b1ed280u;
}

static void render(void *self, int16_t *out, const int16_t *params)
{
    Voice *v = self;
    int id = op1_voice_index(self);
    Control *c = &controls[id];
    uint32_t strike = strikes[id];
    int fresh = c->seen != strike;
    if (fresh) {
        c->seen = strike;
        v->phase = v->twin = v->sub = 0;
        v->rng = 0x34ce21u + 0x9e3779b9u * (id + strike * 7u);
        v->air = v->bass = v->edge = 0;
        c->breath = 1393 * id;
        c->drift = 0;
        c->ring = 32767 * 256;
        c->bar = 0;
        c->mallet = c->hammer = 32767;
        c->age = c->board = 0;
        c->seam = INT32_MIN;
        uint32_t take = (strike + id * 5u) % SC_CONTACTS;
        c->contact = contacts[take];
        c->string_phase = 0;
        c->strings.active = 0;
        for (int i = 0; i < 4; ++i) c->strings.drive[i] = c->strings.level[i] = 0;
        c->felt = 0x5f730abdu ^ (uint32_t)OP1_PITCH_INC[0] ^ (take * 0x9e3779b9u);
        c->res.cycles = 0;
        c->res.rng = 0x5462864du + take * 127u;
        c->res.bloom = c->res.tail = 32767 * 256;
        c->res.tap = c->res.rise = c->res.noise = c->res.active = 0;
        for (int i = 0; i < MODES; ++i) c->res.gain[i] = 0;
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
    int chime_mix = white - (overlap >> 1);
    int synth = red - (overlap - (overlap >> 1));

    int pitch = OP1_PITCH_INC[0];
    c->strings.pitch = piano && pitch > 0 ? pitch >> 6 : 0;
    if (fresh && piano) excite(id, pitch, op1_mul16(piano, vel));
    int voice = voice_pitch(pitch);
    int spread = motion_pitch(voice, pitch);
    uint32_t drift_step = (spread >> SC_SUB_SHIFT) - ((uint32_t)pitch >> SC_SUB_SHIFT);
    /* Separate the fast mallet contact (~11 ms) from the string and
     * unison bloom (~51 ms). */
    c->mallet -= (c->mallet + 7) >> 3;
    c->hammer -= (c->hammer * 29 + 1023) >> 10;
    int mallet = c->mallet, hammer = c->hammer;
    if (c->age < SETTLED) ++c->age;
    int frac = 0, impact = 0;
    const Key *k = NULL, *next = NULL;
    if (piano || c->attack < 32767) {
        k = key_at(voice, &next, &frac);
        if (c->attack < 32767) {
            int rise = blend(k->rise, next->rise, frac);
            rise += op1_mul16(rise, c->contact.hardness * 224);
            c->attack += op1_mul16(rise, 22528 + op1_mul16(vel, 10240));
            if (c->attack > 32767) c->attack = 32767;
        }
        if (piano && c->age < 100) {
            int force = op1_mul16(op1_mul16(vel, touch), piano);
            int tap = (mallet * 3 + hammer) >> 2;
            impact = op1_mul16(op1_mul16(force, tap), blend(k->impact, next->impact, frac));
            impact += op1_mul16(impact, c->contact.position * 420);
        }
        int bloom = blend(k->bloom, next->bloom, frac);
        piano = op1_mul16(op1_mul16(piano, c->attack), 32767 - op1_mul16(bloom, hammer));
    }
    Strike hit = chime_at(c, voice, chime_mix);
    int chime = op1_mul16(chime_mix, hit.level);
    synth = op1_mul16(synth, 32767 - ((mallet + hammer) >> 1));
    int strength = piano + chime + synth;
    int level = op1_mul16(strength, vel);
    int gain = c->gain * OP1_BLOCK, delta = level - c->gain;
    c->gain = level;

    /* Mix coefficients once per block, then share the oscillators and one
     * gain ramp. A fading strike leaves the sustained sound behind. */
    int w = share(chime, strength), r = share(synth, strength);
    int p = piano ? 32767 - w - r : 0;
    int key[7] = {0};
    if (p) {
        strings(key, k, next, frac, c->age, touch, sin, v->sub + c->drift + c->string_phase);
        int bite = op1_mul16(hammer, c->contact.hardness * 320);
        key[1] += op1_mul16(key[1], bite);
        key[2] += op1_mul16(key[2], bite + op1_mul16(hammer, c->contact.position * 224));
        key[3] += op1_mul16(key[3], bite * 2);
    }
    /* Vary only the spacing of the piano's beating partial pairs (up to
     * +/-9.4%). Advance even when muted. The root and Nether stay in tune. */
    c->string_phase += (spread >> SC_SUB_SHIFT) * c->contact.position;
    if (c->strings.active) sympathetic(&c->strings, key);
    int twin_gain = op1_mul16(p, key[0] >> 4);
    int root = op1_mul16(p, key[0]) - twin_gain;
    int second = op1_mul16(p, key[1]);
    int third = op1_mul16(p, key[2]);
    int fourth = op1_mul16(p, key[3]);
    int fifth = op1_mul16(p, key[4]);
    int sixth = op1_mul16(p, key[5]);
    int seventh = op1_mul16(p, key[6]);
    /* Skip the extra oscillator pass when both strings fall below -60 dBFS. */
    if ((sixth | seventh) < 32) sixth = seventh = 0;

    /* Hard hits brighten the contact more than the ringing body. */
    int strike_gain = op1_mul16(w, touch);
    root += op1_mul16(w, 14000);
    second += op1_mul16(strike_gain, hit.octave);
    int bar = op1_mul16(op1_mul16(strike_gain, touch), hit.bar);
    bar += op1_mul16(bar, op1_mul16(hammer, c->contact.hardness * 352));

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

    /* Above ~7 kHz the octave pair starts leaving the output band. Put
     * some of Nether's movement back into its unison at the same rate. */
    int lost_octave = 32768 - bandlimit(32768, pitch, 486000000, 12);
    int high_synth = op1_mul16(r, lost_octave);
    root += op1_mul16(high_synth, 2100);
    twin_gain += op1_mul16(high_synth, 850);
    low_root += op1_mul16(high_synth, 950);

    second = bandlimit(second, pitch, 486000000, 12);
    third = bandlimit(third, pitch, 324000000, 11);
    fourth = bandlimit(fourth, pitch, 242000000, 11);
    fifth = bandlimit(fifth, pitch, 193000000, 10);
    sixth = bandlimit(sixth, pitch, 161000000, 10);
    seventh = bandlimit(seventh, pitch, 137000000, 10);
    bar = bandlimit(bar, pitch, 147000000, 10);
    int grit = blue > 16384 ? (blue - 16384) * 2 : 0;
    int warp = op1_mul16(blue, 680 + (blue >> 4)) + (grit >> 5);
    /* Deep phase steps put most energy at 5x. Ease them back before
     * that peak crosses Nyquist. The 4-bit quantizer keeps full depth. */
    int top = 32768 - bandlimit(32768, pitch, 203000000, 11);
    warp -= op1_mul16(warp, op1_mul16(top, 15700));
    int crush = op1_mul16(grit, grit);
    int slew = glitch_slew(blue, pitch);
    /* A little extra air every few blocks. Filter the same noise at two
     * rates and subtract to isolate the fuse from the body of the note. */
    c->spark -= c->spark >> 3;
    if ((v->rng >> 26) == 0) c->spark = 3000;
    int hiss = op1_mul16(green, 500 + (green >> 3) + c->spark);
    uint32_t start_sub = v->sub;
    int steady = -1;
    if (!gain && !level) {
        /* Fully decayed bar: advance phases, but skip synthesis. */
        v->edge = 0;
        uint32_t ph = v->phase, twin = v->twin, sub = v->sub;
        for (int n = 0; n < OP1_BLOCK; ++n) {
            uint32_t step = OP1_PITCH_INC[n];
            ph += step;
            twin += step + (step >> SC_SUB_SHIFT) + drift_step;
            sub += step >> SC_SUB_SHIFT;
            out[n] = 0;
        }
        v->phase = ph; v->twin = twin; v->sub = sub;
    } else {
#ifdef SC_NATIVE
        const Tone tone = {sin, OP1_PITCH_INC, bend_table(warp, grit),
                           second, third, twin_gain, fourth, fifth,
                           gain, delta, crush, root, sixth, seventh, low_root, low_octave,
                           c->bar * OP1_BLOCK, bar - c->bar,
                           c->ratio, c->drift, drift_step, slew};
        steady = sc_tone(v, out, &tone);
#else
        steady = (uint32_t)pitch >> SC_SUB_SHIFT;
        for (int n = 1; n < OP1_BLOCK; ++n)
            if (OP1_PITCH_INC[n] != pitch) { steady = -1; break; }
        if (!warp) carrier(v, out, sin, root, second, third, 0, 0);
        else if (!grit) carrier(v, out, sin, root, second, third, warp, 0);
        else carrier(v, out, sin, root, second, third, warp, grit);
        pair(v->sub, out, sin, SC_SIXTH, SC_SEVENTH, sixth, seventh, 0, 0);
        pair(v->sub, out, sin, SC_LOW_ROOT, SC_LOW_OCTAVE, low_root, low_octave, c->drift, drift_step);
        uint32_t sub = v->sub;
        if (fifth) partials(v, out, sin, twin_gain, fourth, fifth, drift_step);
        else if (fourth) partials(v, out, sin, twin_gain, fourth, 0, drift_step);
        else partials(v, out, sin, twin_gain, 0, 0, drift_step);
        bar_mode(sub, out, sin, c->ratio, c->bar * OP1_BLOCK, bar - c->bar);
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
        if (slew == 32768) v->edge = out[OP1_BLOCK-1] * 32768;
        else for (int n = 0; n < OP1_BLOCK; ++n) {
            v->edge += (out[n] - (v->edge >> 15)) * slew;
            out[n] = v->edge >> 15;
        }
#endif
    }
    c->drift += OP1_BLOCK * drift_step;
    c->bar = bar;
    if (p && !warp && pitch < 37000000) join_strings(c, out);
    else c->seam = INT32_MIN;
    if (impact || c->board) soundboard(c, out, sin, impact);
    fuse(v, out, gain, delta, hiss);
    resonate(c, out, sin, chime_mix, vel, touch, start_sub, steady, spread);
    int peak = 0;
    for (int n = 0; n < OP1_BLOCK; n += 8) {
        int audible = op1_mul16(out[n] < 0 ? -out[n] : out[n], OP1_VOICE_ENV[n]);
        if (audible > peak) peak = audible;
    }
    sc_meter[id] = ((sc_meter[id] + 0x01000000u) & 0xff000000u) | ((strike & 255u) << 16) | peak;
}

const op1_engine_t ENGINE_sinecraft = { start, render, stop, {0, 0, 0, 0} };
