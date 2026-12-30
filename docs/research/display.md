# How PopkaStudio / HaloWatch reach the panel's full rate on the ESP32-S3-Touch-AMOLED-1.8

Tags: **[M]** measured by those projects (value in their logs, commits or comments), **[D]** documented (datasheet, SDK header, README),
**[C]** read in code, **[E]** my own estimate. I ran nothing on the board.

Paths, all under the folder that holds this repository:
- PD, PF, PT = PopkaStudio/lib/Halo/src/ports/s3_amoled175/{halo_display,halo_frame,halo_touch}.cpp; PB = board.h, PS = halo_s3.h there
- HD, HF, HT, HI = HaloWatch/libraries/Halo/src/{halo_display,halo_frame,halo_touch}.cpp, halo_internal.h (same design, English comments, both revisions)
- DR = PopkaStudio/lib/Halo/src/halo_draw.cpp; FW = PopkaStudio/firmware/PopkaWatch
- RV = esp32-pharmacy-rave-visualizer/PharmacyRave; LAB = PopkaStudio/build/power-lab (measurements on a real 1.8 V2)
- DS = CO5300 datasheet V0.01, LAB/data/co5300/Co5300_Datasheet.pdf (my text extract: /tmp/esp32-blood-research/display/work/co5300.txt)

## 1. Panel

Revisions [C HI:35-40, HT:356-368; D HaloWatch/README.md "Two revisions"]

| | V1 | V2 |
|---|---|---|
| Panel | SH8601 | CO5300 |
| First column (x offset) | 0 | 16 |
| Touch | FT3168 at 0x38 | CST820 at 0x15 |
| Bus | capped at 40 MHz (HF:729-731) | 80 MHz |
| Tested | never by either project | yes |

Same pins. Told apart by which touch address answers after reset. PopkaStudio's 1.8 port is V2 only (PS:42-78).

Pins [C PS:49-78]: SD0-3 = 4,5,6,7; SCLK 11; CS 12 (driven by hand); TE 13; I2C SDA 15, SCL 14; touch INT 21; BOOT 0.
Panel reset, panel power, touch reset and SD CS are on a TCA9554 at 0x20: EXIO0 LCD_RST, EXIO1 LCD power, EXIO2 TP_RST, EXIO7 SD_CS.
So I2C must work before the panel can start. These are not the SPI2 IO_MUX pins: they go through the GPIO matrix, fine for output at 80 MHz [C PD:585 GPIO_PINS flag].

Expander sequence [C HT:349-355]: reg 0x01=0x80 (levels first), 0x03=0x78 (directions), 20 ms, 0x01=0x87, 150 ms.

Init [C HD:467-479, 516-519], commands at 40 MHz:
`01` +80 ms, `11` +120 ms, `FE 00`, `C4 80`, `3A 55`, `53 20`, `63 FF`, `36 00`, `20`; fill GRAM black; `29`, `51 <brightness>`, `58 00`, `35 00` (TE on, vblank only).
PopkaStudio omits `01` and relies on the hardware reset (PD:596-615). After Sleep Out (`11`) the panel reloads defaults: send all of it again (HD:275-291, PD:385-393 [M]: TE stayed off without it).

Wire format [C HD:10-17; D DS p.20-21]:
- command: 1 line, `02`, `00 cmd 00`, data
- pixels: header on 1 line `32`, `00 3C 00` (write continue), data on 4 lines
- RGB565, high byte first, so pixels are kept byte-swapped in memory (`HALO_PX`, PB:103)
- window: 2A (columns + offset), 2B (rows), 2C

Alignment [D DS p.159, 161]: start column/row even and size even. Code: x0 & ~1, x1 | 1 (PF:570).
The window is always opened down to the last row, so a following band with the same columns needs no window commands (PD:325-341).

**Trap on the 1.8 [M commit ae7291d; C PB:153-160, PF:573-578]:** the panel misdraws the first column of a window that starts inside a row. Every window must start at x=0 of the screen. HaloWatch lacks this fix.
(DS p.6 says the GRAM is behind a compression block; that may be why [E].)

## 2. Transport

