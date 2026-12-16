#!/usr/bin/env python3
"""op1tape: back up the OP-1 tape quickly over disk mode (docs/96). PoC: backup only.

The tape lives in the disk-mode drive as /tape/track_1..4.aif (AIFC 'sowt', 16-bit mono, 44.1 kHz, 6:00 each);
op1r puts the tape's clip list there as /tape.db (SQLite: clips(id, ch, start, stop), tape(loop, loop_in, loop_out,
pos, track)). Only the recorded parts are read, so a backup takes as long as the audio on the tape, not 4 x 6 min.

    op1tape.py backup DRIVE OUT_DIR [--full] [--midi PORT [--ch N]]
                                    DRIVE: the mounted OP-1 drive (any OS), or a FAT image file
                                    (/yaffs2/user/tape_c.raw, e.g. from an emulator NAND) for tests
    op1tape.py disk --midi PORT [--ch N]        only switch the OP-1 to disk mode

--midi: the script switches the OP-1 to disk mode itself (COM = Shift + the album key, then T3 DISK) with op1r's key
CCs (docs/60: CC = key code + 5 on the keys channel, default = the OP-1's MIDI channel, --ch, 1..16), then waits for
DRIVE to appear. PORT: a MIDI output name (needs the Python package mido + python-rtmidi; macOS / Windows / Linux), a
raw Linux device (/dev/snd/midiC2D0) or usbip:HOST:PORT (the emulator).
OUT_DIR: tape.json (clips, positions, loop), clips/clip_<id>_track<n>.wav; --full also renders track_1..4.wav
(the clips at their places, silence between) on the computer.
"""
import argparse, json, os, sqlite3, struct, sys, tempfile, wave

RATE, TRACK_FRAMES = 44100, 0xF28000


