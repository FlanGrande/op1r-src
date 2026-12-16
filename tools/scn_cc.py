#!/usr/bin/env python3
"""Scenes crossfader over MIDI CC 119 (docs/95). The OP-1's params channel must be on (COM -> OP-1, Shift + white).

  scn_cc.py --port /dev/snd/midiC2D0 --ch 1 64          set the fader to 64
  scn_cc.py --port /dev/snd/midiC2D0 --ch 1 sweep 4     0 -> 127 -> 0 in 4 s (default 2 s)
  scn_cc.py --ch 1 a 3                                  scene A = 3 (CC 85; B: CC 86), 1..16
"""
import argparse, time

CC = 119


def msg(ch, v, cc=CC):
    return bytes([0xB0 | (ch - 1), cc, max(0, min(127, v))])


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--port', default='/dev/snd/midiC2D0')
    p.add_argument('--ch', type=int, default=1, help='params channel 1..16')
    p.add_argument('what', help='value 0..127, "sweep", or "a" / "b" (then the scene 1..16)')
    p.add_argument('secs', nargs='?', type=float, default=2.0, help='sweep: seconds for 0 -> 127 -> 0')
    a = p.parse_args()
    assert 1 <= a.ch <= 16, 'channel 1..16'
    with open(a.port, 'wb', buffering=0) as f:
        if a.what in ('a', 'b'):
            n = int(a.secs)
            assert 1 <= n <= 16, 'scene 1..16'
            f.write(msg(a.ch, (n - 1) * 8 + 4, 85 if a.what == 'a' else 86))
            return
        if a.what != 'sweep':
            f.write(msg(a.ch, int(a.what)))
            return
        vals = list(range(128)) + list(range(126, -1, -1))
        dt = a.secs / len(vals)
        for v in vals:
            f.write(msg(a.ch, v))
            time.sleep(dt)


if __name__ == '__main__':
    main()
