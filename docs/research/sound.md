# Sound and reusable packages

Marks: **[ran]** measured here on the Mac, **[read]** from PopkaStudio / HaloWatch source, **[inferred]** estimate or design. Nothing here has run on the board.

## 1. How the existing firmware plays sound on this board [read]

| Topic | What they do |
|---|---|
| Codec | ES8311 (I2C 0x18), slave, MCLK = 256 x fs. One register set covers 16-48 kHz |
| Bus | I2S0, 16-bit stereo with the same sample in both slots (one speaker) |
| Rate | 22,050 Hz, set by the packed music. The first user of the bus fixes the rate; the microphone shares it |
| Buffer | DMA 6 x 256 frames: 70 ms at 22,050 Hz. Sized to survive flash writes that stall code running from flash |
| Task | `halo_audio`, core 0, priority 5, pull model: `fill(buf, n)`. The render helper is also on core 0 at priority 10 and touch at 12, so drawing preempts sound and the 70 ms buffer hides it. Frames: core 1, priority 5 |
| Volume | ES8311 register 0x32, `v * 256 / 100 - 1`. 0 dB is register 0xBF, about v = 75; above that it is digital boost and a full-scale mix will clip. Default 60 |
| Music | IMA ADPCM mono from a flash partition (11 KB/s), or MP3/WAV from SD through a decoder task and a 0.74 s PSRAM ring |
| Microphone | On the 1.8 it is the ES8311's own ADC on GPIO10 (HALO_MIC_ES8311), full duplex on the same port. "Mono" receive still delivers both slots, so pairs are averaged. Once receive starts, MCLK comes from the receive divider, so that channel must never be deleted. No echo cancelling: with music on, the microphone hears the speaker |

Problems they had to work around:
- Pop at power-up: codec on, about 60 ms of zeros, only then the amplifier (GPIO46).
- Hiss: amplifier off after 150 ms of silence.
- Codec analog supply is AXP2101 ALDO1. HaloWatch switches it off after 3 s of silence; it must be on before playing.
- Deleting the audio task from itself hung ESP-IDF's clean-up. Keep one task for ever.
- Turning the microphone on is about 8 ms of I2C on the touch bus: never inside a frame.

## 2. Ways to make the music

| | CPU | Memory | Sync with picture | Changes live |
|---|---|---|---|---|
| Live synth | 11-17% of a core (est.) | ~100 KB of lines, no assets | exact: we know every note before it sounds | yes |
| Tracker + samples | ~3-6% (est.) | 100-500 KB samples | exact note events, levels need metering | partly |
| Pre-rendered ADPCM | <1% (est.) | 16 KB/s at 32 kHz, 1 MB a minute | needs a side track of events made at render time | no |

Best sync: the live synth. The tracker ties on events. Analysing finished audio (FFT) is worst: late and approximate.

### Budget arithmetic
Quarter of one 240 MHz core = 60 M cycles/s = **1875 cycles a sample at 32 kHz, 1250 at 48 kHz**.

- [ran] Blood synth on arm64: 627 instructions a sample ((8,037,037,638 - 4,023,731,390) / 6,400,000), including about 10 of the timing harness.
- [ran] Same inner loop ported by hand to C, `xtensa-esp32s3-elf-gcc -O2`, static count (`xtensa/count.py`): kick 39, filtered bass 58, one PolyBLEP saw 29 (x8), drone filter 15, one FM bell 29 (x3), hat + delay + reverb + master 210. Total **641 instructions a sample**.
- [inferred] At 1.3-2.0 cycles an instruction (float results have latency; not measured): 830-1280 cycles. That is **27-41 M cycles/s at 32 kHz = 11-17% of a core**, or 17-26% at 48 kHz, where the top end breaks the quarter-core budget.
- [inferred] Voices in the quarter core at 2 cycles/instruction, after 500 cycles of kick, effects and master: about 23 saw/FM oscillators or 11 filtered voices at 32 kHz; about 12 or 6 at 48 kHz.
- Not included: whatever the Blood-to-Xtensa route costs over gcc (bounds checks, 64-bit indices).

## 3. Recommended design