class Fat16Image:
    """Read-only FAT16 image (the OP-1's disk-mode volume) for tests without a mounted drive."""
    def __init__(self, path):
        self.f = open(path, 'rb')
        b = self.f.read(512)
        bps, spc, res, nf, rootn, _, _, spf = struct.unpack_from('<HBHBHHBH', b, 11)
        assert b[510:512] == b'\x55\xaa' and bps == 512, 'not a FAT16 image'
        self.fat_off, self.cl = res * bps, spc * bps
        self.root_off = self.fat_off + nf * spf * bps
        self.root_len, self.data_off = rootn * 32, self.root_off + rootn * 32
        self.f.seek(self.fat_off)
        self.fat = struct.unpack('<%dH' % (spf * bps // 2), self.f.read(spf * bps))

    def _chain(self, c):
        while 2 <= c < 0xFFF8:
            yield c
            c = self.fat[c]

    def _dir(self, data):
        for i in range(0, len(data), 32):
            e = data[i:i + 32]
            if e[0] == 0:
                break
            if e[0] == 0xE5 or e[11] == 0x0F:
                continue
            name = e[:8].decode('latin1').strip().lower()
            ext = e[8:11].decode('latin1').strip().lower()
            yield (name + '.' + ext if ext else name), e[11], struct.unpack_from('<H', e, 26)[0], struct.unpack_from('<I', e, 28)[0]

    def _entry(self, path):
        self.f.seek(self.root_off)
        data = self.f.read(self.root_len)
        parts = path.strip('/').lower().split('/')
        for k, p in enumerate(parts):
            hit = [x for x in self._dir(data) if x[0] == p]
            if not hit:
                raise FileNotFoundError(path)
            if k == len(parts) - 1:
                return hit[0]
            data = b''.join(self._read_cl(c) for c in self._chain(hit[0][2]))

    def _read_cl(self, c):
        self.f.seek(self.data_off + (c - 2) * self.cl)
        return self.f.read(self.cl)

    def read(self, path, off=0, n=None):
        """Bytes off .. off + n of a file (its clusters are contiguous on the OP-1: a seek, as on a drive)."""
        _, _, c, size = self._entry(path)
        n = size - off if n is None else min(n, size - off)
        out, cl_i, pos = bytearray(), off // self.cl, off % self.cl
        chain = list(self._chain(c))
        while len(out) < n:
            blk = self._read_cl(chain[cl_i])[pos:]
            out += blk[:n - len(out)]
            cl_i, pos = cl_i + 1, 0
        return bytes(out)


class Drive:
    """The mounted drive: plain files."""
    def __init__(self, root):
        self.root = root

    def read(self, path, off=0, n=None):
        with open(os.path.join(self.root, *path.strip('/').split('/')), 'rb') as f:
            f.seek(off)
            return f.read() if n is None else f.read(n)


def ssnd_offset(src, path):
    """File offset of the first sample of an AIFC (FORM ... SSND: data after its offset / block size words)."""
    head = src.read(path, 0, 4096)
    assert head[:4] == b'FORM' and head[8:12] in (b'AIFC', b'AIFF'), path
    i = 12
    while i + 8 <= len(head):
        cid, size = head[i:i + 4], struct.unpack('>I', head[i + 4:i + 8])[0]
        if cid == b'SSND':
            return i + 16 + struct.unpack('>I', head[i + 8:i + 12])[0]
        if cid == b'COMM':
            ch, frames, bits = struct.unpack('>hIh', head[i + 8:i + 16])
            assert ch == 1 and bits == 16, 'unexpected format %s' % path
            assert head[i + 26:i + 30] in (b'sowt', b''), 'unexpected compression %s' % head[i + 26:i + 30]
        i += 8 + size + (size & 1)
    raise ValueError('no SSND in ' + path)


def write_wav(path, frames_le16):
    with wave.open(path, 'wb') as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(RATE)
        w.writeframes(frames_le16)


def backup(drive, out, full):
    src = Fat16Image(drive) if os.path.isfile(drive) else Drive(drive)
    with tempfile.NamedTemporaryFile(suffix='.db', delete=False) as t:
        t.write(src.read('/tape.db'))
    db = sqlite3.connect(t.name)
    clips = db.execute('select id, ch, start, stop from clips order by ch, start').fetchall()
    tape = db.execute('select loop, loop_in, loop_out, pos, track from tape').fetchone()
    db.close(); os.unlink(t.name)
    os.makedirs(os.path.join(out, 'clips'), exist_ok=True)
    base, meta, total = {}, [], 0
    for cid, ch, start, stop in clips:
        path = '/tape/track_%d.aif' % (ch + 1)
        if path not in base:
            base[path] = ssnd_offset(src, path)
        data = src.read(path, base[path] + 2 * start, 2 * (stop - start))
        name = 'clip_%03d_track%d.wav' % (cid, ch + 1)
        write_wav(os.path.join(out, 'clips', name), data)
        meta.append({'id': cid, 'track': ch + 1, 'start': start, 'stop': stop, 'file': 'clips/' + name})
        total += len(data)
    keys = ('loop', 'loop_in', 'loop_out', 'pos', 'track')
    json.dump({'format': 'op1tape 1', 'rate': RATE, 'track_frames': TRACK_FRAMES, 'clips': meta,
               'tape': dict(zip(keys, tape)) if tape else {}}, open(os.path.join(out, 'tape.json'), 'w'), indent=1)
    print('%d clips, %.1f MB read (the whole tape: %.1f MB)' % (len(meta), total / 1e6, 4 * 2 * TRACK_FRAMES / 1e6))
    if full:
        for tr in range(1, 5):
            mine = [m for m in meta if m['track'] == tr]
            end = max([m['stop'] for m in mine], default=0)
            buf = bytearray(2 * end)
            for m in mine:
                with wave.open(os.path.join(out, m['file'])) as w:
                    buf[2 * m['start']:2 * m['stop']] = w.readframes(m['stop'] - m['start'])
            write_wav(os.path.join(out, 'track_%d.wav' % tr), bytes(buf))
        print('track_1..4.wav written (up to each track\'s last clip)')


KEY_SHIFT, KEY_ALBUM, KEY_T3 = 0x26, 0x2C, 0x08


def midi_out(port):
    """a send(bytes) function for PORT"""
    if port.startswith('usbip:'):
        sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
        from usbip_midi import UsbipMidi, EP_OUT
        u = UsbipMidi(port[6:])
        def send(b):                                              # one USB-MIDI channel event (CIN = status >> 4)
            q = u._submit(EP_OUT, 0, 4, data=bytes([b[0] >> 4, *b])); u.dirs[q] = False
            while True:
                seq, _, d = u._ret()
                if seq == q: return
                u._other(seq, _, d)
        return send
    if port.startswith('/dev/'):
        fd = os.open(port, os.O_WRONLY)
        return lambda m: os.write(fd, m)
    import mido                                                   # (optional: only for named ports)
    names = mido.get_output_names()
    hit = [n for n in names if port.lower() in n.lower()]
    if not hit:
        sys.exit('no MIDI output matching %r; outputs: %s' % (port, ', '.join(names) or 'none'))
    out = mido.open_output(hit[0])
    return lambda m: out.send(mido.Message.from_bytes(list(m)))


def disk_mode(port, ch):
    """COM (Shift + album key), then T3 = DISK, as key presses over op1r's key CCs"""
    import time
    send = midi_out(port)
    def key(code, down):
        send(bytes([0xB0 | (ch - 1), code + 5, 127 if down else 0])); time.sleep(0.08)
    key(KEY_SHIFT, 1); key(KEY_ALBUM, 1); key(KEY_ALBUM, 0); key(KEY_SHIFT, 0)
    time.sleep(2.0)                                               # the COM page opens
    key(KEY_T3, 1); key(KEY_T3, 0)
    print('disk mode requested (the OP-1 leaves MIDI now)')


def wait_drive(drive, timeout=90):
    import time
    end = time.time() + timeout
    while not os.path.exists(os.path.join(drive, 'tape.db')):
        if time.time() > end:
            sys.exit('the drive did not appear at %s within %d s (mount it, then run without --midi)' % (drive, timeout))
        time.sleep(1)
    time.sleep(1)


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sp = p.add_subparsers(dest='cmd', required=True)
    b = sp.add_parser('backup')
    b.add_argument('drive'); b.add_argument('out'); b.add_argument('--full', action='store_true')
    d = sp.add_parser('disk')
    for x in (b, d):
        x.add_argument('--midi', help='switch the OP-1 to disk mode first (MIDI output name, /dev/snd/midiCxDy, usbip:H:P)')
        x.add_argument('--ch', type=int, default=1, help='op1r keys channel (1..16, default 1)')
    a = p.parse_args()
    if a.midi:
        disk_mode(a.midi, a.ch)
    if a.cmd == 'backup':
        if a.midi and not os.path.isfile(a.drive):
            wait_drive(a.drive)
        backup(a.drive, a.out, a.full)


if __name__ == '__main__':
    main()
