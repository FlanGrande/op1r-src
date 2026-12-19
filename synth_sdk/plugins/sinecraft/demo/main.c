/* Copyright (C) 2026 Flan. GPL-3.0-or-later with the OP-1 firmware permission. */
#include "demo.h"
#include <stdio.h>
#include <string.h>

static cairo_surface_t *surface;

static SDL_Rect draw(int dt)
{
    cairo_t *cr = cairo_create(surface);
    SDL_Rect dirty = panel(cr, dt);
    cairo_destroy(cr);
    cairo_surface_flush(surface);
    return dirty;
}

/* Render the same four bars for each patch. Include the complete release. */
static int preview(const char *dir)
{
    char path[4096];
    snprintf(path, sizeof path, "%s/sinecraft-panel.png", dir);
    draw(33);
    if (cairo_surface_write_to_png(surface, path)) return 1;
    for (int p = 0; p < PATCHES; p++) {
        patch(p);
        loop(1);
        snprintf(path, sizeof path, "%s/%s.wav", dir, patches[p].name);
        SDL_RWops *w = SDL_RWFromFile(path, "wb");
        if (!w) return 1;
        int end = STEP_FRAMES * LOOP_STEPS, bytes = (end + 2304 * FRAMES) * 2;
        SDL_RWwrite(w, "RIFF", 1, 4); SDL_WriteLE32(w, bytes + 36);
        SDL_RWwrite(w, "WAVEfmt ", 1, 8); SDL_WriteLE32(w, 16);
        SDL_WriteLE16(w, 1); SDL_WriteLE16(w, 1);
        SDL_WriteLE32(w, OP1_SAMPLE_RATE); SDL_WriteLE32(w, OP1_SAMPLE_RATE*2);
        SDL_WriteLE16(w, 2); SDL_WriteLE16(w, 16);
        SDL_RWwrite(w, "data", 1, 4); SDL_WriteLE32(w, bytes);
        int peak = 0;
        for (int i = 0; i < bytes/2; i += FRAMES) {
            if (i == end) loop(0);
            int16_t samples[FRAMES];
            audio_block(samples);
            for (int j = 0; j < FRAMES; ++j) {
                if (abs(samples[j]) > peak) peak = abs(samples[j]);
                samples[j] = SDL_SwapLE16(samples[j]);
            }
            if (SDL_RWwrite(w, samples, 2, FRAMES) != FRAMES) { SDL_RWclose(w); return 1; }
        }
        if (SDL_RWclose(w) || peak < 100 || peak >= 32767) return 1;
        printf("%s  peak %d\n", path, peak);
    }
    return 0;
}

static int controls_check(void)
{
    SDL_Event e = {.key = {.type = SDL_KEYDOWN}};
    e.key.keysym.sym = SDLK_z; handle(&e);
    e.key.keysym.sym = SDLK_q; handle(&e);
    if (!lit_key(48) || !lit_key(60)) return SDL_SetError("typing keys");
    e.key.keysym.sym = SDLK_SPACE; handle(&e);
    e.key.keysym.sym = SDLK_RIGHT; handle(&e);
    e.type = SDL_KEYUP;
    e.key.keysym.sym = SDLK_q; handle(&e);
    if (!lit_key(60)) return SDL_SetError("sustain");
    e.key.keysym.sym = SDLK_SPACE; handle(&e);
    if (lit_key(60) || !lit_key(48) || octave != 4) return SDL_SetError("octave and release");
    SDL_Event mouse = {.button = {.type=SDL_MOUSEBUTTONDOWN, .button=SDL_BUTTON_LEFT, .x=105, .y=550}};
    handle(&mouse);
    if (!lit_key(61)) return SDL_SetError("mouse key");
    mouse.type = SDL_MOUSEBUTTONUP; handle(&mouse);
    if (lit_key(61)) return SDL_SetError("mouse release");
    mouse.type = SDL_MOUSEBUTTONDOWN; mouse.button.x = 806; mouse.button.y = 151; handle(&mouse);
    SDL_Event turn = {.motion = {.type=SDL_MOUSEMOTION, .x=806, .y=120, .yrel=-31}};
    handle(&turn);
    if (host_knobs[0][0] == 0) return SDL_SetError("knob drag");
    mouse.type = SDL_MOUSEBUTTONUP; handle(&mouse);
    e.type = SDL_KEYDOWN; e.key.keysym.sym = SDLK_F2; handle(&e);
    e.key.keysym.sym = SDLK_RETURN; handle(&e);
    if (!looping || host_knobs[0][2] != 32767) return SDL_SetError("patch or loop");
    int16_t buf[FRAMES];
    audio_block(buf);
    if (!lit_key(62) || !lit_key(69) || !lit_key(76)) return SDL_SetError("loop transpose");
    e.key.keysym.sym = SDLK_LEFT; handle(&e);
    for (int i = 0; i < 3 * STEP_FRAMES / FRAMES; ++i) audio_block(buf);
    if (!lit_key(62) || !lit_key(72) || lit_key(84)) return SDL_SetError("held chord and transposed melody");
    return 0;
}

