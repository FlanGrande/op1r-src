# sinecraft · Flan

Six-voice piano, chime and synth for the original OP-1 running op1r 84. Start with all four knobs at zero. The piano's hammer softens into a sustained string tone. Set the volume decay and release on T2.

White brings in a chime; red brings in a slowly swelling synth. With both at maximum, each gets half the mix: a chime strike over a sustained synth. Try the same blend with blue all the way up. Turning white on a held chord follows the age of the notes; only new notes get a fresh strike.

## Play on Linux

From `synth_sdk/`, run `make -C plugins/sinecraft/demo run`. This builds and launches `harness/out/sinecraft/sinecraft-demo`. The build needs a C compiler, Make, pkg-config, SDL2 and Cairo.

- Play the labeled piano keys with the mouse or computer keyboard. `Z` starts the low octave, `Q` the high octave. `←` / `→` transpose. Hold Space for sustain.
- Drag knobs up or right, or scroll over them. Hold Shift for small changes. Double-click to return one knob to zero.
- Enter toggles the four-bar loop. Use ← / → during playback to transpose the next notes. Held notes finish at their original pitch. Esc stops the loop and releases all keys.
- F1–F5 isolate the starting sound and each knob. Values are percentages:

| Patch | Blue | Green | White | Red |
|---|---:|---:|---:|---:|
| F1 Piano | 0 | 0 | 0 | 0 |
| F2 Chime | 0 | 0 | 100 | 0 |
| F3 Fuse | 0 | 100 | 0 | 0 |
| F4 Glitch | 100 | 0 | 0 | 0 |
| F5 Nether | 0 | 0 | 0 | 100 |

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
| Green · Creeper | Filtered fuse hiss with scattered sparks. It fades with the pitched sound. | Green brings the Creeper closer in the Overworld. At the fortress it brings a hovering Blaze closer instead, with twelve orbiting rods and rising smoke. |
| White · Skeleton | A woody mallet tap leads into a shimmering chime. A soft companion octave and two close, stretched double octaves ring out behind the strike. Hard hits bring out the high overtone. | In the Overworld, the moon arcs and an arrow flies from the bow. At the fortress, the Ghast rests with closed eyes at zero. Turn white to open its red eyes and send a growing fireball toward Steve. Both shots stop eight units short. |
| Red · Nether | A sustained synth with a soft onset, three close pitches around the root and two around the octave. Their beating gives the sound movement. | Sky closes into a cavern. Stepped peaks give way to basalt and a fortress, trees to crimson fungi, water to lava. |

At zero, the Creeper stands on the far ledge and the Skeleton holds its bow. The first step of white launches the arrow. Returning white to zero clears the shot immediately.

Particles, character motion, terrain highlights and drifting scenery follow the instrument signal before FX. Motion stops when the voices go quiet, even if the reverb is still ringing.

The piano moves through three stages: felt contact, string bloom and sustain. Play B3 and B4 to hear the octave speak first, then E4 and E5 for a gentler bloom. A soft strike slows the attack and excites fewer upper harmonics. Use a short T2 attack to hear the hammer or mallet; T2 decay and sustain set the piano tail.

For Skeleton, try C4, C5 and C6 with white at maximum and the other knobs at zero. Listen for the same slow rise after the initial tap, then try B in each octave for a quicker, brighter strike. Keep T2 attack short and sustain high to hear the full chime decay.

Across octaves, each key shares the same piano and chime articulation. The oscillator follows the played pitch, while the timbre tables wrap smoothly back to the same profile an octave higher. Nether beats and Skeleton shimmer follow a narrower range of speeds, with detuning limited in the sub-bass. Blue rounds the edges of its steps over a fraction of a cycle. At the top of the keyboard the engine eases back phase modulation and shifts strike energy to modes that still fit in the output band.

Repeat a single key at the same velocity. Each voice cycles through 16 variations in contact hardness and position. These affect the felt attack, upper-string beating and mallet knock while keeping the fundamental in tune.

For sympathetic resonance, hold C4 on the piano, then tap C5 or G4. A shared harmonic swells briefly in the held note. Try B4 instead to hear the difference. The response uses the existing strings and needs no extra voice. In the demo, Space holds the dampers open until you release it.

## Build and check

From `synth_sdk/`:

```sh
python3 pluginkit.py check sinecraft
make -C plugins/sinecraft/demo check previews
```

The SDK check uses ASan and UBSan. Install pycairo or cairocffi for `sinecraft_screen.png`. The SDK's `sinecraft.wav` is a short raw voice test. `previews` renders the same original phrase through each patch, including release, and writes `sinecraft-panel.png`. All previews go to `harness/out/sinecraft/`.

The OP-1 caches the fixed Overworld SVG, including the distant Creeper at green zero. At white zero, `op1_screen_cached_extra` adds the moon and Skeleton. The top of the skull stays live to cover the moving cloud. The cache key uses the first live SVG node, so keep `red_bank`, `rest_creeper` and `rock` last, in that order. Those three stops and the full SVG give the four green/white combinations distinct keys. Turning either knob within its active range reuses the same picture.

Once the Nether's far ledge settles, `green_bank` marks the first live node and the cache captures the stationary cavern and fortress strokes. The bridge, left ridge and left ceiling remain live to cover the lava and ash in the correct order. The desktop demo draws the same geometry directly. After editing static artwork in `sinecraft_screen.c`, regenerate the bundled SVG from `synth_sdk/` before running the checks:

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

The OP-1 build uses `sinecraft_dsp.S`. Desktop builds and Blackfin builds with `-DSC_C_REF` use the C reference. The native code selects steady or gliding pitch once per block. For steady pitch the string and unison pairs multiply their increments once per block. A root-and-octave pass skips the silent third harmonic on clean chimes. Blue's lookup table stores the exact phase offsets for the 32 possible quantizer intervals; it does not approximate the waveform.

From `synth_sdk/`, with the Docker toolchain above and GNU's Blackfin simulator (tested with GDB 14.2):

```sh
BFIN_RUN=/path/to/bfin-elf-run sh plugins/sinecraft/tests/check_bfin.sh
```

This runs a standalone test ELF in the simulator. It compares audio samples, voice scratch, meter and buffer guards across the two builds, including pitch changes, retriggers and a voice returning from silence. Timing rows 0–4 follow F1–F5. Row 5 has all knobs at maximum; row 6 mixes all three timbres with full blue and green. Each reports mean simulated render cycles for six voices early in the note (blocks 20–59) and later (blocks 200–239). These numbers exclude the rest of the firmware and are not hardware CPU measurements.

Code: GPL-3.0-or-later with the OP-1 firmware permission (see repository LICENSE and NOTICE). The instrument synthesizes its sound procedurally. It does not require recordings or external textures.
