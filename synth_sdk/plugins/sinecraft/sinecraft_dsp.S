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

/* R7 detuned phase, R6 /16 phase, R5 bar|twin, R4 mallet|knock. Keep both
 * phases current across changes to white, including per-sample glide.
 * On a steady block R0/R1 are the two constant phase increments. With no
 * twin to hear, advance it once and use R7/R0 for the bar instead. */
.macro PARTIALS modes, steady, solo=0
.if \solo
    R0 <<= 7;
    R7 = R7 + R0 (NS);
    [P3 + 8] = R7;
    R7 = SC_BAR;
    R0 = R7;
    R7 *= R6;
    R0 *= R1;
    R5 >>= 16;
.endif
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
    R1 = R0 >> 11;
.else
    R1 = R0 >> 11 || R2.L = W[I1++] || NOP;
.endif
    R1 = R1 + R0;
    R7 = R7 + R1 (NS);
    R1 = R7 >> 19;
    P1 = R1;
    R1 = R0 >> 4;
    P1 = P4 + (P1 << 1);
    R6 = R6 + R1 (NS);
.endif
.if \modes && !\solo
    /* Unsigned low 32 bits of each product, then top 13 bits. */
    R3 = SC_BAR;
    R3 *= R6;
    R3 >>= 19;
    P2 = R3;
    P2 = P4 + (P2 << 1);
.endif
.if \modes >= 2
    R2 = SC_KNOCK;
    R2 *= R6;
    R2 = R2 >> 19 || R3.L = W[P1] || NOP;
.if !\solo
    R3.H = W[P2];
.endif
    P0 = R2;
    P0 = P4 + (P0 << 1);
.if \modes == 3
    R2 = SC_MALLET;
    R2 *= R6;
    R2 >>= 19;
    P1 = R2;
    P1 = P4 + (P1 << 1);
.endif
.if \solo
    R3.L = R3.L * R5.L (T) || R2.L = W[P0] || NOP;
.else
    R3.H = R3.H * R5.H, R3.L = R3.L * R5.L (T);
    R3.L = R3.L + R3.H (NS) || R2.L = W[P0] || NOP;
.endif
.if \modes == 3
    R2.H = W[P1];
    R2.H = R2.H * R4.H, R2.L = R2.L * R4.L (T);
    R2.L = R2.L + R2.H (NS);
.else
    R2.L = R2.L * R4.L (T);
.endif
    R3.L = R3.L + R2.L (NS) || R2.L = W[I1++] || NOP;
.elseif \modes == 1 && !\solo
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

/* R7 gain Q22, R6 delta, R5/R4 pole residues, R3 cutoff, R2 -crush.
 * The signed low 12 bits are y - crushed. Filter differences do not
 * necessarily fit int16, hence the full-width products in the two poles. */
.macro SHAPE crush, filter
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
    R1 = R7 >>> 7;
    R0.L = R0.L * R1.L (T);
.if \filter
    R0 = R0.L (X);
    R1 = R5 >>> 15;
    R0 = R0 - R1;
    R0 *= R3;
    R5 = R5 + R0 (NS);
    R0 = R5 >>> 15;
    R1 = R4 >>> 15;
    R0 = R0 - R1;
    R0 *= R3;
    R4 = R4 + R0 (NS);
    R0 = R4 >>> 15;
.endif
.Lshape_e\@:
    W[I2++] = R0.L;
.endm

/* void sc_tone(Voice *v, int16_t *out, const Tone *k) */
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
    R6 = [P5 + 40];
    R4 = 8191;
    CC = P3 == 0;
    IF !CC JUMP .Lbent;
    CC = R5 == 0;
    IF CC JUMP .Lpure;
    CARRIER 0
    JUMP .Lmix;
