/* Sinecraft — BF524 audio passes. Copyright (C) 2026 Flan.
 * GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
 *
 * The reference is sinecraft.c (-DSC_C_REF). Truncating fractional products
 * (T) implement (a*b)>>15, rounding each partial BEFORE summing it. All
 * oscillator products have a nonnegative gain < 32768. Neither the pitch
 * nor the audio buffer needs a guard word: no read-ahead or lagging store.
 * Use LC0, save/clear/restore the DAG lengths, leave M1 alone.
 */
#if defined(__bfin__) && !defined(SC_C_REF)
#include "sinecraft.h"
    .text

/* R7 phase, R6.L root, R5 third|second, R4 index mask, P4 sine table.
 * Twice and three times the TRUNCATED index, not the full phase. */
.macro CARRIER bent
    P0 = 128;
    LSETUP (.Lcar_b\@, .Lcar_e\@) LC0 = P0;
.Lcar_b\@:
    R0 = [I0++];
    R7 = R7 + R0 (NS);
    R0 = R7 >> 19;
    R1 = R0 << 1;
    R2 = R0 + R1;
    R1 = R1 & R4;
    P1 = R1;
    R2 = R2 & R4;
    P2 = R2;
    P1 = P4 + (P1 << 1);
    P2 = P4 + (P2 << 1);
.if \bent
    R3 = W[P1] (X);
    R1 = R3 >>> 11 || R3.H = W[P2] || NOP;
    P1 = R1;
    P1 = P3 + (P1 << 1);
    R3.H = R3.H * R5.H, R3.L = R3.L * R5.L (T);
    R1 = W[P1] (X);
    R0 = R0 + R1;
    R0 = R0 & R4;
    P0 = R0;
    P0 = P4 + (P0 << 1);
    R3.L = R3.L + R3.H (NS);
    R2.L = W[P0];
.else
    P0 = R0;
    P0 = P4 + (P0 << 1);
    R3.L = W[P1];
    R3.H = W[P2];
    R3.H = R3.H * R5.H, R3.L = R3.L * R5.L (T) || R2.L = W[P0] || NOP;
    R3.L = R3.L + R3.H (NS);
.endif
    R2.L = R2.L * R6.L (T);
    R2.L = R2.L + R3.L (NS);
.Lcar_e\@:
    W[I1++] = R2.L;
.endm

/* R7 detuned phase, R6 sub phase, R5 fourth|twin, R4 fifth. Keep both
 * phases current across timbre changes, including per-sample glide.
 * On a steady block R0/R1 are the two constant phase increments. */
.macro PARTIALS modes, steady
    P0 = 128;
    LSETUP (.Lmix_b\@, .Lmix_e\@) LC0 = P0;
.Lmix_b\@:
.if \steady
.if \modes >= 2
    R7 = R7 + R0 (NS);
.else
    R7 = R7 + R0 (NS) || R2.L = W[I1++] || NOP;
.endif
    R3 = R7 >> 19;
    P1 = R3;
    P1 = P4 + (P1 << 1);
    R6 = R6 + R1 (NS);
.else
    R0 = [I0++];
.if \modes >= 2
    R1 = R0 >> SC_SUB_SHIFT;
.else
    R1 = R0 >> SC_SUB_SHIFT || R2.L = W[I1++] || NOP;
.endif
    R6 = R6 + R1 (NS);
    R1 = R1 + R0;
    R7 = R7 + R1 (NS);
    R1 = [P5 + 64];
    R7 = R7 + R1 (NS);
    R1 = R7 >> 19;
    P1 = R1;
    P1 = P4 + (P1 << 1);
.endif
.if \modes
    /* Unsigned low 32 bits of each product, then top 13 bits. */
    R3 = SC_FOURTH;
    R3 *= R6;
    R3 >>= 19;
    P2 = R3;
    P2 = P4 + (P2 << 1);
.endif
.if \modes >= 2
    R2 = SC_FIFTH;
    R2 *= R6;
    R2 = R2 >> 19 || R3.L = W[P1] || NOP;
    R3.H = W[P2];
    P0 = R2;
    P0 = P4 + (P0 << 1);
    R3.H = R3.H * R5.H, R3.L = R3.L * R5.L (T);
    R3.L = R3.L + R3.H (NS) || R2.L = W[P0] || NOP;
    R2.L = R2.L * R4.L (T);
    R3.L = R3.L + R2.L (NS) || R2.L = W[I1++] || NOP;
