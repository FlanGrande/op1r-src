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

    uint32_t ph = v->phase, twin = v->twin, bar = v->bar, rng = v->rng;
    int air = v->air, bass = v->bass, a = v->pole1, b = v->pole2;
    int peak = 0;
    for (int n = 0; n < OP1_BLOCK; n++) {
        uint32_t step = OP1_PITCH_INC[n];
        ph += step;
        twin += step + (step >> 11);
        bar += 4u * step + (step >> 4);
        int p = ph >> 19;
        int h2 = op1_sin_q(sin, p * 2);
        /* Blue pushes the modulator from 17 steps toward five. */
        int stair = ((h2 + 2048) >> 12) * 4096;
        int coarse = ((h2 + 8192) >> 14) * 16384;
        stair += op1_mul16(coarse - stair, grit);
        int y = op1_mul16(root, op1_sin_q(sin, p + op1_mul16(warp, stair)))
              + op1_mul16(twin_gain, op1_sin_q(sin, twin >> 19))
              + op1_mul16(second, h2) + op1_mul16(third, op1_sin_q(sin, p * 3))
              + op1_mul16(bell, op1_sin_q(sin, bar >> 19));
        if (octave) y += op1_mul16(octave, op1_sin_q(sin, bar >> 18));
        /* Blend in 4-bit amplitude steps before gain so quiet notes and
         * the end of the chime keep their dynamics. */
        int crushed = ((y + 2048) >> 12) * 4096;
        y += op1_mul16(crushed - y, crush);
        gain += delta;
        y = op1_mul16(y, gain >> 7);
        /* Keep fractional residue in both poles so even the darkest tail
         * can settle to digital silence. */
        a += (y - (a >> 15)) * cutoff;
        b += ((a >> 15) - (b >> 15)) * cutoff;
        /* The fuse shares the strike, velocity and chime decay, but the
         * Nether poles only see the pitched signal. */
        int sample = b >> 15;
        rng = rng * 1664525u + 1013904223u;
        if (hiss) {
            int noise = (int)(rng >> 16) - 32768;
            air += (noise - air) >> 1;
            bass += (noise - bass) >> 3;
            sample += op1_mul16(op1_mul16(air - bass, hiss), gain >> 7);
        }
        out[n] = op1_sat16(sample);
        if (!(n & 7)) {
            int audible = op1_mul16(out[n] < 0 ? -out[n] : out[n], OP1_VOICE_ENV[n]);
            if (audible > peak) peak = audible;
        }
    }
    v->phase = ph; v->twin = twin; v->bar = bar; v->rng = rng;
    v->air = air; v->bass = bass; v->pole1 = a; v->pole2 = b;
    sc_meter[id] = ((sc_meter[id] + 0x01000000u) & 0xff000000u) | ((strike & 255u) << 16) | peak;
}

const op1_engine_t ENGINE_sinecraft = { start, render, 0, {0, 0, 0, 0} };
