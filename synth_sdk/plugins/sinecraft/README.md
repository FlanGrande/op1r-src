# sinecraft · Flan

Six-voice felt pad and celesta for the original OP-1 running op1r 84. The opening sound is all four knobs at zero. Hold a chord, bring up white slowly, then play the same chord again: only the new notes get a fresh mallet strike.

## Play on Linux

From `synth_sdk/`, run `make -C plugins/sinecraft/demo run`. This builds and launches `harness/out/sinecraft/sinecraft-demo`. The build needs a C compiler, Make, pkg-config, SDL2 and Cairo.

- Play the labeled piano keys with the mouse or computer keyboard. `Z` starts the low octave, `Q` the high octave. `←` / `→` transpose. Hold Space for sustain.
- Drag knobs up or right, or scroll over them. Hold Shift for small changes. Double-click to return one knob to zero.
- Enter toggles the four-bar loop. Play over it, change patches, or turn knobs during playback. Esc stops the loop and releases all keys.
- F1–F5 recall the demo's quick patches. Use these approximate percentages to dial them in on the OP-1:

| Patch | Blue | Green | White | Red |
|---|---:|---:|---:|---:|
| F1 Spawn | 0 | 0 | 0 | 0 |
| F2 Glass | 0 | 0 | 100 | 0 |
| F3 Fuse | 0 | 79 | 13 | 5 |
| F4 Glitch | 92 | 0 | 36 | 7 |
| F5 Nether | 72 | 93 | 73 | 100 |

The demo runs the plugin's actual C voice and drawing callbacks. Cairo renders the OP-1 line commands at 2×. The desktop host supplies a six-voice allocator, short attack, full sustain, exponential release and 2:1 downsampling. The OP-1 supplies its own T2 envelope, mixer and effects, so loudness, tails and raster edges can differ.

## Play on the OP-1

1. Back up sounds and tape before testing a new native plugin. Connect the OP-1 running op1r 84 over USB MIDI. In Chrome or Edge, open the [web patcher](https://pcppcp.github.io/op1r/web/) and click **Connect OP-1** first.
2. Use **Own plugin files** to select `synth_sdk/build/plugins/sinecraft.op1p`. Check that `sinecraft` and all installed plugins you want to keep are ticked. Unticking installed plugins removes them.
3. Click **Update synths and effects**. T1 confirms and restarts; T2 cancels. No firmware image is required.
4. Select **Synth → Shift + T1 → sinecraft**. Try a polyphonic slot with a short T2 attack, high sustain and a release of about 1–2 seconds. For a soft wash, try T3 `reverb` with time 60%, tone 40%, diffusion 75%, mix 20%. Use less mix for distinct bell attacks.

T1 is entirely visual. Shift stays on the normal engine control path; no alternate pages or encoder press modes are assigned.

| Control | Sound | Display |
|---|---|---|
| Blue · Herobrine | Stepped phase modulation adds digital harmonics. Past halfway the steps get coarser and the sound blends into 4-bit crunch. | Blue irises bleach white, then the portrait breaks into strips. |
| Green · Creeper | Filtered fuse hiss with scattered sparks. It fades with the pitched sound. | The Creeper grows smoothly as it approaches from the left ridge. |
| White · Skeleton | The unison pad becomes a struck chime. Past halfway its stretched 4.0625× overtone grows stronger and an 8.125× overtone adds sparkle. Harder strikes sound brighter. | The square moon arcs across the Overworld. The arrow grows as it flies straight from the bow, stopping eight units short of Steve. |
| Red · Nether | Two low-pass stages darken the pitched sound. The Creeper hiss bypasses both. | Sky closes into a cavern. Stepped peaks give way to basalt and a fortress, trees to crimson fungi, water to lava. |

Particles, character motion, terrain highlights and drifting scenery follow the instrument signal before FX. Motion stops when the voices go quiet, even if the reverb is still ringing.

## Build and check

From `synth_sdk/`:

```sh
python3 pluginkit.py check sinecraft
make -C plugins/sinecraft/demo check previews
```

The SDK check uses ASan and UBSan. Install pycairo or cairocffi for `sinecraft_screen.png`. The SDK's `sinecraft.wav` is a short raw voice test. `previews` renders the same original phrase through each patch, including release, and writes `sinecraft-panel.png`. All previews go to `harness/out/sinecraft/`.

For the hardware build, build the `bfin-elf-toolchain` image once with `docker build -t bfin-elf-toolchain ../toolchain`. Use a Python environment with `pyelftools` installed:

```sh
python3 make_plugin.py sinecraft
cc -I. -Iplugload harness/op1p_test.c plugload/op1p_load.c -o build/sinecraft-loader-test
build/sinecraft-loader-test build/plugins/sinecraft.op1p
```

The loader check exercises relocation and file integrity. On hardware, check six held notes with T3 enabled, CPU load (clock → T1), fine turns and preset recall. If a plugin prevents boot, power on holding Help alone to skip plugins, then remove it over USB.

Code: GPL-3.0-or-later with the OP-1 firmware permission (see repository LICENSE and NOTICE). The instrument synthesizes its sound procedurally. It does not require recordings or external textures.
