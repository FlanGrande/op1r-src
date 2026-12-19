/* Copyright (C) 2026 Flan. GPL-3.0-or-later with the OP-1 firmware permission.
 * Standalone GNU Blackfin simulator test, not part of the plugin. Link the
 * same DSP twice (native and SC_C_REF); see README.md for the build steps. */
#include "../sinecraft.h"

extern const op1_engine_t ref_engine;
extern volatile uint32_t ref_meter[OP1_VOICES];
static int16_t table[8192];
const int16_t *op1_sine_q = table;
static uint32_t saved[2][OP1_VOICES][OP1_VOICE_SIZE/4];
static int16_t samples[2][OP1_BLOCK+4];
static uint32_t seed = 0x170c4ab9;

/* Use the simulator's OUTC and HLT pseudo-instructions. No target libc. */
__asm__(".text\n.global __start\n__start:\n"
        "SP.H = 0x300; SP.L = 0; FP = SP; SP += -16; CALL _check; HLT;\n");

static void print(const char *s)
{
    while (*s) __asm__ volatile ("OUTC %0;" :: "d"((int)*s++));
}

static void number(unsigned n)
{
    if (n >= 10) number(n/10);
    __asm__ volatile ("OUTC %0;" :: "d"('0' + n%10));
}

static uint32_t random_word(void)
{
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return seed;
}

static uint32_t cycles(void)
{
    uint32_t c;
    __asm__ volatile ("%0 = CYCLES;" : "=d"(c) :: "memory");
    return c;
}

static void fail(const char *what, int block, int voice, int index)
{
    print(what); print(" block "); number(block); print(" voice "); number(voice);
    print(" index "); number(index); print("\n");
    __asm__ volatile ("ABORT;");
}

static void compare(int b, int v, const int16_t *k, int velocity, unsigned times[2])
{
    static const op1_engine_t *const engines[] = {&ref_engine, &ENGINE_sinecraft};
    uint32_t *voice = OP1_VOICE(v);
    int offset = 1 + (b & 1); /* exercise both halfword alignments */
    if (velocity) ((int16_t *)OP1_VOICE_VEL)[v] = velocity << 8;
    for (int pass = 0; pass < 2; ++pass) {
        const op1_engine_t *engine = engines[pass];
        int16_t *out = samples[pass] + offset;
        for (int i = 0; i < OP1_BLOCK; ++i) out[i] = pass ? 1234 : -1234;
        out[-1] = 10101; out[OP1_BLOCK] = -2323;
        voice[0] = 0xdeadbeef;
        for (unsigned i = 1; i < OP1_VOICE_SIZE/4; ++i) voice[i] = saved[pass][v][i];
        if (velocity) engine->note_on(voice, k);
        uint32_t begin = cycles();
        engine->render(voice, out, k);
        times[pass] += cycles() - begin;
        if (voice[0] != 0xdeadbeef || out[-1] != 10101 || out[OP1_BLOCK] != -2323)
            fail("guard", b, v, pass);
        for (unsigned i = 1; i < OP1_VOICE_SIZE/4; ++i) saved[pass][v][i] = voice[i];
    }
    for (int n = offset; n < OP1_BLOCK + offset; ++n)
        if (samples[0][n] != samples[1][n]) {
            print("C / native (offset binary) "); number(samples[0][n]+32768);
            print(" / "); number(samples[1][n]+32768); print("\n");
            fail("audio", b, v, n-offset);
        }
    for (unsigned i = 1; i < OP1_VOICE_SIZE/4; ++i)
        if (saved[0][v][i] != saved[1][v][i]) fail("voice", b, v, i);
    if (ref_meter[v] != sc_meter[v]) fail("meter", b, v, 0);
}

void check(void)
{
    __asm__ volatile ("R0 = SYSCFG; BITSET(R0, 1); SYSCFG = R0; CSYNC;" ::: "R0");
    /* Rotate a Q30 phasor to supply the same table to both engines. */
    int64_t x = 1LL<<30, y = 0;
    for (int i = 0; i < 8192; ++i) {
        table[i] = (y*32767 + (1<<29)) >> 30;
        int64_t next = (x*1073741508 - y*823550 + (1<<29)) >> 30;
        y = (x*823550 + y*1073741508 + (1<<29)) >> 30;
        x = next;
    }
    int32_t *inc = (int32_t *)OP1_PITCH_INC;
    int16_t *env = (int16_t *)OP1_VOICE_ENV;
    static const int16_t presets[][8] = {
        {0}, {0,0,32767}, {0,32767}, {32767}, {0,0,0,32767},
        {32767,32767,32767,32767}, {32767,32767,16000,24000}
    };
    static const int pitch[] = {6384000,9544000,12740000,16052000,19089000,25490000};
    print("Six voices, mean render cycles/block (C / native): early, ringing\n");
    for (unsigned p = 0; p < sizeof presets / sizeof *presets; p++) {
        unsigned times[2] = {0};
        number(p); print(": ");
        /* Include the sustained and ringing paths after the attack. */
        for (int b = 0; b < 240; ++b) {
            if (b == 20 || b == 200) times[0] = times[1] = 0;
            for (int v = 0; v < OP1_VOICES; ++v) {
                for (int i = 0; i < OP1_BLOCK; ++i) { inc[i] = pitch[v]; env[i] = 24000; }
                compare(b, v, presets[p], b ? 0 : 127, times);
            }
            if (b == 59 || b == 239) {
                number(times[0]/40); print(" / "); number(times[1]/40);
                print(b == 59 ? ", " : "\n");
            }
        }
    }
    unsigned ignored[2] = {0};
    /* Overlapping C4, C5, G4 and F4. Damp the voices, then reuse the
     * slots while their resonances are still active. */
    static const int chord[] = {12740000,25480000,19089000,17006000};
    for (int b = 0; b < 240; ++b) {
        for (int v = 0; v < 4; ++v) {
            if (b < v*24) continue;
            if (b == 86 + v*7) {
                ref_engine.note_off(OP1_VOICE(v));
                ENGINE_sinecraft.note_off(OP1_VOICE(v));
            }
            for (int i = 0; i < OP1_BLOCK; ++i) inc[i] = chord[v];
            compare(b, v, presets[0], b == v*24 || b == 128 + v*12 ? 118 : 0, ignored);
        }
    }
    /* Alternate held notes, arbitrary glide and a single changed pitch
     * anywhere in a block. Vary the bend lookup independently per voice. */
    int16_t knobs[8] = {0};
    for (int b = 0; b < 768; ++b) {
        for (int v = 0; v < OP1_VOICES; ++v) {
            for (int i = 0; i < 4; ++i) knobs[i] = (b < 64 ? ((b >> i) & 1)*32767 : random_word() & 32767);
            int base = 1 + (random_word() >> 3);
            for (int i = 0; i < OP1_BLOCK; ++i) {
                inc[i] = (b%3 == 0) ? 1 + (random_word() >> 3) : base;
                env[i] = random_word() & 32767;
            }
            if (b%3 == 1) inc[(b/3)%OP1_BLOCK]++;
            compare(b, v, knobs, b < 64 || b%53 == 0 ? 1 + random_word()%127 : 0, ignored);
        }
    }
    /* Fully decayed bar, then reopen the same voice on a moving pitch. */
    for (int b = 0; b < 4320; ++b) {
        for (int i = 0; i < OP1_BLOCK; ++i) inc[i] = 25490000 + b*128+i;
        compare(b, 0, presets[b < 4200 ? 1 : 0], b ? 0 : 127, ignored);
    }
    print("OK: audio, voice state, meter and guards\n");
}
