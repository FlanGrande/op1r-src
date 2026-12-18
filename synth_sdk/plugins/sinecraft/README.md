# sinecraft · Flan

Six-voice felt pad and xylophone for the original OP-1 running op1r 84. Start with all four knobs at zero. Play the same chord at zero, half and full white to hear the attack sharpen and the sustain disappear. Turn white while holding a chord: only new notes get a fresh mallet strike.

## Play on Linux

From `synth_sdk/`, run `make -C plugins/sinecraft/demo run`. This builds and launches `harness/out/sinecraft/sinecraft-demo`. The build needs a C compiler, Make, pkg-config, SDL2 and Cairo.

- Play the labeled piano keys with the mouse or computer keyboard. `Z` starts the low octave, `Q` the high octave. `←` / `→` transpose. Hold Space for sustain.
- Drag knobs up or right, or scroll over them. Hold Shift for small changes. Double-click to return one knob to zero.
- Enter toggles the four-bar loop. Play over it, change patches, or turn knobs during playback. Esc stops the loop and releases all keys.
- F1–F5 recall the demo's quick patches. Use these approximate percentages to dial them in on the OP-1:

| Patch | Blue | Green | White | Red |
|---|---:|---:|---:|---:|
| F1 Spawn | 0 | 0 | 0 | 0 |
| F2 Xylo | 0 | 0 | 100 | 0 |
| F3 Fuse | 0 | 79 | 13 | 5 |
| F4 Glitch | 92 | 0 | 36 | 7 |
| F5 Nether | 72 | 93 | 73 | 100 |

The demo runs the plugin's actual C voice and drawing callbacks. Cairo renders the OP-1 line commands at 2×. The desktop host supplies a six-voice allocator, short attack, full sustain, exponential release and 2:1 downsampling. The OP-1 supplies its own T2 envelope, mixer and effects, so loudness, tails and raster edges can differ.

## Play on the OP-1

1. Back up sounds and tape before testing a new native plugin. Connect the OP-1 running op1r 84 over USB MIDI. In Chrome or Edge, open the [web patcher](https://pcppcp.github.io/op1r/web/) and click **Connect OP-1** first.
2. Use **Own plugin files** to select `synth_sdk/build/plugins/sinecraft.op1p`. Check that `sinecraft` and all installed plugins you want to keep are ticked. Unticking installed plugins removes them.
3. Click **Update synths and effects**. T1 confirms and restarts; T2 cancels. No firmware image is required.
4. Select **Synth → Shift + T1 → sinecraft**. Try a polyphonic slot with a short T2 attack, high sustain and a release of about 1–2 seconds. For a soft wash, try T3 `reverb` with time 60%, tone 40%, diffusion 75%, mix 20%. Use less mix for distinct mallet attacks.

T1 is entirely visual. Shift stays on the normal engine control path; no alternate pages or encoder press modes are assigned.

| Control | Sound | Display |
|---|---|---|
| Blue · Herobrine | Stepped phase modulation adds digital harmonics. Past halfway the steps get coarser and the sound blends into 4-bit crunch. | Blue irises bleach white, then the portrait breaks into strips. |
| Green · Creeper | Filtered fuse hiss with scattered sparks. It fades with the pitched sound. | The Creeper grows smoothly as it approaches from the left ridge. |
| White · Skeleton | Crossfades from the felt pad to a wooden xylophone. Harder hits bring out a brief knock. The 3× overtone fades faster than the root. At full white the bar dies away even with the key held. | The square moon arcs across the Overworld. The arrow grows as it flies straight from the bow, stopping eight units short of Steve. |
| Red · Nether | Two low-pass stages darken the pitched sound. The Creeper hiss bypasses both. | Sky closes into a cavern. Stepped peaks give way to basalt and a fortress, trees to crimson fungi, water to lava. |

Particles, character motion, terrain highlights and drifting scenery follow the instrument signal before FX. Motion stops when the voices go quiet, even if the reverb is still ringing.

## Build and check

From `synth_sdk/`:

```sh
python3 pluginkit.py check sinecraft
make -C plugins/sinecraft/demo check previews
```

The SDK check uses ASan and UBSan. Install pycairo or cairocffi for `sinecraft_screen.png`. The SDK's `sinecraft.wav` is a short raw voice test. `previews` renders the same original phrase through each patch, including release, and writes `sinecraft-panel.png`. All previews go to `harness/out/sinecraft/`.

The OP-1 uses SVG layers for stationary scenery and draws moving parts over them. Only the fixed Overworld palette uses the whole-picture cache. The desktop demo draws the same geometry directly. After editing static artwork in `sinecraft_screen.c`, regenerate the bundled SVG from `synth_sdk/` before running the checks:

```sh
mkdir -p harness/build
cc -O2 -DOP1_HOST -I. plugins/sinecraft/gen_svg.c -lm -o harness/build/sinecraft-art
harness/build/sinecraft-art plugins/sinecraft/sinecraft.svg
```

For the hardware build, build the `bfin-elf-toolchain` image once with `docker build -t bfin-elf-toolchain ../toolchain`. Use a Python environment with `pyelftools` installed:

```sh
python3 make_plugin.py sinecraft
python3 plugins/sinecraft/tests/check_svg.py build/plugins/sinecraft.op1p
cc -I. -Iplugload harness/op1p_test.c plugload/op1p_load.c -o build/sinecraft-loader-test
build/sinecraft-loader-test build/plugins/sinecraft.op1p
```

The SVG check enforces R246's limit of four fractional digits on the generated geometry and verifies the plugin contains the checked artwork. Desktop SVG rendering does not enforce this limit. The loader check exercises relocation and file integrity. On hardware, check six held notes with T3 enabled, CPU load (clock → T1), fine turns and preset recall. If a plugin prevents boot, power on holding Help alone to skip plugins, then remove it over USB.

### Native DSP regression test

The OP-1 build uses `sinecraft_dsp.S`. Desktop builds and Blackfin builds with `-DSC_C_REF` use the C reference. The native code selects steady or gliding pitch once per block. Blue's lookup table stores the exact phase offsets for the 32 possible quantizer intervals; it does not approximate the waveform.

From `synth_sdk/`, with the Docker toolchain above and GNU's Blackfin simulator (tested with GDB 14.2):

```sh
BFIN_RUN=/path/to/bfin-elf-run sh plugins/sinecraft/tests/check_bfin.sh
```

This runs a standalone test ELF in the simulator. It compares audio samples, voice scratch, meter and buffer guards across the two builds, including pitch changes, retriggers and a bar returning from silence. Timing rows 0–5 are Spawn, Xylo, Fuse, Glitch, Nether and all knobs at maximum. Each reports mean simulated render cycles for six voices during the strike (blocks 20–59) and after the impact has faded (blocks 200–239). These numbers exclude the rest of the firmware and are not hardware CPU measurements.

Code: GPL-3.0-or-later with the OP-1 firmware permission (see repository LICENSE and NOTICE). The instrument synthesizes its sound procedurally. It does not require recordings or external textures.
