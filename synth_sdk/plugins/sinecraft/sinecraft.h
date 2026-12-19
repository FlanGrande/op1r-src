/* Copyright (C) 2026 Flan. GPL-3.0-or-later with the OP-1 firmware permission. */
#ifndef SINECRAFT_H
#define SINECRAFT_H

/* One phase at 1/512 pitch: chime mode + stretched string harmonics.
 * The unison string runs one part in 512 sharp. Shared with sinecraft_dsp.S. */
#define SC_SUB_SHIFT 9
#define SC_FOURTH 2053
#define SC_FIFTH 2570
#define SC_SIXTH 3092
#define SC_SEVENTH 3617
#define SC_LOW_ROOT 509
#define SC_LOW_OCTAVE 1017

#ifndef __ASSEMBLER__
#include "op1_plugin.h"

enum { SC_CONTACTS = 16 }; /* repeat period per voice */

extern const op1_engine_t ENGINE_sinecraft;
extern const op1_screen_t SCREEN_sinecraft;

/* One aligned word per voice: block serial, strike serial, audible peak. */
extern volatile uint32_t sc_meter[OP1_VOICES];
#endif
#endif
