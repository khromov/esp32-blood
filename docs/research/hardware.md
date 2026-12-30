# ESP32-S3-Touch-AMOLED-1.8: hardware, and how much ESP-IDF we need (30 Dec 2026)

Tags: [M] measured (by whom is stated), [S] source read, [L] checked here by linking or calculating, [I] inferred.
Nothing was flashed and no port was opened. Nothing below was run on the board by me.

Paths: DL=/tmp/esp32-blood-research/hardware/dl, LINK=/tmp/esp32-blood-research/hardware/scripts/idflink,
PS=../PopkaStudio, HW=../HaloWatch,
LIBS=~/Library/Arduino15/packages/esp32/tools/esp32s3-libs/3.3.11

## A. Hardware

Sources: schematic https://files.waveshare.com/wiki/ESP32-S3-Touch-AMOLED-1.8/ESP32-S3-Touch-AMOLED-1.8.pdf (DL/pdf/schem.pdf, crops in ../out),
docs https://docs.waveshare.com/ESP32-S3-Touch-AMOLED-1.8, repo https://github.com/waveshareteam/ESP32-S3-Touch-AMOLED-1.8 (b28bc1a),
vendor component waveshare/waveshare_boards 0.4.1 (DL/comp/wb), PS lib/Halo/src/ports/s3_amoled175/{halo_s3.h,board.h,halo_display.cpp,halo_touch.cpp,halo_audio.cpp},
HW libraries/Halo/src.

| Part | Chip | Bus / address | Pins | Power, reset, notes |
|---|---|---|---|---|
| SoC | ESP32-S3R8, 8 MB octal PSRAM | | GPIO33-37 taken by PSRAM [I from chip family] | flash W25Q128JVSIQ, 16 MB, quad -> library variant qio_opi |
| Display V2 | CO5300 368x448 | QSPI on SPI2 | D0-3 = 4,5,6,7, CLK 11, CS 12, TE 13 | reset EXIO0, power enable EXIO1. Column offset 16. RGB565 high byte first |
| Display V1 | SH8601 | same | same | column offset 0. 40 MHz in vendor code. V1 untested by both local repos |
| Touch V2 / V1 | CST820 / FT3168 | I2C 0x15 / 0x38 | INT 21 | reset EXIO2. Report in registers 0x02-0x06 on both |
| I2C bus | shared by everything | 400 kHz | SDA 15, SCL 14 | 2.2k pull-ups on the board |
| Codec | ES8311 (speaker DAC and mic ADC) | I2C 0x18 + I2S | MCLK 16, BCLK 9, LRCK 45, data out 8, data in 10 | digital VCC3V3, ANALOG FROM AXP2101 ALDO1 (A3V3) |
| Amplifier | NS4150B, 8 ohm 1 W speaker | GPIO | 46, high = on (10k pull-down) | VCC3V3 |
| Microphone | ONE analog mic into ES8311 MIC1 | via codec | | supplied by ALDO1 |
| microSD | slot | SDMMC 1 bit | CLK 2, CMD 1, D0 3 | D3/CS on EXIO7 (hold high). D1, D2 not wired, card detect pin tied to GND. VCC3V3, cannot be switched |
| IMU | QMI8658C | I2C 0x6B | none | INT1 only to EXIO6: poll |
| RTC | PCF85063ATL | I2C 0x51 | none | VCC-RTC from the AXP RTC LDO, INT to EXIO3 |
| Power chip | AXP2101 | I2C 0x34 | none | DCDC1 = VCC3V3 (everything), ALDO1 = A3V3. Others unused. IRQ to EXIO5. PWROK drives CHIP_PU |
| IO expander | TCA9554 | I2C 0x20 | none | its INT goes nowhere on the ESP32: poll. 0-2 reset/power, 3 RTC INT, 4 PWR key, 5 AXP IRQ, 6 IMU INT, 7 SD CS |
| Buttons | BOOT, PWR | GPIO0 (low = pressed); AXP2101 PWRON | | PWR also on EXIO4 through a FET, high while held [I from schematic]; short and long press in AXP register 0x49 bits 3 and 2 |
| Pads | | | GPIO 17, 18, 38, 39, 40, 41, 42; UART0 43/44; I2C 14/15; USB; VBUS, 3V3, GND | matches the "7 GPIO, 1 I2C, 1 UART, 1 USB" of the docs |