- SPI2 on APB 80 MHz; the S3 offers only APB or XTAL as SPI source [D soc/esp32s3 clk_tree_defs.h:350], so 80, 40, 26.7 MHz: nothing between 40 and 80.
- DS p.107: minimum write cycle 20 ns = **50 MHz maximum**. 80 MHz is out of spec. It has worked on the V2 boards tried [M]; not guaranteed.
- ESP-IDF's driver is used only at start. It performs one transfer of each kind; the resulting SPI registers (ctrl,user,user1,user2,misc) are copied ("shapes", HD:36-40, 413-432), the bus is acquired forever (HD:514), and from then on IRAM code writes registers itself.
- GDMA: 3 descriptors of up to 4092 B a band (HD:104-130). Channel found by scanning peri_sel for SPI2 (HD:505-506).
- Queue depth = number of buffers (2-4, default 3). ISR on GDMA TX_TOTAL_EOF: wait for SPI done (~2 us), CS high, start next job, give a counting semaphore (HD:132-160).
- One SPI transaction is at most 2^18 bits = 32 KB [D spi_ll.h:44], i.e. 44 full rows. A frame cannot be one transaction.
- With Wi-Fi receiving, DMA starves 5-10 times a second (SPI FIFO of 64 B empties in 1.6 us) and TOTAL_EOF never comes. Fix: 1 ms watchdog, reset, resend the same band with its window (PD:187-244) [M]. Without Wi-Fi: 0.

## 3. Frame loop (PF:480-836, HF:350-560)

Buffers: 3 x 368x16x2 = 11,776 B, internal DMA RAM, 16-byte aligned. **No framebuffer in the MCU at all**; the panel's GRAM is the framebuffer.
`draw()` is called again for every band and clipped to `hb` (thread-local: buffer, y, rows, x0, x1).

    core 1 frame task (prio 5)                      core 0 helper (prio 10)
    wait TE number N (task notify from GPIO ISR)
    take damage, choose AHEAD or BEHIND
    for each dirty band (16 rows):
        take a free buffer (semaphore)
        give right part --------------------------> memset black, draw()
        memset black, draw() left part
        wait helper <------------------------------ done
        BEHIND only: wait till scan passed the band +40 us
        queue to DMA (does not wait)
    wait bus idle
    update(dt): state for the next frame, marks damage

- Split only if span >= 160 px; border moves by measured time of the two halves, max 64 px a frame (PF:680-701).
- Rendering of band n+1 overlaps sending of band n.

TE [C HD:321-346, PD:443-476]: rising edge = pause between passes begins, falling = scan of row 0 begins. Pause 583-616 us, period ~16.9 ms (**59 Hz**, [M] "59 of 59" in LAB logs; halo_rp_display.cpp:12). Ignore edges under 5 ms after the last (PD:451-457); never wait over 40 ms (PF:457-464).

No tearing: every row of a frame must be read by the same panel pass.
- AHEAD: write right after TE and stay in front of the scan. Requirement coded: band starts on the bus at least 250 us before the scan reaches it (PF:411-443). Low latency, light frames.
- BEHIND: send band b only when the scan has passed it; the next pass shows the whole frame. Nearly a full period of slack for every band, one pass more latency.
- Sticky: once behind, stay so until motion stops (0.1 s) or 30 frames in a row would fit ahead with 1.5x margin (PF:731-744). Switching mid-motion shows a frame twice or drops one.
- `halo_heavy()` forces BEHIND. The visualiser calls it every frame (PharmacyRave.ino:397): the right choice for full-screen effects.

Time: dt and animation clock = the moment the pass that will show the frame starts, not "now" (PF:759-787).

## 4. Bandwidth

368 x 448 x 2 = 329,728 B. QSPI: 4 bits a clock.

| Bus | Full frame | Share of 16.9 ms | Left |
|---|---|---|---|
| 80 MHz (40 MB/s) | 8.24 ms | 49 % | 8.7 ms |
| 40 MHz (20 MB/s) | 16.49 ms | 98 % | 0.4 ms |

