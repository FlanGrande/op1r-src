/* Copyright (C) 2026 Flan. GPL-3.0-or-later with the OP-1 firmware permission. */
#include "harness/plugin_test.h"
#include "sinecraft.h"

enum { MAX = 32767 };
static const int16_t zero[8] = {0}, chime[8] = {0, 0, MAX}, fuse[8] = {0, MAX},
    glitch[8] = {MAX}, nether[8] = {0, 0, 0, MAX}, all[8] = {MAX, MAX, MAX, MAX};

static void set_pitch(int midi)
{
    int32_t inc = pt_inc(midi, OP1_VOICE_RATE);
    for (int n = 0; n < OP1_BLOCK; ++n) host_pitch_inc[n] = inc;
}

static void note(int slot, int midi, int vel, const int16_t *k)
{
    host_voice_vel[slot] = vel << 8;
    set_pitch(midi);
    ENGINE_sinecraft.note_on(OP1_VOICE(slot), k);
}

/* For octave and crossfade comparisons advance a whole strike cycle.
 * Only the last note_on before a render becomes audible. */
static void matched_note(int midi, int vel, const int16_t *k)
{
    note(0, midi, vel, k);
    for (int i = 1; i < SC_CONTACTS; ++i) ENGINE_sinecraft.note_on(OP1_VOICE(0), k);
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

/* Capture the attack, body and late tail with the same contact on each pass. */
enum { WINDOW = 16 * OP1_BLOCK, TAIL_BLOCK = 220 };
typedef struct { int16_t onset[WINDOW], body[WINDOW], tail[WINDOW]; } Note;

static void capture(Note *take, int midi, const int16_t *k, int velocity)
{
    matched_note(midi, velocity, k);
    int16_t *windows[] = {take->onset, take->body, take->tail};
    const int skip[] = {0, 64, TAIL_BLOCK - 96};
    for (int i = 0; i < 3; i++) {
        if (skip[i]) play(0, k, skip[i]);
        for (int n = 0; n < WINDOW; n += OP1_BLOCK)
            ENGINE_sinecraft.render(OP1_VOICE(0), windows[i] + n, k);
    }
}

/* Hann-windowed projection at a particular multiple of the played pitch. */
static double partial(const int16_t *x, int midi, double ratio)
{
    double step = 2 * M_PI * pt_inc(midi, OP1_VOICE_RATE) / 4294967296.0 * ratio;
    double re = 0, im = 0;
    for (int n = 0; n < WINDOW; n++) {
        double y = x[n] * (1 - cos(2 * M_PI * n / WINDOW));
        re += y * cos(step * n);
        im += y * sin(step * n);
    }
    return 2 * hypot(re, im) / WINDOW;
}

static double mode(const int16_t *x, double ratio) { return partial(x, 72, ratio); }

/* Compare the same keys in different octaves. Start at C3, where this
 * window contains at least three complete cycles of the fundamental. */
static void register_checks(void)
{
    Note reference, other;
    for (int key = 0; key < 12; ++key) {
        int mid = 60 + key;
        capture(&reference, mid, zero, 127);
        double early = partial(reference.body, mid, 2) / partial(reference.body, mid, 1);
        double held = partial(reference.tail, mid, 2) / partial(reference.tail, mid, 1);
        for (int midi = 48 + key; midi <= 96; midi += 12) {
            if (midi == mid) continue;
            capture(&other, midi, zero, 127);
            double root = partial(other.tail, midi, 1);
            double attack = partial(other.body, midi, 2) / partial(other.body, midi, 1);
            double ratio = partial(other.tail, midi, 2) / root;
            CHECK(root > 7500 && ratio > .12 && ratio < .8, "piano %d: root %.0f octave/root %.2f", midi, root, ratio);
            CHECK(fabs(attack - early) < .04 && fabs(ratio - held) < .04,
                  "piano %d octave/root drift: %.2f -> %.2f vs %.2f -> %.2f", midi, attack, ratio, early, held);
        }
    }
}

/* Same pitch class, velocity and elapsed time. Compare actual level curves
 * through the attack and well into the tail, not just the loudest sample. */
static void contour_checks(void)
{
    static const int16_t blend[8] = {13107, 4000, 15500, 18000};
    const int16_t *cases[] = {zero, chime, nether, glitch, fuse, blend};
    static const int windows[] = {24, 48, 64, 80, 96, 128, 128};
    for (unsigned i = 0; i < sizeof cases / sizeof *cases; ++i) {
        const int16_t *k = cases[i];
        for (int velocity = 58; velocity <= 118; velocity += 60) {
            double ref[sizeof windows / sizeof *windows];
            for (int oct = 0; oct <= 4; ++oct) {
                int midi = 48 + 12 * oct;
                note(0, midi, velocity, k);
                for (unsigned j = 0; j < sizeof windows / sizeof *windows; ++j) {
                    double level = play(0, k, windows[j]).rms;
                    if (!oct) ref[j] = level;
                    CHECK(level > 10 && fabs(20 * log10(level / ref[j])) < 1.5,
                          "contour %u, note %d, velocity %d, stage %u: %.0f vs %.0f", i, midi, velocity, j, level, ref[j]);
                }
            }
        }
    }
}

/* The fifth harmonic carries the full-blue sound until it leaves the
 * output band. At that point there must still be a strong audible root.
 * Check the chime's own envelope with T2 held open, and compare beat
 * depth on short windows so fast treble beating can't average out. */
static void octave_checks(void)
{
    int16_t x[WINDOW];
    for (int midi = 36; midi <= 108; midi += 12) {
        note(0, midi, 127, glitch);
        play(0, glitch, 120);
        for (int n = 0; n < WINDOW; n += OP1_BLOCK)
            ENGINE_sinecraft.render(OP1_VOICE(0), x + n, glitch);
        CHECK(partial(x, midi, midi < 108 ? 5 : 1) > 5300, "weak glitch at %d", midi);

        note(0, midi, 127, chime);
        play(0, chime, 32);
        double onset = play(0, chime, 60).rms;
        play(0, chime, 285);
        double drop = 20 * log10(play(0, chime, 60).rms / onset);
        CHECK(onset > 4800 && drop < -6 && drop > -19, "chime %d: %.0f, %.1f dB", midi, onset, drop);

        note(0, midi, 127, nether);
        play(0, nether, 100);
        double lo = MAX, hi = 0;
        for (int i = 0; i < 32; ++i) {
            double rms = play(0, nether, 30).rms;
            if (rms < lo) lo = rms;
            if (rms > hi) hi = rms;
        }
        CHECK(hi > lo * 1.35 && lo > 3700, "Nether %d: beat range %.0f..%.0f", midi, lo, hi);
    }
}

/* Check articulation independently of velocity gain, before T2 or effects. */
static double early_fraction(int midi, int velocity)
{
    matched_note(midi, velocity, zero);
    Sound onset = play(0, zero, 8);
    play(0, zero, 64);
    return onset.rms / play(0, zero, 32).rms;
}

static void piano_checks(void)
{
    CHECK(early_fraction(71, 127) > 1.5 * early_fraction(64, 127), "B4 should speak sooner than E4");
    CHECK(early_fraction(69, 127) > early_fraction(69, 40), "soft strike needs a gentler attack");

    /* B3's octave leads the fundamental. Rapid changes in their balance
     * must not introduce clicks at render boundaries. */
    int16_t x[WINDOW];
    note(0, 59, 127, zero);
    for (int n = 0; n < WINDOW; n += OP1_BLOCK)
        ENGINE_sinecraft.render(OP1_VOICE(0), x + n, zero);
    CHECK(partial(x, 59, 2) > partial(x, 59, 1), "B3 missing leading octave");
    for (int block = 16; block < 40; ++block) {
        int last = x[WINDOW-1];
        ENGINE_sinecraft.render(OP1_VOICE(0), x + WINDOW-OP1_BLOCK, zero);
        int a = x[WINDOW-OP1_BLOCK], b = x[WINDOW-OP1_BLOCK+1];
        CHECK(abs(last - 2*a + b) < 180, "B3 discontinuity at block %d", block);
    }
    for (int n = 0; n < WINDOW; n += OP1_BLOCK)
        ENGINE_sinecraft.render(OP1_VOICE(0), x + n, zero);
    CHECK(partial(x, 59, 2) < .55 * partial(x, 59, 1), "B3 body failed to emerge");
}

static void check_blend(const int16_t *x, const int16_t *a, const int16_t *b, double mix)
{
    double err = 0, power = 0;
    for (int n = 0; n < WINDOW; ++n) {
        double ref = a[n] + (b[n] - a[n]) * mix;
        double d = x[n] - ref;
        err += d * d;
        power += ref * ref;
    }
    /* The overall level ramps per sample; spectral weights update per block. */
    CHECK(err < .0004 * power, "mix %.2f: %.1f%% RMS crossfade error", mix, 100 * sqrt(err / power));
}

/* The tap and the stretched double octave both start early, but only the
 * latter rings on. At C5 the strike leads a slowly rising root. */
static void chime_checks(void)
{
    Note low, mid, high;
    capture(&low, 60, chime, 127);
    capture(&mid, 72, chime, 127);
    capture(&high, 83, chime, 127);
    CHECK(partial(low.onset, 60, 4.0625) > .2 * partial(low.onset, 60, 1) &&
          mode(mid.onset, 4.0625) > .16 * mode(mid.onset, 1) && mode(mid.tail, 4.0625) > 550,
          "missing stretched double octave");
    CHECK(mode(mid.onset, 2.773) > 1200 && mode(mid.onset, 3.32) > 650 &&
          mode(mid.body, 2.773) + mode(mid.body, 3.32) < 60, "missing or sustained wood contact");
    CHECK(mode(mid.onset, 1) < .75 * mode(mid.body, 1) &&
          partial(high.onset, 83, 1) > .84 * partial(high.body, 83, 1), "chime attack lost register response");
    CHECK(partial(high.onset, 83, 6.585) > .28 * partial(high.onset, 83, 1), "B5 lost the bright strike");
    CHECK(fabs(partial(low.tail, 60, 1) / mode(mid.tail, 1) - 1) < .05,
          "C4 and C5 should ring out together");
}

static void morph_checks(void)
{
    Note piano, bell, synth, other;
    capture(&piano, 72, zero, 127);
    capture(&bell, 72, chime, 127);
    capture(&synth, 72, nether, 127);
    capture(&other, 72, chime, 40);
    CHECK(mode(piano.tail, 1) > 9000 && mode(piano.body, 5) > .05 * mode(piano.body, 1) &&
          mode(piano.body, 5) < .09 * mode(piano.body, 1), "expected C4's sustained strings at C5");
    double strike = mode(bell.onset, 6.57);
    CHECK(strike > .35 * mode(bell.onset, 1) && mode(bell.tail, 6.57) < .06 * strike &&
          mode(bell.tail, 1) > 5500 && mode(bell.body, 2) > .13 * mode(bell.body, 1) &&
          mode(bell.body, 2) < .22 * mode(bell.body, 1), "chime lost strike or companion octave");
    CHECK(strike / mode(bell.onset, 1) > 1.5 * mode(other.onset, 6.57) / mode(other.onset, 1),
          "harder chime hit should excite more upper modes");
    CHECK(mode(synth.onset, 1) < .65 * mode(synth.tail, 1) && mode(synth.body, 2) > 7500 &&
          mode(synth.body, 2) > 1.3 * mode(synth.tail, 2), "Nether needs a swell and beating octave");
    for (int knob = 2; knob <= 3; ++knob) {
        const Note *end = knob == 2 ? &bell : &synth;
        for (int i = 1; i < 4; ++i) {
            int16_t k[8] = {0};
            k[knob] = MAX * i / 4;
            capture(&other, 72, k, 127);
            check_blend(other.onset, piano.onset, end->onset, i * .25);
            check_blend(other.body, piano.body, end->body, i * .25);
            check_blend(other.tail, piano.tail, end->tail, i * .25);
        }
    }
    /* The two endpoints must coexist even through full phase bend/crush. */
    for (int blue = 0; blue <= MAX; blue += MAX) {
        int16_t k[8] = {blue, 0, MAX, MAX};
        capture(&other, 72, k, 127);
        CHECK(mode(other.onset, 6.57) > .3 * strike, "blue %d buried chime strike", blue);
        CHECK(mode(other.body, 2) > 3500 && mode(other.tail, 2) > 2200, "blue %d buried synth octave", blue);
        if (!blue) {
            check_blend(other.onset, bell.onset, synth.onset, .5);
            check_blend(other.body, bell.body, synth.body, .5);
            check_blend(other.tail, bell.tail, synth.tail, .5);
        }
    }
    /* After the knob settles, a held note must reach the same age and phase
     * as one that started on the chime setting. */
    matched_note(72, 127, nether);
    play(0, nether, TAIL_BLOCK - 100);
    play(0, chime, 100);
    for (int n = 0; n < WINDOW; n += OP1_BLOCK)
        ENGINE_sinecraft.render(OP1_VOICE(0), other.tail + n, chime);
    CHECK(!memcmp(other.tail, bell.tail, sizeof bell.tail), "white reset strike or phase");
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
    Sound piano = hit(zero, 127);
    CHECK(piano.rms > 4000 && piano.rms < 14000, "unexpected piano level");
    play(0, zero, 3400);
    CHECK(play(0, zero, 60).rms > piano.rms * .8, "piano lost its sustain");
    play(0, chime, 120);
    CHECK(play(0, chime, 60).rms < 20, "white retriggered old note");
    Sound soft = hit(zero, 40);
    CHECK(soft.rms < piano.rms * .5 && soft.edge / soft.rms < piano.edge / piano.rms, "velocity gain or touch missing");
    Sound bell = hit(chime, 127);
    play(0, chime, 285);
    double drop = 20 * log10(play(0, chime, 60).rms / bell.rms);
    CHECK(drop < -10.4 && drop > -12.4, "C5 decay: %.2f dB per half second", drop);
    for (int w = 0; w <= MAX; w += MAX) for (int r = 0; r <= MAX; r += MAX) {
        int16_t k[8] = {MAX, 0, w, r};
        Sound crunch = hit(k, 127);
        CHECK(crunch.edge / crunch.rms > 5 * piano.edge / piano.rms, "blue missing at white %d red %d", w, r);
    }
    CHECK(hit(fuse, 127).edge > piano.edge * 2, "no hiss");
    fuse_check();
    const int16_t noisy_chime[8] = {MAX, MAX, MAX, 0};
    hit(noisy_chime, 127);
    play(0, noisy_chime, 2800);
    CHECK(play(0, noisy_chime, 60).rms < 2, "hiss outlived chime");
    play(0, all, 120);
    CHECK(play(0, all, 60).rms > 2500, "red failed to bring back held synth");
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
 * phase or noise seed changes the first samples on return. */
static void transition_check(void)
{
    static const struct { int blocks; int16_t k[8]; } steps[] = {
        {96, {0}}, {180, {14000, 0, 12000, MAX}}, {180, {MAX, MAX, MAX, 0}},
        {4000, {0, 0, MAX, 0}}, {120, {0, MAX, 0, 0}}, {240, {MAX, 0, 24000, MAX}}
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
    CHECK(hash == 0x2b4d8492u, "timbre transition audio changed: %08x", hash);
}

/* Same key, slot, velocity and controls. Each attack should have a different
 * spectrum, with small level differences and the same pitched body. */
static void repeat_checks(const int16_t *k, double ratio)
{
    int16_t x[WINDOW], previous[WINDOW];
    double dim = 10, bright = 0, quiet = MAX, loud = 0;
    for (int i = 0; i < SC_CONTACTS; ++i) {
        note(0, 72, 118, k);
        for (int n = 0; n < WINDOW; n += OP1_BLOCK)
            ENGINE_sinecraft.render(OP1_VOICE(0), x + n, k);
        CHECK(!i || memcmp(previous, x, sizeof x), "identical consecutive attacks at %d", i);
        memcpy(previous, x, sizeof x);
        double color = mode(x, ratio) / mode(x, 1);
        if (color < dim) dim = color;
        if (color > bright) bright = color;
        play(0, k, 48);
        double level = play(0, k, 64).rms;
        if (level < quiet) quiet = level;
        if (level > loud) loud = level;
    }
    CHECK(bright > dim * 1.05 && bright < dim * 1.8, "strike range %.3f..%.3f", dim, bright);
    CHECK(quiet > 4000 && loud < quiet * 1.04, "body changed too much %.1f..%.1f", quiet, loud);
}

/* Listen only to a held C4 while another slot strikes a key. The simulated
 * firmware shares the pitch vector between slots, so restore C4 each time. */
static double response(int midi, int velocity, int damp, const int16_t *driver, int wait)
{
    int16_t x[WINDOW];
    matched_note(60, 118, zero);
    play(0, zero, 230);
    if (damp) ENGINE_sinecraft.note_off(OP1_VOICE(0));
    note(1, midi, velocity, driver);
    play(1, driver, 1);
    ENGINE_sinecraft.note_off(OP1_VOICE(1));
    set_pitch(60);
    play(0, zero, wait);
    for (int n = 0; n < WINDOW; n += OP1_BLOCK)
        ENGINE_sinecraft.render(OP1_VOICE(0), x + n, zero);
    return partial(x, 60, 2);
}

static void resonance_checks(void)
{
    double dry = response(71, 127, 0, zero, 30);
    double soft = response(72, 40, 0, zero, 30);
    double hard = response(72, 127, 0, zero, 30);
    CHECK(soft > dry + 100 && hard > soft + 300 && hard < dry + 1300,
          "octave response dry/soft/hard %.0f/%.0f/%.0f", dry, soft, hard);
    CHECK(response(72, 127, 1, zero, 30) == dry, "damped key excited");
    CHECK(response(72, 127, 0, nether, 30) == dry, "synth excited piano");
    CHECK(response(72, 127, 0, zero, 950) == response(71, 127, 0, zero, 950), "sympathetic tail stuck");
    ENGINE_sinecraft.note_off(OP1_VOICE(0));
}

static void frame(const int16_t *k, const char *label, int preview)
{
    memcpy(host_knobs[0], k, 4 * sizeof *k);
    SCREEN_sinecraft.update(0, 32);
    CHECK(pt_nlines && pt_nlines < PT_LINES && pt_lines_on_screen(), "invalid frame: %s", label);
    if (preview) pt_frame(label);
}

static int shown(const char *id)
{
    for (int i = 0; i < pt_nnodes; ++i)
        if (!strcmp(pt_node_id[i], id)) return !pt_node_hid[i];
    return 0;
}

static int stroke_at(int x, int y, int end_x, int end_y)
{
    for (int i = 0; i < pt_nlines; ++i)
        if (pt_lines[i].x0 == OP1_Q10(x) && pt_lines[i].y0 == OP1_Q10(y) &&
            pt_lines[i].x1 == OP1_Q10(end_x) && pt_lines[i].y1 == OP1_Q10(end_y)) return 1;
    return 0;
}

static int arrow_visible(void)
{
    /* The gold shaft always starts to the left of the bow. */
    for (int i = 0; i < pt_nlines; ++i) {
        const uint8_t *c = pt_lines[i].c;
        if (c[0] == 0xe8 && c[1] == 0xb5 && c[2] == 0x78 &&
            pt_lines[i].x0 >= OP1_Q10(200) && pt_lines[i].x0 < OP1_Q10(246)) return 1;
    }
    return 0;
}

static void screen_checks(int preview)
{
    const int16_t halfway[8] = {12000, 14000, 17000, 15500};
    const int16_t dusk[8] = {0, 0, 0, 8000};
    SCREEN_sinecraft.init(0);
    frame(zero, "Overworld / piano", preview);
    CHECK(shown("rest_creeper"), "distant Creeper missing");
    CHECK(stroke_at(265,23,287,23) && stroke_at(254,35,248,41) && !arrow_visible(),
          "expected resting Skeleton with bow, no arrow");
    frame(fuse, "Creeper / fuse", preview);
    CHECK(!shown("rest_creeper") && stroke_at(67,32,115,32), "expected only the near Creeper");
    CHECK(stroke_at(254,35,248,41) && !arrow_visible(), "green moved the bow");
    frame(chime, "Skeleton / chime", preview);
    CHECK(shown("rest_creeper") && arrow_visible(), "Creeper or arrow missing at full white");
    const int16_t first[] = {0, 1, 1, 0};
    frame(first, "first encoder step", 0);
    CHECK(!shown("rest_creeper") && arrow_visible(), "first step did not launch");
    frame(zero, "back to rest", 0);
    CHECK(shown("rest_creeper") && !arrow_visible(), "late return to rest");
    frame(glitch, "Herobrine / phase", preview);
    frame(dusk, "Cavern / first quarter", preview);
    CHECK(!shown("rest_creeper") && stroke_at(72,78,88,78) && stroke_at(254,35,248,41),
          "resting poses missing at dusk");
    const int16_t fortress[] = {0, 0, 0, 71*128+1};
    frame(fortress, "fortress arrives", 0);
    CHECK(!shown("rest_creeper") && !stroke_at(72,78,88,78) && !stroke_at(254,35,248,41),
          "Overworld poses leaked into the fortress");
    frame(halfway, "Crossing / mid sweep", preview);
    frame(nether, "Nether / resting Ghast", preview);
    const int16_t launch[8] = {0, 0, 1, MAX}, fireball[8] = {0, 0, MAX, MAX};
    frame(launch, "Nether / Ghast launch", preview);
    frame(fireball, "Nether / fireball", preview);
    const int16_t blaze[8] = {0, MAX, 0, MAX};
    frame(blaze, "Nether / smoky Blaze", preview);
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

/* The same T1 screen object serves every slot. Coming back from another
 * page with a different red value must restore the original layer set. */
static void page_checks(void)
{
    static const int16_t hot[] = {0, 0, 0, MAX};
    static const int16_t crossing[] = {0, 0, 0, 12000};
    SCREEN_sinecraft.init(0);
    frame(zero, "first T1", 0);
    /* Host replays the cached moon and Skeleton callback on every frame. */
    CHECK(pt_nlines < 190 && shown("rest_creeper"), "Overworld T1 lost its SVG fast path");
    uint8_t visible[PT_NODES];
    memcpy(visible, pt_node_hid, sizeof visible);
    int lines = pt_nlines;
    for (int i = 0; i < 64; ++i) {
        frame(i & 1 ? hot : crossing, "other slot", 0);
        CHECK(memcmp(visible, pt_node_hid, sizeof visible), "stale Overworld layers");
        frame(zero, "return to T1", 0);
        CHECK(pt_nlines == lines && !memcmp(visible, pt_node_hid, sizeof visible),
              "return to T1 changed layers or draw count");
    }
}

int main(int argc, char **argv)
{
    pt_init();
    sound_checks();
    register_checks();
    contour_checks();
    octave_checks();
    piano_checks();
    chime_checks();
    morph_checks();
    transition_check();
    repeat_checks(zero, 2);
    repeat_checks(chime, 2.773);
    resonance_checks();
    screen_checks(argc > 1 && !strcmp(argv[1], "render"));
    page_checks();
    return pt_done();
}
