/* Copyright (C) 2026 Flan. GPL-3.0-or-later with the OP-1 firmware permission. */
#ifndef SC_DEMO_H
#define SC_DEMO_H
#include "sinecraft.h"
#include <cairo.h>
#include <SDL.h>

enum { WIDTH = 1120, HEIGHT = 734, FRAMES = OP1_BLOCK / 2, PATCHES = 5,
       MOUSE = 100, PLAYER = 200, LOOP_STEPS = 32, STEP_FRAMES = 17920 };
typedef struct { const char *name; int16_t knob[4]; } Patch;
extern const Patch patches[PATCHES];
extern int octave, looping, sustain;

void audio_init(void);
void patch(int n);
void press(int source, int note, int velocity);
void release(int source);
void pedal(int on);
void loop(int on);
void stop_all(void);
int lit_key(int note);
void audio_block(int16_t out[FRAMES]);

/* The panel lives on a persistent image surface. Return its changed area. */
SDL_Rect panel(cairo_t *cr, int dt);
void handle(const SDL_Event *e);
#endif
