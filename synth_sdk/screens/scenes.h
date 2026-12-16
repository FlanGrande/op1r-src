/* Scenes (screens/scenes.c, docs/95) */
#ifndef SCENES_H
#define SCENES_H
#include <stdint.h>
#define SCN_N 16
#define SCN_V 59                                  /* 4 vol, 4 pan, 4 aux send, 7 master FX words, 3 EQ bands, 37 sound */
#define SCN_SND 22                                /* first sound value (scenes.c snd[]) */
extern uint8_t scn[SCN_N][SCN_V], scn_a, scn_b, scn_open, scn_held;
extern int16_t scn_f;
void scn_hold(int which, int pressed);
int  scn_edit(int i, int knob, int delta);
int  scn_norm_live(int i);
int  scn_show(int i, int32_t *v);
void scn_apply(void);
void scn_popup(int open);
void scn_fader(int delta, int fine);            /* fine (Shift): 0.5 % steps, else 2 % */
void scn_pick(int which, int delta);
void scn_clear(int which);
void scn_cc(int v);                               /* MIDI CC 119: the crossfader 0..127, popup shown or not */
void scn_clip(int s, int op);
void scn_select(int which, int s);                /* MIDI CC 85 / 86: scene A / B = s (0..15), the fader applied */                     /* scene s: 0 copy, 1 paste, 2 cut (copy + clear) */
int  scn_locks(int s);
void scn_load(void);
void scn_flush(void);
/* the values: firmware (scenes.c) or the host test */
int  scn_range(int i, int32_t *mn, int32_t *mx);
int32_t scn_read(int i);
void scn_write(int i, int32_t v);
void scn_wrote(void);
#endif
