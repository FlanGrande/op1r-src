/* Tape services for tool plugins (op1_plugin.h, docs/94), as kennel's kennel/kn_tapesvc.c on R246's tape.
 * Copyright (C) 2026 pcppcp. GPL-3.0-or-later with the OP-1 firmware permission. */
#include "../op1_synth.h"

#define TAPE_STATE    (*(volatile int32_t *)0x018C17D4)
#define TAPE_RUN      (*(volatile int32_t *)0xFF802960)
#define LOOP_ON       (*(volatile uint8_t *)0xFF8029C5)
#define GET_LOOP_IN   ((int32_t (*)(void))0x01A53DA0)
#define GET_LOOP_OUT  ((int32_t (*)(void))0x01A53D88)
#define LOCATE        ((void (*)(int32_t))0x01A55024)
#define HEAP_MALLOC   ((void *(*)(int, uint32_t))0x01AA0318)   /* ADI heap_malloc(heap, size) */
extern volatile uint8_t tm_on;                                 /* tape/tm.c: STEFAN (1) / slot machine (2) */

int op1_tape_stefan(void) { return tm_on != 0; }
int op1_tape_loop_get(int *on, int32_t *in, int32_t *out)
{
    if (in) *in = GET_LOOP_IN();
    if (out) *out = GET_LOOP_OUT();
    if (on) *on = LOOP_ON != 0;
    return LOOP_ON != 0;
}
int op1_tape_pos_set(int32_t samples)
{
    if (samples < 0 || samples > 0xF23FA0) return -1;
    LOCATE(samples);
    return 0;
}
int op1_tape_transport(void)
{
    int s = TAPE_STATE;
    if (TAPE_RUN == 1 || s == 4 || s == 5) return 2;
    if (s == 9 || s == 10) return 1;
    return 0;
}
void *op1_big_alloc(uint32_t size)
{
    uint32_t *p = HEAP_MALLOC(1, (size + 3) & ~3u);
    if (p) for (uint32_t i = 0; i < (size + 3) / 4; i++) p[i] = 0;
    return p;
}

/* disk mode (docs/96): the tape's clip list on the drive as /tape.db, so a computer can copy only the recorded parts
 * of /tape/track_1..4.aif (tools/op1tape.py). CALL @0x019975FA in fat_manager::create_dirs 0x0199742C, its mount
 * branch: the FAT volume is still mounted for the firmware (write_info_file writes /log_files.txt just before), the
 * call (0x01998E74) hands it to USB mass storage. FatFs-like API of src\disk\fat_utils.cpp: 0x01997B60 (path, 1) as
 * write_info_file before its open, open 0x0199B2A8 (FIL[2116], path, 0x13), write 0x0199B8A8 (FIL, buf, n, &bw),
 * close 0x0199BD7C. /tape.db is in the root: sync_after_reboot only follows /synth /drum /album /tape. */
int tdb_export(int a, int b, int c)
{
    static uint32_t fil[2120 / 4], buf[4096 / 4], bw;
    const int fd = ((int (*)(const char *, int, int))0x01A997F4)("/yaffs2/user/tape.db", 0, 0);
    if (fd >= 0) {
        ((void (*)(const char *, int))0x01997B60)("/tape.db", 1);
        if (((int (*)(void *, const char *, int))0x0199B2A8)(fil, "/tape.db", 0x13) == 0) {
            int n;
            while ((n = ((int (*)(int, void *, int))0x01A99C90)(fd, buf, sizeof buf)) > 0)
                ((int (*)(void *, const void *, int, uint32_t *))0x0199B8A8)(fil, buf, n, &bw);
            ((int (*)(void *))0x0199BD7C)(fil);
        }
        ((int (*)(int))0x01A99908)(fd);
    }
    return ((int (*)(int, int, int))0x01998E74)(a, b, c);
}




/* disk mode on Linux (docs/96): smxUSBD's bulk-only executor 0x01A6F06C answers an unsupported SCSI command (Linux's
 * ATA PASS-THROUGH from udisks' SMART probe, SYNCHRONIZE CACHE) with sense ILLEGAL REQUEST / invalid opcode (0x2005 at
 * 0x01DFE348) and -1; its callers then stall the IN pipe and never send the CSW, so the host waits until it resets the
 * device. Here such a command ends normally with CSW status 1 (failed; the host reads the sense with REQUEST SENSE):
 * no data (CSW at once), data in (the requested length of zeros, then the CSW), as smxUSBD does for its own "no
 * medium" answer (status 1, return 0). Every CALL of the executor in the bulk-only state machine 0x01A6FE18. */
int ms_exec_fix(int a, int b, int c)
{
    const int r = ((int (*)(int, int, int))0x01A6F06C)(a, b, c);
    if (r < 0 && *(volatile uint16_t *)0x01DFE348 == 0x2005) {
        uint8_t *buf = *(uint8_t *volatile *)0x01DFE31C;
        const uint32_t n = *(volatile uint32_t *)0x01DFE324;                 /* the transfer buffer's size */
        if (buf) for (uint32_t i = 0; i < n; i++) buf[i] = 0;
        *(volatile uint8_t *)0x01DFE31B = 1;                                  /* CSW status: failed */
        return 0;
    }
    return r;
}
