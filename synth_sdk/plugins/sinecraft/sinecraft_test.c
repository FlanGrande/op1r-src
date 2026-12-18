/* Copyright (C) 2026 Flan. GPL-3.0-or-later with the OP-1 firmware permission. */
#include "harness/plugin_test.h"
#include "sinecraft.h"

enum { MAX = 32767 };
static const int16_t zero[8] = {0}, ice[8] = {0, 0, MAX}, fuse[8] = {0, MAX},
    glitch[8] = {MAX}, wall[8] = {MAX, 0, 0, MAX}, all[8] = {MAX, MAX, MAX, MAX};

static void note(int slot, int midi, int vel, const int16_t *k)
{
    host_voice_vel[slot] = vel << 8;
    for (int n = 0; n < OP1_BLOCK; ++n) host_pitch_inc[n] = pt_inc(midi, OP1_VOICE_RATE);
    ENGINE_sinecraft.note_on(OP1_VOICE(slot), k);
}

/* Compare energy and slope of equal-length windows. Measuring slope gives
 * more weight to harmonics and noise than to the fundamental. */
typedef struct { double rms, edge; } Sound;
static Sound play(int slot, const int16_t *k, int blocks)
{
    int16_t samples[OP1_BLOCK];
    double power = 0, hf = 0;
    for (int b = 0; b < blocks; ++b) {
        ENGINE_sinecraft.render(OP1_VOICE(slot), samples, k);
        for (int n = 1; n < OP1_BLOCK; ++n) {
            double x = samples[n], dx = x - samples[n - 1];
            power += x * x;
            hf += dx * dx;
        }
    }
    double count = blocks * (OP1_BLOCK - 1);
    return (Sound){sqrt(power / count), sqrt(hf / count)};
}

static Sound hit(const int16_t *k, int velocity)
{
    note(0, 72, velocity, k);
    play(0, k, 32);
    return play(0, k, 60);
}

/* Hold every oscillator at its zero crossing to measure only the fuse.
 * Compare normalized high-frequency energy across the red sweep, allowing
 * for different random sparks in each window. */
static void fuse_check(void)
{
    int16_t k[8] = {0, MAX};
    note(0, 72, 127, k);
    memset(host_pitch_inc, 0, sizeof host_pitch_inc);
    /* Let the felt transient decay, then average a full breathing cycle. */
    play(0, k, 2400);
    Sound ref = play(0, k, 4096);
    CHECK(ref.rms > 300, "no isolated fuse");
    for (int step = 1; step <= 4; ++step) {
        k[3] = MAX * step / 4;
        play(0, k, 80);
        Sound s = play(0, k, 4096);
        CHECK(fabs(s.rms / ref.rms - 1) < .05 && fabs(s.edge / s.rms - ref.edge / ref.rms) < .03,
              "Nether %d%%: fuse level %.1f vs %.1f, brightness %.3f vs %.3f",
              step * 25, s.rms, ref.rms, s.edge / s.rms, ref.edge / ref.rms);
    }
}

static void sound_checks(void)
{
    Sound pad = hit(zero, 127);
    CHECK(pad.rms > 4000 && pad.rms < 14000, "unexpected pad level");
    play(0, zero, 3400);
    CHECK(play(0, zero, 60).rms > pad.rms * 0.36, "pad lost its sustain");
    play(0, ice, 120);
    CHECK(play(0, ice, 60).rms < 20, "white retriggered old note");
    Sound soft = hit(zero, 40);
    CHECK(soft.rms < pad.rms * 0.5 && soft.edge / soft.rms < pad.edge / pad.rms, "velocity gain or touch missing");
    Sound bell = hit(ice, 127);
    CHECK(bell.edge / bell.rms > 2 * pad.edge / pad.rms, "chime missing bright upper modes");
    play(0, ice, 285);
    double drop = 20 * log10(play(0, ice, 60).rms / bell.rms);
    CHECK(drop < -8 && drop > -12, "C5 decay: %.2f dB per half second", drop);
    Sound crunch = hit(glitch, 127);
    CHECK(crunch.edge / crunch.rms > 5 * pad.edge / pad.rms, "blue missing digital crunch");
    CHECK(hit(fuse, 127).edge > pad.edge * 2, "no hiss");
    Sound dark = hit(wall, 127);
    CHECK(dark.rms > 1000 && dark.edge < pad.edge * 1.5, "Nether should preserve body, soften harmonics");
    fuse_check();
    hit(all, 127);
    play(0, all, 3300);
    CHECK(play(0, all, 60).rms < 2, "hiss outlived chime");
    for (int m = 0; m < 16; m++) {
        int16_t k[8] = {0};
        for (int i = 0; i < 4; i++) k[i] = m & (1 << i) ? MAX : 0;
        for (int n = 0; n <= 127; n += 127) {
            int peak = pt_synth_note(&ENGINE_sinecraft, n, 127, k, 100);
            CHECK(peak > 50 && peak < MAX, "silent or clipped at %d, mask %d", n, m);
        }
    }
}