.elseif \modes == 1
    R3.L = W[P1];
    R3.H = W[P2];
    R3.H = R3.H * R5.H, R3.L = R3.L * R5.L (T);
    R3.L = R3.L + R3.H (NS);
.else
    R3.L = W[P1];
    R3.L = R3.L * R5.L (T);
.endif
    R2.L = R2.L + R3.L (NS);
.Lmix_e\@:
    W[I2++] = R2.L;
.endm

/* Apply the low-root and low-octave offsets to either the starting phases
 * or their steady increments. R0 holds the corresponding drift term. */
.macro SPREAD_PAIR a, b
    R1 = R0 << 2;
    R1 = R1 - R0 (NS);
    \a = \a - R1 (NS);
    R1 = R0 << 3;
    R1 = R1 - R0 (NS);
    \b = \b - R1 (NS);
.endm

/* Optional string and synth pairs. R7 retains the block's starting /512
 * phase for both passes. Use the pitch vector even on a one-sample glide. */
.macro PAIR a, b, spread=0
    CC = R5 == 0;
    IF CC JUMP .Lskip_pair\@;
    R0 = [SP];
    I1 = R0;
    I2 = R0;
    /* A constant pitch lets us distribute both multipliers across the
     * phase sum once per block. All arithmetic wraps modulo 2^32. */
    R0 = [SP + 4];
    CC = R0 < 0;
    IF CC JUMP .Lpair_glide\@;
    R6 = R7;
    R2 = R7;
    R3 = \a;
    R4 = \b;
    R6 *= R3;
    R2 *= R4;
    R3 *= R0;
    R4 *= R0;
.if \spread
    R0 = [P5 + 60];
    SPREAD_PAIR R6, R2
    R0 = [P5 + 64];
    SPREAD_PAIR R3, R4
.endif
    R6 = R6 + R3 (NS);
    P0 = 128;
    LSETUP (.Lfixed_b\@, .Lfixed_e\@) LC0 = P0;
.Lfixed_b\@:
    R2 = R2 + R4 (NS);
    R0 = R6 >> 19;
    R1 = R2 >> 19;
    P1 = R0;
    P2 = R1;
    P1 = P4 + (P1 << 1);
    P2 = P4 + (P2 << 1);
    R0.L = W[P1];
    R0.H = W[P2];
    R0.H = R0.H * R5.H, R0.L = R0.L * R5.L (T) || R1.L = W[I1++] || NOP;
    R0.L = R0.L + R0.H (NS);
    R0.L = R0.L + R1.L (NS);
.Lfixed_e\@:
    R6 = R6 + R3 (NS) || W[I2++] = R0.L || NOP;
    JUMP .Lskip_pair\@;
.Lpair_glide\@:
    R0 = [P5 + 4];
    I0 = R0;
    R6 = R7;
.if \spread
    R3 = [P5 + 60];
    R4 = [P5 + 64];
.else
    R3 = \a;
    R4 = \b;
.endif
    P0 = 128;
    LSETUP (.Lpair_b\@, .Lpair_e\@) LC0 = P0;
.Lpair_b\@:
    R0 = [I0++];
.if \spread
    /* root - 3*spread; double that and subtract another spread for
     * the octave. The /512 phasor itself must stay exact for chimes. */
    R0 = R0 >> SC_SUB_SHIFT;
    R6 = R6 + R0 (NS);
    R3 = R3 + R4 (NS);
    R0 = R6 << SC_SUB_SHIFT;
    R1 = R6 + R3 (NS);
    R0 = R0 + R1 (NS);
    R2 = R1 << 2;
    R0 = R0 - R2 (NS);
    R2 = R0 << 1;
    R1 = R2 - R1 (NS);
    R0 = R0 >> 19 || R2.L = W[I1++] || NOP;