Arithmetic; README says ~8 ms, RP2350 port 8.8 ms at 75 MHz [D]. Overheads: 32 header clocks + ISR ~2-3 us a band, ~0.1 ms a frame [E].
A row takes 18.4 us on the bus, 36.4 us in the scan [E: (16900-600)/448]: at 80 MHz the writer is twice as fast as the scan, which is why both modes work.
So yes, full frames fit at 80 MHz; at 40 MHz (V1, or in spec) there is no usable margin.

[M] LAB/data/area-a-ab.log:9, 1.8 V2: gallery scroll, 91 % of the screen redrawn, 59 fps of 59, 100 % behind the scan, frame 14.48 ms (includes waiting for the scan), update 2.06 ms, missed 0, late 0.
[M] visualiser: 100 % of 466 x 466 every frame, missed 0 on the 1.43C (commit ec5634f), send ~10 ms (SCENES.md:108).

### Untested idea: 8 bits a pixel [D DS p.22, 27, 176, 205-206; E for the use]
CO5300 accepts GRAY256 and RGB332 on QSPI (`3A`: IFPF 001 / 010) and `80` (COLOPT) low bits 100 = the byte goes to **red only**, 256 levels.
A red screen would be 164,864 B: 4.1 ms at 80 MHz, **8.2 ms at 40 MHz, in spec**, with 8-bit red instead of RGB565's 5 bits (much smoother dark reds).
There is also 4 bits a pixel with a 16-colour palette in the panel (registers 70-7F).
`3A` describes the incoming data, so mixing formats between bands of one frame may work. Nobody here has tried any of it; it needs a test on the board. V1 unknown.

## 5. What makes drawing fast

1. Only damage: up to 4 spans a band, gap 48 px (halo_spans.h); on the 1.8 one span from x=0.
2. Bands in SRAM: all blending happens in internal RAM; PSRAM is never written per pixel.
3. Fill the inside with 32-bit stores (2 px), compute only edges (DR:4-8; Halo.h:260).
4. RGB565 spread to 0x07E0F81F: three channels in one multiply, ~10 cycles/px against ~40 (DR:80).
5. Glyphs and icons: prebuilt 4-bit masks in flash, first/last column per row (`ext`), 16-entry colour table over a known background (DR:759-770). No runtime glyph cache.
6. 1/sqrt bit trick, ~20 cycles against ~300 (Halo.h:774). No libm per pixel: sinf etc. cost hundreds of cycles. Float divide ~40 (SCENES.md:115-119).
7. Bayer 4x4 dither for fills, so dark fades do not change hue (DR). Important for dark red.
8. Hot functions in IRAM, `noinline`, `#pragma GCC optimize("O3","fast-math")` per file; the rest is the core's -Os. The 1.8 build uses 117 KB of IRAM in total [measured from its ELF].
9. **No SIMD in this path.** The 1.8's ELF contains no PIE drawing code (checked by symbol). PIE exists elsewhere: gpsmap.h:2700-2760 (rotozoom, 8 px a loop, 14 -> ~7 instructions/px), facepick.h:970-1075 (bilinear scale, ~180 cycles a row of up to 16 px). Both round-board/2.06 features.
10. No DMA copy engine is used for pixels.

Cache and PSRAM rules [M in comments; D sdkconfig]: I-cache 16 KB shared by both cores, D-cache 32 KB, 8 ways, 32 B lines.
- O3 can lose: it unrolls past 16 KB; race3d.h:77 uses O2 (1 ms a frame).
- Two cores running the same flash code wait for each other: IRAM copy for core 0 (facepick.h:1130-1131).
- Textures in PSRAM as 8x8 tiles; avoid power-of-two strides (rows 512 B apart share 8 sets, race3d.h:118-120). Bad angle: 51 ms a screen against 22 (gpsmap.h:2099).
- Per-pixel tables in internal RAM (FW/talk.h:687).
- Preload: Cache_Start_DCache_Preload for particle arrays (flow.h:4188).

CPU clock matters: gallery at 80 MHz drops to 41 fps, 160 MHz holds 59 (LAB/REPORT.md:113, 285) [M].