/* Replay one uninterrupted voice through the silent tail, then reopen it
 * during a glide. Include green after long intervals of muted noise. A stale
 * phase, noise seed or filter history changes the first samples on return. */
static void transition_check(void)
{
    static const struct { int blocks; int16_t k[8]; } steps[] = {
        {96, {0}}, {180, {14000, 0, 12000, MAX}}, {180, {MAX, MAX, MAX, 0}},
        {4000, {0, 0, MAX, MAX}}, {120, {0, MAX, 0, 0}}, {240, {MAX, 0, 24000, MAX}}
    };
    uint32_t hash = 2166136261u;
    int16_t out[OP1_BLOCK];
    note(5, 72, 116, steps[0].k);
    for (unsigned i = 0; i < sizeof steps / sizeof *steps; ++i) {
        for (int b = 0; b < steps[i].blocks; ++b) {
            for (int n = 0; n < OP1_BLOCK; ++n) host_pitch_inc[n] += 17;
            ENGINE_sinecraft.render(OP1_VOICE(5), out, steps[i].k);
            for (int n = 0; n < OP1_BLOCK; ++n) hash = (hash ^ (uint16_t)out[n]) * 16777619u;
        }
    }
    CHECK(hash == 0xfad9b271u, "transition audio differs from 4fa90e6: %08x", hash);
}

static void frame(const int16_t *k, const char *label, int preview)
{
    memcpy(host_knobs[0], k, 4 * sizeof *k);
    SCREEN_sinecraft.update(0, 32);
    CHECK(pt_nlines && pt_nlines < PT_LINES && pt_lines_on_screen(), "invalid frame: %s", label);
    if (preview) pt_frame(label);
}

static void screen_checks(int preview)
{
    const int16_t halfway[8] = {12000, 14000, 17000, 15500};
    const int16_t dusk[8] = {0, 0, 0, 8000}, nether[8] = {0, 0, 0, MAX};
    SCREEN_sinecraft.init(0);
    frame(zero, "Overworld / clean pad", preview);
    int calm = pt_nlines;
    frame(fuse, "Creeper / fuse", preview);
    CHECK(pt_nlines > calm, "Creeper missing");
    frame(ice, "Skeleton / celesta", preview);
    CHECK(pt_nlines > calm, "Skeleton missing");
    frame(glitch, "Herobrine / phase", preview);
    frame(dusk, "Cavern / first quarter", preview);
    frame(halfway, "Crossing / mid sweep", preview);
    frame(nether, "Nether / fortress", preview);
    for (int i = 0; i < OP1_VOICES; i++) {
        note(i, 52 + i * 3, 115, all);
        play(i, all, 19);
    }
    frame(all, "Nether / six voices", preview);
    int lit = pt_nlines;
    frame(all, "silence", 0);
    CHECK(pt_nlines < lit, "motes still moving after audio stopped");
    size_t size = pt_nlines * sizeof *pt_lines;
    void *still = malloc(size);
    memcpy(still, pt_lines, size);
    for (int n = 0; n < 24; ++n) frame(all, "silent", 0);
    CHECK(size == pt_nlines * sizeof *pt_lines && !memcmp(still, pt_lines, size), "scene drifts in silence");
    free(still);
    for (int n = 0; n < 256; ++n) {
        int16_t sweep[4] = {n * 128, n * 128, n * 128, n * 128};
        play(0, sweep, 18);
        frame(sweep, "knob sweep", 0);
    }
}

int main(int argc, char **argv)
{
    pt_init();
    sound_checks();
    transition_check();
    screen_checks(argc > 1 && !strcmp(argv[1], "render"));
    return pt_done();
}
