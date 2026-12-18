/* Copyright (C) 2026 Flan. GPL-3.0-or-later with the OP-1 firmware permission. */
#ifndef SINECRAFT_H
#define SINECRAFT_H

/* Xylophone modes, in sixteenths of the root. Shared with sinecraft_dsp.S. */
#define SC_BAR 48
#define SC_KNOCK 102
#define SC_MALLET 168

#ifndef __ASSEMBLER__
#include "op1_plugin.h"

extern const op1_engine_t ENGINE_sinecraft;
extern const op1_screen_t SCREEN_sinecraft;

/* One aligned word per voice: block serial, strike serial, audible peak. */
extern volatile uint32_t sc_meter[OP1_VOICES];
#endif
#endif