Start-up order (vendor board_devices.yaml): expander EXIO7 high -> EXIO0-2 low 20 ms -> high, wait 150 ms -> probe touch
-> power chip -> display init -> Sleep Out, wait 100 ms.

### Revisions
V1 = SH8601 + FT3168, V2 = CO5300 + CST820, shipped since 30 May 2026 (docs). Same pins. Firmware: after releasing the
resets probe I2C 0x15 (V2) then 0x38 (V1); vendor code and HaloWatch both do this. PopkaStudio assumes V2.

### Where sources disagree
1. **Display clock.** CO5300 datasheet section 6.4: write cycle min 20 ns = 50 MHz. Vendor: 40 MHz. PopkaStudio and HaloWatch: 80 MHz, works on
   the V2 board HaloWatch was developed on [M, HW README "Known limitations"], outside the specification. The S3 divides 80 MHz by n, so the next step is 40.
2. **ALDO1.** Vendor code turns it on, HaloWatch turns it on only for sound and off otherwise, the PopkaStudio S3 port never writes it for the 1.8
   (grep). The power chip keeps its rails across an ESP reset, so sound can be silent after another firmware ran: found on the
   RP2350 sibling board (PS commit ba3c117). Own firmware must set 0x92 = 3.3 V and 0x90 bit 0 at every start.
3. **CST820 register 0xFA (INT mode).** PopkaStudio: the chip keeps 0x70, a write is undone in ~50 ms. HaloWatch: writes 0x40 and relies on it.
4. **TS pin.** HaloWatch: no temperature sensor, turns the TS measurement off. Schematic: RP2 labelled "thermistor 10K" to GND.
5. Docs "Screen Description" still names FT3168 only. Docs say MX1.25 battery plug, schematic says PH1.25.
6. A partial window that starts inside a row misdraws its first column: PopkaStudio starts every window at column 0 for this board
   (board.h HALO_WINDOW_X0). HaloWatch does not mention it.
7. Vendor pin_config.h names DOPIN/DIPIN from the codec's side (DOPIN = GPIO10). Easy to swap by mistake.

### Side finding: display traffic gets into the microphone
On the RP2350 sibling (same codec and glass) four data lines switching at 75 MHz put a buzz into the mic. ES8311 0x11 = 0x7F and preamp 30 -> 15 dB
took a quiet room from -75.5 to -85 dB(A) (PS commit 0cf1cc5) [M there]. Likely the same here [I].

## B. How much ESP-IDF

### Facts that decide it

**Bus time dominates, and no software layer changes it** [L]. 368x448x2 = 329,728 bytes: 8.24 ms at 80 MHz quad, 13.19 at 50, 16.49 at 40.
Frame = 16.7 ms.

**60 fps already works on this board on exactly the precompiled IDF libraries** [M, HW README]: card list 11-12 ms average (max 17), player with music
6-8 ms (max 16), 0 missed frames, Arduino core 3.3.11, PSRAM=opi, QIO.