.else
    R0 = R0 >> SC_SUB_SHIFT || R2.L = W[I1++] || NOP;
    R6 = R6 + R0 (NS);
    R0 = R6;
    R1 = R6;
    R0 *= R3;
    R1 *= R4;
    R0 >>= 19;
.endif
    P1 = R0;
    R1 >>= 19;
    P2 = R1;
    P1 = P4 + (P1 << 1);
    P2 = P4 + (P2 << 1);
    R0.L = W[P1];
    R0.H = W[P2];
    R0.H = R0.H * R5.H, R0.L = R0.L * R5.L (T);
    R0.L = R0.L + R0.H (NS);
    R0.L = R0.L + R2.L (NS);
.Lpair_e\@:
    W[I2++] = R0.L;
.Lskip_pair\@:
.endm

/* R6/R3 phase and step, R5/R4 gain and step. Convert the ramp from
 * Q22 to Q31 once: R5.H is then exactly gain >> 7, without a shift
 * per sample. Layer and bar gains stay in [0,32767] at both ends. */
.macro RAMP
    R5 <<= 9;
    R4 <<= 9;
    /* Advance with the store. Only this local phase goes one step past
     * the block; there is no lookahead read or persistent phase update. */
    R6 = R6 + R3 (NS);
    P0 = 128;
    LSETUP (.Lsteady_b\@, .Lsteady_e\@) LC0 = P0;
.Lsteady_b\@:
    R0 = R6 >> 19 || R2.L = W[I1++] || NOP;
    P1 = R0;
    P1 = P4 + (P1 << 1);
    R5 = R5 + R4 (NS) || R0.L = W[P1] || NOP;
    R0.L = R0.L * R5.H (T);
    R0.L = R0.L + R2.L (S);
.Lsteady_e\@:
    R6 = R6 + R3 (NS) || W[I2++] = R0.L || NOP;
.endm

/* R7 initial sub phase, R3 ratio of the high strike. */
.macro BAR
    R0 = R5 | R4;
    CC = R0 == 0;
    IF CC JUMP .Lskip_bar\@;
    R0 = [SP];
    I1 = R0;
    I2 = R0;
    /* Reuse the pitch scan: one multiply per block for steady notes. */
    R0 = [SP + 4];
    CC = R0 < 0;
    IF CC JUMP .Lbar_glide\@;
    R6 = R7;
    R6 *= R3;
    R3 *= R0;
    RAMP
    JUMP .Lskip_bar\@;
.Lbar_glide\@:
    R0 = [P5 + 4];
    I0 = R0;
    R6 = R7;
    R5 <<= 9;
    R4 <<= 9;
    P0 = 128;
    LSETUP (.Lbar_b\@, .Lbar_e\@) LC0 = P0;
.Lbar_b\@:
    R0 = [I0++];
    R0 = R0 >> SC_SUB_SHIFT || R2.L = W[I1++] || NOP;
    R6 = R6 + R0 (NS);
    R0 = R6;
    R0 *= R3;
    R0 >>= 19;
    P1 = R0;
    P1 = P4 + (P1 << 1);
    R5 = R5 + R4 (NS) || R0.L = W[P1] || NOP;
    R0.L = R0.L * R5.H (T);
    R0.L = R0.L + R2.L (S);
.Lbar_e\@:
    W[I2++] = R0.L;
.Lskip_bar\@:
.endm

/* R7 gain Q31, R6 delta, R2 -crush. Signed low 12 bits are y - crushed.
 * R5 edge state, R4 pitch-relative slew. Differences need a full word. */
.macro SHAPE crush, slew
    P0 = 128;
    LSETUP (.Lshape_b\@, .Lshape_e\@) LC0 = P0;
.Lshape_b\@:
    R7 = R7 + R6 (NS) || R0.L = W[I1++] || NOP;
.if \crush
    R1 = R0 << 20;
    R1 >>>= 20;
    R1.L = R1.L * R2.L (T);
    R0.L = R0.L + R1.L (NS);
.endif
    R0.L = R0.L * R7.H (T);
.if \slew
    R0 = R0.L (X);
    R1 = R5 >>> 15;
    R0 = R0 - R1;
    R0 *= R4;
    R5 = R5 + R0 (NS);
    R0 = R5 >>> 15;