## 6. Per-pixel budget when every pixel changes

    pixels                     368 x 448 = 164,864
    one core                   16.9 ms x 240 MHz = 4.06 M cycles = 24.6 cycles/px
    both cores                 8.11 M = 49.2 cycles/px
    minus update ~2 ms and ~30 us a band x 28
                               14.0 ms -> 40.8 cycles/px (each core draws half)
    planning figure, 80 %      ~33 cycles/px                                   [E]
    half resolution, doubled   41,216 px -> ~130 cycles a source pixel         [E]

If music is synthesised on one core, subtract it: each 1 ms on both cores costs 2.9 cycles/px.
Rule for BEHIND: draw + update < 16.9 ms on average; a band above 582 us only eats slack.

What things cost:

| Work | cycles/px | |
|---|---|---|
| UI frame, whole screen, one core: 7.86 ms (5.5 on another build) | 11.4 (8.0) | [M] LAB/data/diag-probe.log:34 |
| Rotozoom from tiled PSRAM, plain C | 14-22 good angles, 72 worst | [M] converted from ms in gpsmap.h:2099-2100, 2613, 5366 |
| Palette of (row wave + column wave), 2 px a store | 7.5 instructions | [E] compiled with -O2, not timed |
| Two-wave plasma, 3 lookups | 13 instructions | [E] same |
| 8-bit picture through a palette | 5.8 instructions | [E] same |
| Half resolution doubled | 3 instructions a screen px | [E] same |
| 565 blend, one multiply, byte swaps | 19 instructions | [E] same |
| Fire/blur, 8-bit, 4 taps | 15 instructions a source px | [E] same |
| Soft3D textured + depth, 256x208 doubled, 20-29 ms | 180-260 core-cycles a source px, geometry included | [M] ms race3d.h:6, converted |
| Visualiser scene | 175-470 a LED of 49 px = 3.6-9.6 | [M] SCENES.md:111-114 |
| Flying dot with its own path | ~1400 a dot; ~700 dots = 17-18 ms on the 2.06 | [M] flow.h:3431, morph.h:25 |

Instructions are a lower bound on cycles; add 20-40 % for load-use stalls and branches [E].

How the existing effects do it:
- Visualiser: logic on 66 x 66 cells, both cores render halves of the cell grid in `update`, then `draw` only stamps 5x5 dots; colour tables; whole frame behind the scan. Mic analysis is a separate core-0 task.
- Soft3D (soft3d.h:1-12): 8-bit textures through a [light][colour] table, near-to-far sort, depth buffer per band in SRAM, perspective divide every 16 px. Race3D doubles it from PSRAM triple buffers at **30 fps, not 60**. A 60 fps textured 3D scene is out of reach at that size.
- talk.h: glow = per-row term + one multiply + table lookup.

For our demo [E]: full-resolution palette effects, a half-resolution 8-bit simulation (40 KB in SRAM) doubled through a palette, and glyph overlays all fit. An 8-bit full-screen buffer is 161 KB, possible in SRAM; RGB565 is 322 KB, not realistic.

## 7. Touch

- I2C 400 kHz, shared with expander, AXP2101, RTC, IMU, codec: one lock, one task.
- INT GPIO21, falling edge: ISR stores the time and wakes a core-0 task (prio 12) which reads 5 bytes from register 0x02: [fingers][x hi][x lo][y hi][y lo], screen axes (HT:120-126, 224-270). 60 ms of silence = released.
- History of 8 samples with timestamps. The finger is sampled at a fixed time before the frame is shown (average lead + 8 ms), interpolated between two reports, extrapolated at most 8 ms: +-0.5 px instead of +-2.7, 9 ms later (halo_ui.cpp:182-198) [M].
- Reports ~100 a second [D README].
- CST820 setup: 0xFE=1 no auto-sleep. For 0xFA see section 10.

## 8. API actually used