.Lpure:
    /* Full white, blue off: the second and third gains are both zero. */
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
    R1 = R0 >> 4;
    R2 = R0 >> 11;
    R0 = R0 + R2;
    CC = R4 == 0;
    IF CC JUMP .Llow;
    R3 = R5.L (Z);
    CC = R3 == 0;
    IF CC JUMP .Lsolo;
    R3 = R4 >> 16;
    CC = R3 == 0;
    IF !CC JUMP .Lmallet;
    PARTIALS 2, 1
    JUMP .Lshape;
.Lmallet:
    PARTIALS 3, 1
    JUMP .Lshape;
.Lsolo:
    R3 = R4 >> 16;
    CC = R3 == 0;
    IF !CC JUMP .Lstrike;
    PARTIALS 2, 1, 1
    JUMP .Lsave_sub;
.Lstrike:
    PARTIALS 3, 1, 1
    JUMP .Lsave_sub;
.Llow:
    R3 = R5 >> 16;
    CC = R3 == 0;
    IF !CC JUMP .Lbar;
    PARTIALS 0, 1
    JUMP .Lshape;
.Lbar:
    /* After mallet contact the bar rings alone at full white. */
    R3 = R5.L (Z);
    CC = R3 == 0;
    IF CC JUMP .Lsolo_bar;
    PARTIALS 1, 1
    JUMP .Lshape;
.Lsolo_bar:
    PARTIALS 1, 1, 1
    JUMP .Lsave_sub;
.Lglide:
    R0 = [P5 + 4];
    I0 = R0;
    R0 = R4 >> 16;
    CC = R0 == 0;
    IF !CC JUMP .Lglide_mallet;
    CC = R4 == 0;
    IF !CC JUMP .Lglide_knock;
    R0 = R5 >> 16;
    CC = R0 == 0;
    IF !CC JUMP .Lglide_bar;
    PARTIALS 0, 0
    JUMP .Lshape;
.Lglide_bar:
    PARTIALS 1, 0
    JUMP .Lshape;
.Lglide_knock:
    PARTIALS 2, 0
    JUMP .Lshape;
.Lglide_mallet:
    PARTIALS 3, 0
.Lshape:
    [P3 + 8] = R7;
.Lsave_sub:
    [P3 + 12] = R6;
    R0 = [SP++];
    I1 = R0;
    I2 = R0;
    SP += 4;
    R7 = [P5 + 24];
    R6 = [P5 + 28];
    R5 = [P3 + 28];
    R4 = [P3 + 32];
    R3 = [P5 + 32];
    R2 = [P5 + 36];
    R2 = -R2;
    R0 = 32768 (Z);
    CC = R3 == R0;
    IF !CC JUMP .Lfilter;
    CC = R2 == 0;
    IF !CC JUMP .Lcrush;
    SHAPE 0, 0
    JUMP .Lopen;
.Lcrush:
    SHAPE 1, 0
.Lopen:
    /* At unity, only the integer part changes, including on the last sample. */
    R0 = R0.L (X);
    R1 = 32767;
    R0 <<= 15;
    R5 = R5 & R1;
    R4 = R4 & R1;
    R5 = R5 | R0;
    R4 = R4 | R0;
    JUMP .Ldone;
.Lfilter:
    CC = R2 == 0;
    IF !CC JUMP .Lboth;
    SHAPE 0, 1
    JUMP .Ldone;
.Lboth:
    SHAPE 1, 1
.Ldone:
    [P3 + 28] = R5;
    [P3 + 32] = R4;
    L2 = [SP++];
    L1 = [SP++];
    L0 = [SP++];
    (R7:4, P5:3) = [SP++];
    RTS;
    .size _sc_tone, .-_sc_tone

/* void sc_hiss(Voice *v, int16_t *out, int hiss, int gain, int delta)
 * Flip bit 31 at the boundaries: an odd LCG multiplier preserves that
 * offset modulo 2^32. Signed rng >> 16 now directly gives centered noise.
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
    R1 = R6 >>> 7;
    R0.L = R0.L * R1.L (T) || R1.L = W[I0++] || NOP;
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
