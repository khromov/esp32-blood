# Blood look and feel, for a 368x448 AMOLED demo

Tags: [S] = read from source or measured on the live site. [I] = my interpretation or proposal. [E] = estimate, not measured on hardware.

Sources: https://blood-lang.org/ (captured 30 Dec 2026) and github.com/anomalyco/blood @ b839a8308eeb89fd80b91df7ec6e0f6852a50275 (branch `dev`), sparse clone in `repo/`. Site source is `repo/site/`, written in Blood.

## 0. In one paragraph

Blood has a strong, specific brand. It is a PRINTED sheet, not a glowing screen: near-black ground, one crimson, worn rubber-stamp labels, halftone and dithered objects, a monospace face, lowercase deadpan copy. Hidden behind it is a loud audiovisual show ("Requiem"): hold the left or right arrow key on the homepage and a synthesised 104 BPM track plays while blood rain, shockwaves, lightning and a shattering screen are drawn in five flat inks. Captured at 368x448 it already looks like the demo we want.

There is no gothic lettering, no drips running down the screen, no neon glow. Do not add them.

## 1. Palette [S]

| Role | Hex | RGB565 (rounded) | Where |
|---|---|---|---|
| Ground | #0a0a0a | 0x0841 | `--bs-ground` (body tag and theme-color use #090909) |
| Crimson (THE red) | #dc1f3a | 0xd907 | `--bs-red`, logo, stamps |
| Crimson hover | #f23652 | 0xe9aa | stamp/logo hover |
| Crimson pressed | #c0182f | 0xb8c6 | stamp active |
| Red text on black | #ff4258 | 0xfa0b | warnings, links |
| Kick flash, level 1 / 2 | #e8324c / #f4475f | - / 0xf24c | stamps on each kick |
| Wine, hero ink | #1c070b | 0x1841 | hero shader WINE |
| Wine dark, show | #1e0308 | 0x2021 | storm shader WINE_D |
| Wine, show | #3d0610 | 0x3822 | storm shader WINE |
| Ember, show | (.97,.36,.25) = about #f75c40 | - | storm shader EMBER |
| Bone | #f4ede4 | 0xf77c | storm shader BONE, highlights |
| Text | #ffffff, headings #f2f2f2 | | |
| Text 2 / 3 | #8a8a8a (#a2a2a2 on narrow screens) / #686868 | 0x8c51 / 0x6b4d | |
| Panel | #131211 | | command box |
| Syntax: keyword / type / string, number / punctuation | #dc1f3a / #a8a195 / #d1bc8c / #686868 | | code |

Drum-machine sprite ramp [S, `ex_ui_art.blood`]: deep #a31429, red #e0213c, coral #f54860, rose #ff9aa8, shine #faf1ec. Its UI greys: win #0c0c0c, bar #131211, line #23211e, control #151413, hover #22201d, text #efeee9, dim #9a958c, ghost #807b72, faint #635f56.

Kawaii mode [S]: night #1d1730, panel #281f40, hot pink #ff5e90, cream #fff3ec, yellow #f6c95e, mint #74dcb4, lilac #b196f5, pink #ff8fb1.