.endif
.Lshape_e\@:
    W[I2++] = R0.L;
.endm

/* int sc_tone(Voice *v, int16_t *out, const Tone *k): return the steady
 * /512 step or -1. The resonator reuses this scan. */
    .align 4
    .global _sc_tone
    .type _sc_tone, STT_FUNC
_sc_tone:
    [--SP] = (R7:4, P5:3);
    [--SP] = L0;
    [--SP] = L1;
    [--SP] = L2;
    [--SP] = R0;
    [--SP] = R1;
    P3 = R0;
    P5 = R2;
    R0 = 0;
    L0 = R0;
    L1 = R0;
    L2 = R0;
    I1 = R1;
    R7 = [P3 + 4];
    P4 = [P5];
    R0 = [P5 + 4];
    I0 = R0;
    P3 = [P5 + 8];
    R5 = [P5 + 12];
    R6 = [P5 + 36];
    R4 = 8191;
    CC = P3 == 0;
    IF !CC JUMP .Lbent;
    CC = R5 == 0;
    IF CC JUMP .Lpure;
    R0 = R5 >> 16;
    CC = R0 == 0;
    IF CC JUMP .Loctave;
    CARRIER 0
    JUMP .Lmix;
.Loctave:
    /* Skeleton has only root + octave here. The top 12 bits after
     * doubling the phase index the even sine entries (2 * truncated p). */
    R6 = PACK(R5.L, R6.L);
    P0 = 128;
    LSETUP (.Loct_b, .Loct_e) LC0 = P0;
.Loct_b:
    R0 = [I0++];
    R7 = R7 + R0 (NS);
    R0 = R7 >> 19;
    R1 = R7 << 1;
    P1 = R0;
    R1 >>= 20;
    P2 = R1;
    P1 = P4 + (P1 << 1);
    P2 = P4 + (P2 << 2);
    R0.L = W[P1];
    R0.H = W[P2];
    R0.H = R0.H * R6.H, R0.L = R0.L * R6.L (T);
    R0.L = R0.L + R0.H (NS);
.Loct_e:
    W[I1++] = R0.L;
    JUMP .Lmix;
.Lpure:
    /* No upper harmonics in the carrier, e.g. the chime tail. */
    P0 = 128;
    LSETUP (.Lpure_b, .Lpure_e) LC0 = P0;
.Lpure_b:
    R0 = [I0++];
    R7 = R7 + R0 (NS);
    R0 = R7 >> 19;
    P1 = R0;
    P1 = P4 + (P1 << 1);
    R1.L = W[P1];
    R1.L = R1.L * R6.L (T);
.Lpure_e:
    W[I1++] = R1.L;
    JUMP .Lmix;
.Lbent:
    CARRIER 1
.Lmix:
    P3 = [SP + 4];
    R0 = [SP];
    I1 = R0;
    I2 = R0;
    R0 = [P5 + 4];
    I0 = R0;
    [P3 + 4] = R7;
    R4 = [P5 + 20];
    R5 = [P5 + 16];
    R7 = [P3 + 8];
    R6 = [P3 + 12];
    /* Check the entire pitch vector, not just the two endpoints: even
     * one changed sample must take the glide path. */
    R0 = [I0++];
    R1 = R0;
    R2 = [I0++];
    P0 = 126;
    LSETUP (.Lscan_b, .Lscan_e) LC0 = P0;
.Lscan_b:
    R0 = MAX(R0,R2);
.Lscan_e:
    R1 = MIN(R1,R2) || R2 = [I0++] || NOP;
    R0 = MAX(R0,R2);
    R1 = MIN(R1,R2);
    CC = R0 == R1;
    IF !CC JUMP .Lglide;
    R1 = R0 >> SC_SUB_SHIFT;
    /* P3 now holds the voice; its stack slot can hold the /512 step. */
    [SP + 4] = R1;
    R0 = R0 + R1;
    R2 = [P5 + 64];
    R0 = R0 + R2 (NS);
    CC = R4 == 0;
    IF CC JUMP .Llow;
    PARTIALS 2, 1
    JUMP .Lshape;