- **32 kHz, mono, f32 with u32 phases, 64-sample blocks (2 ms).** Mono because there is one speaker.
- **100 BPM**: a sixteenth is 4800 samples = 75 blocks = 9 frames at 60 Hz. Steps never fall inside a block, and beats fall on whole frames as long as the panel is close to 60 Hz.
- **Voices**: heartbeat kick, saw + square bass, 4-note drone (8 saws), 3 FM bells, noise hat.
- **Effects**: dotted-eighth delay, 4-line reverb, kick ducks everything, soft clip, 30 Hz high-pass.
- **Memory**: `Synth` is 320 bytes; delay 64 KB and reverb 32 KB as f32. Storing the delay as i16 halves it; it is one sequential read and write a sample, so PSRAM should do.
- **Song format**: 16-step strings per part plus an arrangement function. Readable, `const`, no parser.
- **Small speaker**: 62% of this mix's energy is below 150 Hz, which a speaker this size will barely play. The bass needs its harmonics; plan an EQ pass on the board.
- **Hand-over**: the audio task pushes one `Levels` a block (sample index, step, kick, bass, drone, bell, hat, peak) into a 128-entry ring (256 ms) with one atomic u32 head. The frame task reads. No lock; the reader re-checks the head after copying.
- **Latency**: `heard = samples sent by DMA + time since that interrupt`. The frame asks the ring for `heard + display delay`. With DMA of 6 x 128 frames (24 ms) the sound is already rendered about 24 ms ahead, enough to cover roughly one frame of display delay. One constant to tune by eye. The audio clock is the master clock.
- **Priority**: audio above the render helper, unlike Halo, because 24 ms is a much smaller cushion than 70 ms. Code and tables in internal RAM so flash writes cannot stall it.

## 4. Proof on the Mac [ran]

- `pulse-dark-100bpm.wav`: 19.2 s, 32 kHz mono, 8 bars, D phrygian. Peak 0.95, no clipping, no DC. Judged by spectrum and level only: **nobody has listened to it**.
- `pulse/synth.blood` is the device core, `pulse/render.blood` the WAV writer, `pulse/synth_tests.blood` 4 passing tests (one enforces zero heap allocations in `render`). `blood check` is clean; `blood lint` warns that `Meters` is used only by tests.
- The core built for wasm32-unknown-unknown is 9.8 KB with **no imports**, and its output matches the native WAV on all 614,400 samples.

Where Blood got in the way:
1. `@overflow(wrap)` covers one function only. An `@inline(always)` helper called from it still trapped on the first wrapping phase. `blood lint` does point it out. Release builds keep the checks, so on the board a missed one is a crash in the audio task.
2. Indices are `u64`. Free on the Mac; on a 32-bit core it may cost. Not measured.
3. `blood build PKG --emit ir` refuses a library ("expected exactly one build entry"). `--emit cdylib` works.
4. On wasm I could not read the trap reason from the module; running the same code as a native test gave it at once.

## 5. Packages [ran unless marked]

Each was called through an `@export` and built as a wasm32-unknown-unknown cdylib, then run in Node with no host functions. **All seven build and need zero imports.** Sizes are for the few functions the probe used.

| Package | std.sys / threads / GPU | Heap | wasm | Verdict |
|---|---|---|---|---|
| motion | none | none in the probe | 7.6 KB | Use directly. Spring code uses f64 in places, which the S3 does in software |
| color | none | only LUT parsing [read] | 4.0 KB | Use directly, mostly to build tables at start |
| noise | none | none | 5.4 KB | Use directly for tables and small fields, not per pixel |
| math | none | none | 4.1 KB | Use directly |
| audio | `std.sys.Fs` for WAV files only | kernels none; `Studio` grew memory by 1.3 MB | 212 KB | Reuse kernels that take a rate (`CytomicSvf`, `LadderFilter`), `fast_sin01`, `poly_blep`, `Key`, `Groove`. Not `Studio`: 48 kHz constants, stereo, f32 SIMD the S3 lacks. Good for rendering stems on the Mac |
| image | none | heavy, decoders return `Vec` | 751 KB | Mac-side asset conversion |
| ui | native host is C/GPU; layout core needs none | see below | 581 KB | Possible later, too big for a first engine |

### pkg/ui
- **No software renderer** found. **There is a backend interface**: `trait ui.engine.Backend` (`present`, `access`, `fullscreen`, `projects_paint`) in `step.blood`, and `trait ui.engine.TextSystem` for text measuring in `slab/slab.blood`. `ui.Scene.step_with(app, mut backend, text, draw)` runs with no window.
- I implemented a counting `Backend` that calls `ui.engine.encode_gpu`. It produced 3 quads and 3 text runs in bare wasm. `encode_gpu` turns the tree into plain lists: quads, glyph runs, strokes, triangles, images, clips. A software rasteriser would read those.
- Call `FrameBuffers.ensure_for(decl, shown)` before `encode_gpu`, or it traps.
- Cost of a forced full rebuild of a 4-node screen: 40,600 arm64 instructions, 0 heap allocations once warm. Memory grew about 0.9 MB, so PSRAM only.
- Ideas to copy for a small engine: `draw` / `on` / message split, keyed nodes, idle frames that do nothing, `Backend` as the seam between layout and pixels.

Write new: rasteriser, glyph atlas, dirty bands, synth, sequencer, meters.

## 6. Unproven until it runs on the board
Real cycles a sample; Blood's overhead on Xtensa; audio in PSRAM while the display DMA runs; underruns at 24 ms; the display delay constant; the panel's true refresh rate; how the mix sounds on that speaker; microphone level while music plays.