`site/builder/styles.css` holds a different token set (#0b0909, #e01e32). The live homepage does not use it. Ignore it.

## 2. Type [S]

| Face | Use | Licence |
|---|---|---|
| Anton 400 | wordmark only | OFL 1.1, text in repo |
| OpenMono "Kinky" 400/400i/500/700 | all text, code, stamps (700) | OFL 1.1, no Reserved Font Name. Anomaly's face, built on Iosevka |
| OpenMono Cond 500 | section headings, uppercase, +0.04em | same |
| IBM Plex Mono 400/500 | fallback | OFL 1.1, Reserved Font Name "Plex" |
| Fredoka, M PLUS Rounded, JetBrains Mono | kawaii mode only | NO licence text in the repo for these; check upstream |

Measured at a 368 px viewport: gutter 16, content 336 wide. Body 15 px on a 24.75 px line, 9 px cell, so 37 columns. Heading 19.5 px. Code 12.3 px on 20.3. Tabs 15 px uppercase with +0.6 px tracking, 31 px high. Command box padding 18/21, radius 0.

Fonts are woff2. Convert off-device and bake 4-bit alpha atlases for a few sizes [I].

## 3. Logo [S]

Drop (viewBox 354 297.48 316 450.54), a circle of r=158 with tangents to a tip of r=20:

    M 494.75 307.36 A 20 20 0 0 1 529.25 307.36 L 648.24 510 A 158 158 0 1 1 375.76 510 Z

- Lockup = drop + "BLOOD" in Anton caps, both crimson, same height. Gap = 0.2 x cap height.
- At 368 px wide: cap 88, drop 61.7x88 at (16,60), word 245.8x88 at x=95.
- Full outlined vector: `repo/docs/assets/blood.svg`. App icon: `site/favicon.svg` (drop on #0e0e0e, corner radius 224/1024).
- Worn edge: feTurbulence fractalNoise baseFrequency .025/.0325, 2 octaves, seed 3, displacement 1.9 px. On device: bake it, do not compute it.
- The drop is the one pressable thing: dips 1 px and scales to 0.97, then pushes the ink behind it.

## 4. Motifs [S]

See `shots/zoom-print-language.png`.

1. **Stamp.** Bold black (#0a0a0a) uppercase, +0.04em, on crimson with a torn edge. 17 px high at 15 px type, half-cell padding, 2 px radius. Four different edge cuts so neighbours never match (noise .055/.085, seeds 7/19/31/43, displacement 3.4 px).
2. **Worn grain.** Speck texture multiplied over everything at 24%, paper tooth screened at 2.5%. Only visible on the reds.
3. **Halftone solids.** Lit 3D forms printed as small squares on a staggered grid (1.5 px pitch, alternate rows shifted 0.75), square size proportional to sqrt(tone), five-colour ramp. Ball = kick, ring = snare, cymbal = hat, drop = bass. Unlit = small grey ghost.
4. **Dithered bars.** Crimson ordered-dither fill over 45-degree grey hatching for the unfilled part.
5. **Tab underline.** Hairline when off, 3 px torn crimson when on.
6. **Leader lines and crosshairs.** 1.5 px line, one elbow, label at the end.
7. **Grey space engraving.** Moon, airlock, astronaut, vault, clock, turntable, all halftone greys with one red accent.
8. **Glossy blood.** The WebAssembly section's fluid: dithered dark-red body, white-pink specular, small satellites.
9. **Black space.** Everything left-aligned, no cards, no shadows, almost no radii.

### Background algorithms

- **Hero ink** (`ex_hero_ink.blood`): 48x48 grid holding velocity and displacement. Semi-Lagrangian advection, viscosity 9, drag 2.2, relax 0.5. Pointer drags with a Gaussian of radius 0.1. Presses push radially for 0.5 s; up to 6 pulses run 2.5 s. Then a shader warps fractal noise by the field and mixes ground to wine, plus interleaved-gradient-noise (IGN) dither.
- **Fluid** (`ex_finale_ink.blood`): 2,048 particles (1,024 on narrow screens), double-density relaxation with neighbour grid, surface field projected to a 224x104 texture, lit in WebGL2.
- **Storm** (`req_gpu_shaders.blood`): every layer is thresholded to "ink or no ink" with an 8x8 Bayer or IGN screen, in five inks: ground, dark wine, wine, crimson, bone (ember only for heat). Up to 8 rings, 4,000 particles, Voronoi shatter in log-polar space.

## 5. Motion [S]

- Springs by duration and bounce. Site: rolls 0.30 s, digits 0.45 s, bounce 0.16, row stagger 22 ms, tab spotlight 0.18 s.
- `pkg/motion` tokens: SNAP .25/0, SETTLE .30/0, GLIDE .28/0, REFLOW .40/0, MORPH .30/.16, POP .25/.15, SWIFT .20/0, DRIFT .85/0, LEAD .15 with TRAIL .22 (leading and trailing edge of a tab indicator), CAMERA 1.2. Pure Blood, no dependencies, so probably reusable directly.
- CSS curves: (.22,1,.36,1), (.2,.6,.3,1), (.3,.7,.2,1), (.2,.7,.2,1). Colour fades 0.15 to 0.24 s.
- "COPIED" stamp holds 1.38 s.
- Beat response: the thing jumps to its bright state ON the kick and decays over one beat. Never fades in. Drop scales to 1.05.
- Drum pad pop: 1 - 0.55 e^(-t/4.2) cos(0.44 t), t in 16 ms frames. Hit ring: 32 dots, e^(-ms/104).
- At rest, nothing moves except slow ink.

## 6. Voice [S]

Lowercase, short, factual, dry. "a stupidly fast language for building anything." / "a drum machine. tap a drum." / "a bank vault. a locked balance must never decrease. press play." Stamps shout: DOES NOT COMPILE, BOTH OPEN. During the show words are overprinted with BLOOD-GOD, NO-MERCY, NO-GC, ZERO-UNSAFE, PROVED-SAFE. After it: "blood for the blood god...".

Caution [I]: "blood for the blood god" and "skull throne" echo Games Workshop's Warhammer 40,000. For anything public, use the language jokes (NO-GC, ZERO-UNSAFE, PROVED-SAFE) and skip those.

## 7. Sound [S]

- **INFINITE BLOOD** (`site/seq/`): 104 BPM, B Phrygian, 48 kHz stereo, fully synthesised in Blood. 3 lead-in bars + 22, about 58 s. One bar 2.308 s, one 16th 144.2 ms. Score and patterns are plain tables in `ib_song.blood`. Motif (MIDI): 59 62 66 67 66 62 59 54.
- **HEMO ANIME OP** (`site/anime_seq/`): 172 BPM, second run, turns into a dark Phrygian boss fight.
- **Drum machine**: 96 BPM default, range 60 to 180, 8 steps (bit 0 = step 1), rows kick/snare/hat/bass:
  pulse 29 44 D5 89, heartbeat 33 80 44 11, drip 01 10 A4 09, rush 55 44 FF 6B (hex).
  Kick: 138 to 48 Hz sweep, 118 ms, plus a 12 ms brush at 1450 Hz. Snare: 202 Hz tap plus 1950 Hz brush, 68 ms. Hat: 6600 Hz brush, 28 ms. Bass: 73.42 Hz (D2) plus octave, 148 ms; steps D D F F G A G A.
- UI sounds: quiet "paper-press" foley, 20 to 45 ms ticks and presses.
- The full synth has choir, reverb and many voices. I did not measure its cost. Assume it needs a cut-down port or a pre-rendered loop from SD [E].

### Show timeline

| Bars | Phase | Visual |
|---|---|---|
| -3..-1 | lead-in | ink wakes, faint halo round the drop |
| 0..3 | lock-in | fog in wine; the page does not answer beats yet |
| 4..7 | double time | rings off the drop on each kick (two per kick), rain starts, stamps invert, words glitch |
| 8..11 | choir | words lift off and float |
| 12..17 | rain | slanted storm, bigger rings, lightning on snare, redaction bars, screen shudder |
| 18 | freeze | silence, everything dims, droplets hang still |
| 19 | return | everything spirals into the drop, which goes white-hot, cracks spread |
| 20..21 | verdict | screen shatters, then an ink wipe reveals the page |

Mapping: kick = ring + embers + shove; snare = lightning + shudder; bar line = stamp inversion for 0.13 s; massive hit = redaction bar.

## 8. Blood's own UI packages [S]

Three separate looks, none identical to the site:

- **`pkg/ui`** (`Theme.dark`): bg #111113, surface #18181b, border #27272a, text #f4f4f5, muted #a1a1aa, subtle #71717a, accent #dc2626. System sans, radii 4/6/8/12, spacing 4/8/12/16/24/32. Clean, generic dark UI with red switches. See `repo/docs/assets/ui.png`.
- **`pkg/ui/tokens`** (terminal and `pkg/tui`): cool blue-grey, hue 255. #080b0f to #232930, text #dee2e7, accent #e8605b, link #93baed.
- **`pkg/ui/terminal`**: bg #0f1116, cursor #f0525f.

`pkg/ui` has a kit worth mirroring by name: switch, slider, tabs, segments, progress, rolling_number, toast, drawer, dialog, menu, list. Recommendation [I]: site look for the skin, `pkg/ui` for component names and behaviour, `pkg/motion` for springs.

## 9. Translating it to the board

Arithmetic: 164,864 pixels, 329,728 bytes per RGB565 frame, 19.8 MB/s at 60 fps. At 240 MHz one core has 4.0 M cycles per frame: about 24 per pixel, 97 per 2x2 cell, 218 per 3x3 cell. Memory stalls and display transfer come out of that. All cost calls below are [E].

| Effect | Call | How |
|---|---|---|
| Logo, stamps, torn underlines | cheap | baked 1-bit or 4-bit masks, 4 edge cuts, recolour at blit |
| Text | cheap | baked alpha atlas, fixed 9 px cell, dirty rectangles |
| Halftone drum sprites | cheap | bake 5 states per drum, blit |
| Dithered bars, hatching | cheap | 8x8 Bayer table, spans |
| Rings | cheap | midpoint circle for the line; stippled wake only in a band |
| Rain, embers, motes | cheap | 200 to 400 short lines or dots, not 4,000 |
| Kick flash, freeze dim | very cheap | change palette entries, if drawing through a palette |
| Lightning | cheap | recursive midpoint polyline, 3 to 5 frames |
| Fog / hero ink | moderate | scroll 2 baked 128x128 noise tiles at 1/4 resolution, threshold with Bayer |
| 48x48 ink fluid | moderate | 30 Hz, or a smaller grid; tables for exp; bake the noise |
| Metaball blood | moderate | 6 to 12 blobs, field at 1/4 resolution, specular from field gradient, dither up |
| Shatter | precompute | bake the crack map as a cell-id image; move cells by offset |
| Return spiral | precompute | baked polar angle and radius tables plus palette cycling |
| Particle fluid, 1,024+ | drop | use metaballs |
| Live turbulence, Voronoi, 5-octave noise, full-screen alpha blends | drop | |
| Kawaii cloud sky | drop | or one pre-rendered image from SD |

### Banding

Tested on real captured frames (`shots/rgb565-ink-x5.png`: source, truncated, IGN, Bayer; brightened 5x).

- The site's hero ink ramp (#0a0a0a to #1c070b) has only THREE distinct RGB565 steps. Truncated, it goes blotchy and turns brown-green, because green has 6 bits and red and blue have 5.
- Dithering to RGB565 with either 8x8 Bayer or IGN keeps the average colour within about 0.6 of 255 per channel. Both work.
- Black to full crimson has 43 steps, so brighter gradients are much less of a problem.

Rules [I]:
1. Prefer the show's method: flat inks and an ordered screen. No gradient, so no banding.
2. Where a smooth fade is needed, dither before packing to 565. Never truncate.
3. Use true black #000000 as ground on AMOLED (pixels off), not #0a0a0a. This departs from the source.
4. Use the show's wine #3d0610, not the hero's #1c070b, which nearly vanishes at 565.
5. Lock the Bayer pattern to the screen, not to moving objects, or it crawls.

Design suggestion [I]: an 8-bit indexed back buffer (164,864 bytes) with a 256-entry RGB565 palette. The brand needs few colours, it halves memory traffic, and flash, dim and inversion become palette writes. Needs checking against the hardware findings.

## 10. Three concepts [I]

### A. Requiem (a port of the site's own secret)

Pitch: hold the drop, and the sheet bleeds.
Scenes: 1 still sheet with logo and stamps; 2 ink wakes; 3 rings and rain; 4 words lift; 5 storm and lightning; 6 freeze; 7 spiral into the drop; 8 shatter; 9 ink wipe back.
Music: INFINITE BLOOD, cut down. The sequencer is the clock and sends kick, snare, bar and phase to the renderer.
Input: hold to play, release to let it fade, as on the site. Touch adds rings. Tilt sets the wind on rain and the drift of loose words. In the freeze, a clap or blow into the microphone triggers the return.
Shows: text layout, stamps, particle layer, palette effects, scene timeline, transitions.
Risk: most work, least like a GUI.

### B. Beat (a pocket drum machine)

Pitch: the site's `beat.wasm`, in your hand.
Scenes: 1 logo stamps in on four hits; 2 the 4x8 pad grid; 3 mixer page (sliders, meters); 4 sound page (record a hit from the microphone onto a pad); 5 full-screen visualiser.
Music: the four source patterns and voices, editable live, 60 to 180 BPM.
Input: tap pads, drag tempo (rolling digits), swipe pages. Tilt = filter or swing. Microphone = sampler and level meter.
Shows: grid, buttons, tabs, sliders, meters, rolling number, toast stamp, page transitions. Best proof of a reusable engine.
Layout: 8 columns in 336 px is 42 px per pad. Usable but small; 4 columns x 2 pages would be easier to hit.

### C. Vessel (living blood)

Pitch: a drop of blood that hears you.
Scenes: 1 one glossy drop, heartbeat; 2 tilt and it runs, splits and rejoins; 3 loud sound makes it spike and throw satellites; 4 it fills the screen as an ink wipe into a menu; 5 idle clock on black.
Music: slow "heartbeat" pattern; tempo follows how much you disturb it; blobs carry the bass notes.
Input: tilt = gravity, touch = pull or splash, microphone = agitation.
Shows: fields and shaders on the CPU, sensors, menu, sliders, idle mode.
Risk: looks best, but the metaball cost must be proved first.

Recommendation: B as the home screen, with A hidden behind a long press on the drop, exactly like the site. Build order: stamp, text and palette core; then B; then A's rings, rain and freeze; then the shatter. C's drop can replace the boot logo later if it is fast enough.

## 11. Licence

- Repo: MIT, "Copyright (c) 2026 Anomaly". Covers site code, score, shaders and SVGs as far as stated. Keep the notice when porting.
- Fonts: OFL as above. Ship the licence text.
- Logo and name: NO trademark or brand terms found in the repo (searched), on the site or on anoma.ly's front page. MIT does not mention trademarks, so permission to use the name or logo as a brand is not stated. A personal demo is low risk; ask Anomaly (help@anoma.ly) before selling or implying endorsement.
- Mascot stickers and mp3 voice clips: no separate terms found.

## 12. Files

shots/
- show-key-frames.png: four show moments at 368x448
- contact-requiem-368.png: whole first run at 368x448 (every third frame of requiem-368/)
- zoom-print-language.png: halftone, sprite, stamp, bar, enlarged
- contact-368x448.png: normal site at device size (captured at 2x)
- drum-machine.png, finale-fluid.png: concept B and C references
- contact-run2.png: kawaii second run
- contact-desktop.png, hero-1.png, hero-2-press.png
- rgb565-ink-x5.png, rgb565-storm.png: banding tests
site/ (downloaded pages and assets), repo/ (sparse clone), tools/ (my capture scripts)

Not done: nothing was run on the board; no cycle counts measured; the audio was read as source, not listened to.