.Llow:
    CC = R5 == 0;
    IF !CC JUMP .Ltwin;
    /* Full white: no twin or piano strings, advance both phases once. */
    R0 <<= 7;
    R1 <<= 7;
    R7 = R7 + R0 (NS);
    R6 = R6 + R1 (NS);
    JUMP .Lshape;
.Ltwin:
    R3 = R5 >> 16;
    CC = R3 == 0;
    IF !CC JUMP .Lfourth;
    PARTIALS 0, 1
    JUMP .Lshape;
.Lfourth:
    PARTIALS 1, 1
    JUMP .Lshape;
.Lglide:
    R0 = -1;
    [SP + 4] = R0;
    R0 = [P5 + 4];
    I0 = R0;
    CC = R4 == 0;
    IF !CC JUMP .Lglide_fifth;
    R0 = R5 >> 16;
    CC = R0 == 0;
    IF !CC JUMP .Lglide_fourth;
    PARTIALS 0, 0
    JUMP .Lshape;
.Lglide_fourth:
    PARTIALS 1, 0
    JUMP .Lshape;
.Lglide_fifth:
    PARTIALS 2, 0
.Lshape:
    [P3 + 8] = R7;
    R7 = [P3 + 12];
    [P3 + 12] = R6;
    R5 = [P5 + 40];
    PAIR SC_SIXTH, SC_SEVENTH
    R5 = [P5 + 44];
    PAIR SC_LOW_ROOT, SC_LOW_OCTAVE, 1
    R5 = [P5 + 48];
    R4 = [P5 + 52];
    R3 = [P5 + 56];
    BAR
    R0 = [SP++];
    I1 = R0;
    I2 = R0;
    P2 = P3;
    P3 = [SP++];
    R7 = [P5 + 24];
    R6 = [P5 + 28];
    R7 <<= 9;
    R6 <<= 9;
    R2 = [P5 + 32];
    R2 = -R2;
    R4 = [P5 + 68];
    R3 = 32768 (Z);
    CC = R4 == R3;
    IF !CC JUMP .Lslew;
    CC = R2 == 0;
    IF !CC JUMP .Lcrush;
    SHAPE 0, 0
    JUMP .Ltrack;
.Lcrush:
    SHAPE 1, 0
.Ltrack:
    R5 = R0.L (X);
    R5 <<= 15;
    JUMP .Ldone;
.Lslew:
    R5 = [P2 + 28];
    CC = R2 == 0;
    IF !CC JUMP .Lboth;
    SHAPE 0, 1
    JUMP .Ldone;
.Lboth:
    SHAPE 1, 1
.Ldone:
    [P2 + 28] = R5;
    R0 = P3;
    L2 = [SP++];
    L1 = [SP++];
    L0 = [SP++];
    (R7:4, P5:3) = [SP++];
    RTS;
    .size _sc_tone, .-_sc_tone

/* void sc_layers(const Layer *modes, int16_t *out, const int16_t *sin, int count)
 * Per layer R6/R3 phase and step (or glide multiplier), R5/R4 gain and
 * step. Read exactly one block, including for halfword-aligned output. */
    .align 4
    .global _sc_layers
    .type _sc_layers, STT_FUNC
_sc_layers:
    R3 = [SP + 12];
    [--SP] = (R7:4, P5:3);
    [--SP] = L0;
    [--SP] = L1;
    [--SP] = L2;
    R7 = R3;
    P5 = R0;
    P4 = R2;
    P3 = R1;
    R0 = 0;
    L0 = R0;
    L1 = R0;
    L2 = R0;
.Llayer:
    I1 = P3;
    I2 = P3;
    R6 = [P5++];
    R3 = [P5++];
    R5 = [P5++];
    R4 = [P5++];
    R0 = [P5++];
    CC = R0 == 0;
    IF !CC JUMP .Llayer_glide;
    RAMP
    JUMP .Llayer_end;
.Llayer_glide:
    I0 = R0;
    R5 <<= 9;
    R4 <<= 9;
    P0 = 128;
    LSETUP (.Llayer_gb, .Llayer_ge) LC0 = P0;