**What the IDF costs per frame.** Measured in an earlier version of that code: 0.06 ms bus acquire + 0.21 ms first window = 0.27 ms, 1.6 % of a frame
(HW halo_display.cpp header). From the documented 9 us (polling) and 26 us (interrupt + DMA) per transaction and 28 bands of 16 rows:
0.76 ms if only the first band sets a window, 1.48 ms if every band does [L from
https://docs.espressif.com/projects/esp-idf/en/v5.5.5/esp32s3/api-reference/peripherals/spi_master.html]. Halo already removes this
with register-level SPI2 + GDMA code (~1 us per command) while IDF still does the start-up. Dropping the rest (FreeRTOS tick, task wake) would
save well under 1 % more [I]. I found no published S3 figure for it.

**RAM** [L, LINK/empty.size]. An app with an empty app_main: 59.7 KB IRAM + 19.2 KB data and bss = ~79 KB, 279 KB of internal RAM left before task stacks.
With SPI, I2S, I2C, SDMMC and FAT linked: 274 KB left. Bare metal still needs vectors, cache, flash and PSRAM code, so the gain is
at most ~65 KB [I]. Four band buffers need 47 KB, so this is not the limit.

**Flash** [L]. 214 KB empty, 340 KB with all drivers and FAT, 20 KB bootloader. Of 16 MB. Irrelevant.

**Boot.** The panel sequence needs ~270 ms of fixed waits in the vendor's version (20+150+100), ~260 ms in PopkaStudio (20+120+120), whatever the software.
Bootloader + IDF start-up time: no figure found; must be measured. Boot-time PSRAM memory test is off in these libraries. Image validation is on.

### Option 4 checked: precompiled libraries, no Arduino, no IDF install
LINK/Makefile + drv.c: links SPI, I2S, I2C, SDMMC, FATFS, PSRAM and FreeRTOS with only esp-x32 GCC 14.2 and LIBS. Both test apps build in 1.7 s. Bootloader, partition
table and app were merged into full.bin and esptool reads the image as valid. Not run on the board.
Needs: variant qio_opi (include and lib paths), flags/* files, "-u _Z5setupv -u _Z4loopv" removed, bootloader_qio_80m.elf through elf2image.

Baked in (LIBS/qio_opi/include/sdkconfig.h):

| Setting | Value | For 60 fps |
|---|---|---|
| CPU | 240 MHz | good |
| PSRAM | octal 80 MHz, initialised at start, in malloc | good; 120 MHz is not available (experimental in IDF anyway, crashes after a 20 C change) |
| Tick | 1000 Hz | good |
| Cache | 16 KB code, 32 KB data, 32-byte lines | the weak point. Waveshare's own factory firmware uses 32 / 64 KB, 64-byte lines. Keep hot code in IRAM and hot buffers in internal RAM |
| Libraries | -Os, asserts on, light heap poisoning | fine if we stay out of them inside a frame |
| SPI master ISR | in FLASH (spi_intr at 0x42009330 in the test link) | bad: reason enough for our own display ISR in IRAM |
| I2S, GDMA, I2C ISRs | IRAM | good |
| XIP from PSRAM, flash auto-suspend | off | a flash write stalls code in flash: write no settings while animating |
| Watchdogs | interrupt 300 ms; task 5 s, watches core 0 idle, panics | core 0 must rest, or turn it off at run time |
| Power management | off | CPU clock switching is ours to do |
| Extras | esp-dsp with S3 SIMD (aes3), Helix MP3, Wi-Fi and BLE libraries | there if wanted, not linked if unused |

If the cache or -Os turns out to matter, the same C code moves to a self-built IDF 5.5.5 with its own sdkconfig: a build change, not a rewrite.
Stay on core 3.3.11: core 4.0 / IDF 6.1.1 takes a USB interrupt per IN token while a port is open, 25-30 % of a core, measured on the 1.8 (PS commit 1ab4cb8).

### Option 1: fully bare metal
Prior art: https://github.com/Chalandi/Baremetal_esp32s3_nosdk (35 stars, last push May 2025, GPL-3.0: read, do not copy). ROM loads it into SRAM; it does clocks, vectors, both cores,
timer interrupt. No PSRAM, no code from flash, no SPI DMA, I2S or SD. cpq/mdk supports only ESP32 and C3.
Direct-boot example: C3 and H2 only.

Easy: clocks (2 registers), second core (~10 lines, Mcu_StartCore1), GPIO, SPI2 + GDMA (Halo's code nearly is it), I2C, I2S. The ROM exports 834 symbols: printf, cache and MMU,
flash read, SHA, JPEG.
Painful:
- Octal PSRAM. esp-hal's driver is 1,213 lines and still says timing tuning is "unsupported for now". IDF calibrates it (mspi_timing_psram_tuning).
- Flash cache together with PSRAM, and flash writes on two cores. ROM bugs that IDF works around: CONFIG_ESP_ROM_HAS_CACHE_WRITEBACK_BUG, ..._CACHE_SUSPEND_WAITI_BUG.
- Errata, all open on rev 0.2: CACHE-126 (wrong data on a hit during write-back), RTC-126, and **ANALOG-160: a wrong sleep bias setting (BIAS_SLEEP = 0 with PD_CUR = 1)
  permanently damages the chip** (https://docs.espressif.com/projects/esp-chip-errata/en/latest/esp32s3/03-errata-description/index.html).
- SDMMC: esp-hal's driver is 2,471 lines, plus a FAT library (FatFs/ChaN is portable C).
- Wi-Fi / BLE blobs need an RTOS adapter.

Middle way, as esp-hal does it: keep the IDF second-stage bootloader, own everything after it. Saves the boot part only.

### Option 5: other systems
- NuttX: boots the S3 without a second-stage bootloader ("simple boot"), octal PSRAM, SD/MMC, I2S. Its sibling board (AMOLED-2.16) has configs for buttons, i2c, nsh, psram, qmi8658, sdmmc, wifi: no display, no audio.
- Zephyr: sibling board 1.75C drives the CO5300 on ONE data line at 40 MHz: 66 ms for our screen [L], 15 fps.
- esp-hal (Rust, MIT/Apache): best readable register reference. Not a base for Blood + C.
None helps the frame; each swaps one framework for another.

### Comparison

| | Work | Risk | Frame time | Internal RAM | Boot |
|---|---|---|---|---|---|
| 1 Bare metal | very large (PSRAM, cache, SDMMC, FAT, clocks) | high | <1 % beyond option 2 [I] | up to +65 KB [I] | saves only the non-panel part, unmeasured |
| 2 Hybrid | small: the display layer exists as MIT code | low | +0.3 to 1.5 ms per frame over 3 | as 4 | as 4 |
| 3 Plain IDF drivers | small, plus an IDF install | low | baseline | as 4, tunable | tunable |
| 4 Precompiled libraries, own makefile | smallest | low; config fixed | as 2 or 3, depending on the display code | 274 KB left [L] | validation always on |
| 5 NuttX / Zephyr | large (no QSPI display driver) | medium | none or worse | not checked | not checked |

**Honest answer:** dropping IDF from the frame path is a measurable gain and is mostly done already. Dropping IDF from start-up, SD and I2C is satisfaction.

## Recommendation: option 4 as the box, option 2 as the design
1. **IDF, precompiled:** bootloader, start-up (clocks, PSRAM calibration, cache, second core), heap, two pinned tasks, i2c_master, sdmmc + FATFS, i2s_std.
2. **Ours in C:** SPI2 + GDMA display queue and TE interrupt in IRAM, expander, power chip, touch, codec set-up. HaloWatch and PopkaStudio are MIT.
3. **Blood:** renderer, UI, synth, sequencer, over a narrow C interface (present band, wait for TE, audio block callback, touch, read file, time).
4. **Rule:** no IDF call inside a frame except waiting for the display signal. SD reads in a loader task into PSRAM.
5. **Later, for the joy of it:** a bare-metal back end behind the same interface: display + I2S + synth from internal RAM, no PSRAM, no SD. It fits because the interface does not name IDF.

## Open questions
Board: V1 or V2 (probe 0x15 / 0x38)? 80 MHz clean on this unit, also warm? Time to app_main and to first frame? Mic noise while drawing? SD speed on one data line?
Owner: does "without ESP-IDF" mean no install and no framework in the hot path, or no Espressif code at all? Is 80 MHz (over the panel's datasheet) acceptable? Wi-Fi/BLE ever? Battery and sleep in scope?
