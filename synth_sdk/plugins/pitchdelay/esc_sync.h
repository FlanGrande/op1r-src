/* Tempo sync of ESC_CODE's Delay Trio 1.1.0 (shared/delay_sync.h, GPL-3.0-or-later): 19 divisions, 96 ticks a beat,
 * the same order as TILT, here short -> long. op1r: blue is an OP1_PRESS_EXTEND knob: turned up past 1 s it steps
 * page word 5 through the divisions (0 = milliseconds, so a sound keeps both times); the beat from op1_beat_clock. */
#ifndef ESC_SYNC_H
#define ESC_SYNC_H
#define ESC_NSYNC 19
static const unsigned short esc_sync_ticks[ESC_NSYNC] = {
    12, 16, 18, 24, 32, 36, 48, 64, 72, 96, 128, 144, 192, 256, 288, 384, 512, 576, 768 };
static const char *const esc_sync_name[ESC_NSYNC] = {
    "1/32", "1/32t", "1/32d", "1/16", "1/16t", "1/16d", "1/8", "1/8t", "1/8d", "1/4",
    "1/4t", "1/4d", "1/2", "1/2t", "1/2d", "1/1", "1/1t", "1/1d", "2/1" };
static inline int esc_sync_step(const int16_t *p) { return p[5] < 0 ? 0 : p[5] > ESC_NSYNC ? ESC_NSYNC : p[5]; }   /* 0: ms */
static inline int esc_sync_samples(int step, int ms_samples)   /* once per block */
{
    if (!step) return ms_samples;
    op1_beat_t c; op1_beat_clock(&c);
    const int32_t beat = c.len > 0 ? c.len >> 14 : 22050;    /* no clock yet: 120 BPM */
    const int32_t s = (int32_t)(((int64_t)beat * esc_sync_ticks[step - 1] + 48) / 96);
    return s < 44 ? 44 : s > 44100 ? 44100 : (int)s;
}
#endif