Display + frame loop at run time (after start):
- registers: GPSPI2 (cmd, addr, ctrl, user, user1, user2, misc, ms_dlen, data_buf, dma_conf, dma_int_clr/raw), GDMA out channel (conf0 reset, link addr/start/stop, int st/clr/ena), GPIO OUT_W1TS/W1TC/IN
- `spi_ll_{clear_int_stat, apply_config, user_start, usr_is_done, set_mosi_bitlen, dma_tx_enable, dma_tx_fifo_reset, outfifo_empty_clr}` and `gdma_ll_tx_{reset_channel, set_desc_addr, start, stop, get/clear_interrupt_status, enable_interrupt}`: static inlines, one or two register writes each
- FreeRTOS: xSemaphoreTake/Give/GiveFromISR, uxSemaphoreGetCount, ulTaskNotifyTake, vTaskNotifyGiveFromISR, xTaskNotifyGive, portENTER/EXIT_CRITICAL(_ISR), portYIELD_FROM_ISR, vTaskDelay
- esp_timer_get_time, esp_timer_start_once (sleep inside BEHIND waits), esp_cpu_get_cycle_count, `__thread`

Start only: spi_bus_initialize, spi_bus_add_device, spi_device_polling_start/end, spi_device_acquire_bus, heap_caps_aligned_alloc, esp_intr_alloc, gpio_config, gpio_set_direction/level, gpio_install_isr_service, gpio_isr_handler_add, xSemaphoreCreate*, xTaskCreatePinnedToCore, esp_timer_create.

Touch: i2c_new_master_bus, i2c_master_probe, i2c_master_bus_add_device, i2c_master_transmit, i2c_master_transmit_receive.

Arduino: only millis, delay, min/max/constrain, pinMode, Serial (log, commands), setCpuFrequencyMhz in HaloWatch. All trivial.

Smallest layer worth keeping [E]: ESP-IDF start-up (clocks, PSRAM timing, caches, second core), FreeRTOS, the I2C master driver, esp_timer, interrupt allocation. The display path itself is already bare metal: ~400 lines that need `volatile` 32-bit access, an ISR entry, IRAM/DRAM placement and aligned static buffers from Blood. To drop the SPI driver too, dump the three "shapes" and the clock/pin registers once and hard-code them.

The RP2350 port (ports/rp2350_amoled18/halo_rp_display.cpp, 335 lines) drives the same glass without a vendor driver; good second reference.

## 9. Licences

- PopkaStudio, incl. Halo and Soft3D (no licence of their own, so the root LICENSE): MIT, (c) 2026 PopaSpinka and contributors
- HaloWatch: MIT, (c) 2026 PopaSpinka
- visualiser: MIT, (c) 2026 Stanislav Khromov

Porting code is allowed; keep the notice and licence text. PopkaStudio up to 2.1 was PolyForm Noncommercial, declared MIT now (docs/credits.md "License").
Parts with other origins: init sequence and pins from Waveshare examples, ES8311 sequence from Espressif (both Apache 2.0: keep attribution). Do not take the baked fonts/icons without their terms: Google Sans Flex OFL 1.1, Font Awesome CC BY 4.0.

## 10. Code against its own documentation

1. "60 fps": the panel runs at ~59 Hz (16.9 ms). Drive music from the audio clock, animation from TE.
2. HaloWatch README claims a clean picture; it sends windows starting at any even column, which PopkaStudio found this panel misdraws (ae7291d).
3. CST820 register 0xFA: HaloWatch writes 0x40 and relies on it (HT:9-10, 379). PopkaStudio: the chip reverts a write in ~50 ms and stays at 0x70 (PT:8-9), so it re-reads at 25 ms of silence.
4. HD:167 "a band takes 0.4 ms": that is the round 466 screen; here 0.29 ms.
5. Panel corner radius: 44 px in HaloWatch Halo.h, 102 px in PB:33 ("not measured"). Measure it before laying out UI.
6. Idle mode 0x39: "only 8 colours" (HaloWatch) against "all colours, no visible change" (PD:375-376, on the 2.06).
7. Comments cite docs/smooth-motion.md, docs/halo.md, boards/*/hardware.md: not in either repository or its history.
8. "Both cores draw each band": only spans of 160 px or more.

## Not known
- Anything about V1 on hardware. Which revision is connected now: read the touch address (0x15 or 0x38).
- 8-bit modes on real glass; whether 80 MHz holds on every V2.
- Timings of the small kernels in section 6 (compiled, not run).