static int run(int check)
{
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO) < 0) return 1;
    SDL_Window *window = SDL_CreateWindow("sinecraft  /  Flan", SDL_WINDOWPOS_CENTERED,
        SDL_WINDOWPOS_CENTERED, WIDTH, HEIGHT, SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
    if (!window) return 1;
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "linear");
    SDL_Renderer *renderer = SDL_CreateRenderer(window, -1, 0);
    if (!renderer || SDL_RenderSetLogicalSize(renderer, WIDTH, HEIGHT)) return 1;
    SDL_Texture *texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888,
                                            SDL_TEXTUREACCESS_STREAMING, WIDTH, HEIGHT);
    if (!texture) return 1;
    SDL_AudioSpec device = {.freq=OP1_SAMPLE_RATE, .channels=1, .format=AUDIO_S16SYS, .samples=256};
    SDL_AudioDeviceID audio = SDL_OpenAudioDevice(NULL, 0, &device, NULL, 0);
    if (!audio) return 1;
    if (check && controls_check()) return 1;
    SDL_PauseAudioDevice(audio, 0);
    int done = 0, frames = 0;
    Uint32 last = SDL_GetTicks() - 33;
    while (!done) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_QUIT) done = 1;
            else handle(&e);
        }
        /* Single producer: GUI, sequencer and engine share no mutable data
         * with SDL's audio thread. Queue about 23 ms, in 64-frame blocks. */
        int queued = SDL_GetQueuedAudioSize(audio) / sizeof(int16_t);
        while (queued < 1024) {
            int16_t samples[FRAMES];
            audio_block(samples);
            if (SDL_QueueAudio(audio, samples, sizeof samples)) return 1;
            queued += FRAMES;
        }
        Uint32 now = SDL_GetTicks();
        if (now - last >= 32) {
            SDL_Rect dirty = draw(now - last); last = now;
            int stride = cairo_image_surface_get_stride(surface);
            const uint8_t *pixels = cairo_image_surface_get_data(surface) + dirty.y * stride + dirty.x * 4;
            if (SDL_UpdateTexture(texture, &dirty, pixels, stride) || SDL_RenderClear(renderer)
                || SDL_RenderCopy(renderer, texture, NULL, NULL)) return 1;
            SDL_RenderPresent(renderer);
            if (check && ++frames == 10) done = 1;
        }
        SDL_Delay(2);
    }
    SDL_CloseAudioDevice(audio);
    SDL_DestroyTexture(texture);
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    return 0;
}

int main(int argc, char **argv)
{
    int check = argc == 2 && !strcmp(argv[1], "--check");
    int offline = argc == 3 && !strcmp(argv[1], "--preview");
    if (argc != 1 && !offline && !check) {
        fprintf(stderr, "usage: %s [--check | --preview DIR]\n", argv[0]);
        return 2;
    }
    audio_init();
    SCREEN_sinecraft.init(NULL);
    surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, WIDTH, HEIGHT);
    int result = offline ? preview(argv[2]) : run(check);
    if (result) fprintf(stderr, "Sinecraft %s failed: %s\n", offline ? "preview" : "demo", SDL_GetError());
    cairo_surface_destroy(surface);
    SDL_Quit();
    return result;
}