.Llayer_gb:
    R6 = [I0++];
    R6 *= R3;
    R0 = R6 >> 19 || R2.L = W[I1++] || NOP;
    P1 = R0;
    P1 = P4 + (P1 << 1);
    R5 = R5 + R4 (NS) || R0.L = W[P1] || NOP;
    R0.L = R0.L * R5.H (T);
    R0.L = R0.L + R2.L (S);
.Llayer_ge:
    W[I2++] = R0.L;
.Llayer_end:
    R7 += -1;
    CC = R7 == 0;
    IF !CC JUMP .Llayer;
    L2 = [SP++];
    L1 = [SP++];
    L0 = [SP++];
    (R7:4, P5:3) = [SP++];
    RTS;
    .size _sc_layers, .-_sc_layers

/* uint32_t sc_contact(uint32_t rng, int16_t *out, int gain, int delta)
 * Both noise loops flip bit 31 at the boundaries. An odd LCG multiplier
 * preserves that offset modulo 2^32. R0.H is now centered noise; return
 * the original sequence so later contacts agree with the C reference. */
    .align 4
    .global _sc_contact
    .type _sc_contact, STT_FUNC
_sc_contact:
    R3 = [SP + 12];
    [--SP] = (R7:4);
    [--SP] = L0;
    [--SP] = L1;
    R4 = 0;
    L0 = R4;
    L1 = R4;
    I0 = R1;
    I1 = R1;
    R4.H = 0x19;
    R4.L = 0x660d;
    R5.H = 0x3c6e;
    R5.L = 0xf35f;
    BITTGL(R0,31);
    R2 <<= 9;
    R3 <<= 9;
    P0 = 128;
    LSETUP (.Lcontact_b, .Lcontact_e) LC0 = P0;
.Lcontact_b:
    R0 *= R4;
    R2 = R2 + R3 (NS) || R1.L = W[I0++] || NOP;
    R0 = R0 + R5 (NS);
    R6.L = R0.H * R2.H (T);
    R1.L = R1.L + R6.L (S);
.Lcontact_e:
    W[I1++] = R1.L;
    BITTGL(R0,31);
    L1 = [SP++];
    L0 = [SP++];
    (R7:4) = [SP++];
    RTS;
    .size _sc_contact, .-_sc_contact

/* void sc_hiss(Voice *v, int16_t *out, int hiss, int gain, int delta)
 * Keep the air - bass difference wide; use the saturating halfword add
 * only at the very end, just as the reference does. */
    .align 4
    .global _sc_hiss
    .type _sc_hiss, STT_FUNC
_sc_hiss:
    [--SP] = (R7:4);
    [--SP] = L0;
    [--SP] = L1;
    P0 = R0;
    I0 = R1;
    I1 = R1;
    R0 = 0;
    L0 = R0;
    L1 = R0;
    R4 = R2;
    R7 = [P0 + 16];
    R3 = [P0 + 20];
    R2 = [P0 + 24];
    R6 = [SP + 36];
    R5 = [SP + 40];
    R6 <<= 9;
    R5 <<= 9;
    BITTGL(R7,31);
    P1.H = 0x19;
    P1.L = 0x660d;
    P2.H = 0x3c6e;
    P2.L = 0xf35f;
    R0 = 128;
    LC0 = R0;
    LSETUP (.Lnoise_b, .Lnoise_e) LC0;
.Lnoise_b:
    R0 = P1;
    R7 *= R0;
    R0 = P2;
    R7 = R7 + R0 (NS);
    R1 = R7 >>> 16;
    R0 = R1 - R3;
    R1 = R1 - R2;
    R0 >>>= 1;
    R1 >>>= 3;
    R3 = R3 + R0;
    R2 = R2 + R1;
    R0 = R3 - R2;
    R0 *= R4;
    R6 = R6 + R5 (NS);
    R0 >>>= 15;
    R0.L = R0.L * R6.H (T) || R1.L = W[I0++] || NOP;
    R0.L = R0.L + R1.L (S);
.Lnoise_e:
    W[I1++] = R0.L;
    BITTGL(R7,31);
    [P0 + 16] = R7;
    [P0 + 20] = R3;
    [P0 + 24] = R2;
    L1 = [SP++];
    L0 = [SP++];
    (R7:4) = [SP++];
    RTS;
    .size _sc_hiss, .-_sc_hiss
#endif
