/* Every vector kernel in pie.h against the Blood code it stands for, on random input; and sine and cosine against the C
   library's. `make test-pie` runs it on the board
   in place of the firmware: 0 wrong on each line. `make flash` brings the firmware back. */
#define PIE_TEST
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include "blood_exports.h"
#include "esp_task_wdt.h"

/* What port/main.c gives the generated code; none of it is called here. */
U8 blood_ram[BLOOD_RAM_BYTES] __attribute__((aligned(16)));
wasmMemory blood_memory = {.data = blood_ram, .size = 0x100000000ull};
uint32_t hw_page[512];
uint8_t hw_strips[STRIP_COUNT][STRIP_BYTES] __attribute__((aligned(16)));
portMUX_TYPE hw_mux = portMUX_INITIALIZER_UNLOCKED;
void blood_trap(const char *what, U32 a, U32 b) { printf("TRAP %s\nDONE\n", what); abort(); }
void trap(Trap t) { blood_trap("wasm", t, 0); }
void hw_log(uint32_t a, uint32_t b, uint32_t c) {}
uint32_t hw_dma_claim(void) { return 0; }
uint32_t hw_i2c_probe(uint32_t a) { return 0; }
uint32_t hw_i2c_write(uint32_t a, uint32_t b, uint32_t c) { return 0; }
uint32_t hw_i2c_read(uint32_t a, uint32_t b, uint32_t c, uint32_t d) { return 0; }

static BloodInstance in;
#define INST ((wasmModuleInstance *)&in)
#define W BLOOD_TO_WASM
static uint32_t seed = 1;
static uint32_t rnd(void) { seed ^= seed << 13, seed ^= seed >> 17, seed ^= seed << 5; return seed; }
static void noise(void *p, int n) { for (uint8_t *b = p; n--;) *b++ = rnd() >> 11; }
static int bad;
static void check(const char *name, int rounds, int wrong, int taken) { printf("%-12s %6d rounds, %6d on the vector unit, %d wrong\n", name, rounds, taken, wrong), bad += wrong; }

static uint8_t ink[5888 + 32] __attribute__((aligned(16))), out[2][11776 + 32] __attribute__((aligned(16)));
static uint16_t lut[4096 + 16] __attribute__((aligned(16)));

static void dither(void) {
  int wrong = 0, taken = 0;
  for (int k = 0; k < 60; k++) {
    noise(lut, sizeof lut), noise(ink, sizeof ink), noise(out[0], sizeof out[0]), memcpy(out[1], out[0], sizeof out[0]);
    for (int r = 0; r < 16; r++) if (rnd() & 1) { /* a black row, or one with a single lit pixel */
      memset(ink + r * 368, 0, 368);
      if (rnd() & 1) ink[r * 368 + rnd() % 368] = 1 + rnd() % 255;
    }
    /* Every sixth round nothing is aligned: then the Blood code has to run. */
    const int o = k % 6 == 5 ? 4 : 0;
    drip_dither_vector(INST, W(ink + o), 1472, W(lut), 4096, W(out[0] + 16 + o), 2944);
    drip_dither_scalar(INST, W(ink + o), 1472, W(lut), 4096, W(out[1] + 16 + o), 2944);
    wrong += memcmp(out[0], out[1], sizeof out[0]) != 0;
    taken += pie_dither(W(ink + o), 1472, W(lut), 4096, W(out[0] + 16 + o), 2944);
  }
  check("dither", 60, wrong, taken);
}

static PieMut slice(void *p, int n) { PieMut m = {W(p), 0, n}; return m; }

static uint8_t row[2][512] __attribute__((aligned(16)));
static void screen_row(void) {
  int wrong = 0, taken = 0;
  for (int k = 0; k < 60000; k++) {
    noise(row[0], 512), memcpy(row[1], row[0], 512);
    /* Any start, any length; mostly x agrees with the address, as in a strip, now and then not. */
    const int at = 16 + rnd() % 64, n = k < 200 ? k : rnd() % 400;
    const uint32_t x = at % 16 + 16 * (rnd() % 20) + (rnd() % 8 == 0 ? rnd() % 16 : 0);
    const uint32_t low = rnd() & 0x3f3f3f3f, high = rnd() & 0x3f3f3f3f, v = rnd() & 255;
    int from = (int)(rnd() % 75) * 256 - 1024, step = (((int)(rnd() % 70) * 256) - from) / (n + 1);
    if (rnd() % 4 == 0) step = 0;
    if (rnd() % 16 == 0) from += (int)(rnd() % 60000) - 30000, step = (int)(rnd() % 3000) - 1500;
    PieMut a = slice(row[0] + at, n), b = slice(row[1] + at, n);
    gfx_screen_row_vector(INST, W(&a), x, low, high, from, step, v);
    gfx_screen_row_scalar(INST, W(&b), x, low, high, from, step, v);
    wrong += memcmp(row[0], row[1], 512) != 0;
    taken += pie_screen_row(W(&a), x, low, high, from, step, v);
  }
  check("screen_row", 60000, wrong, taken);
}
static void grain_row(void) {
  static uint8_t grain[64 + 16] __attribute__((aligned(16)));
  int wrong = 0, taken = 0;
  for (int k = 0; k < 20000; k++) {
    noise(row[0], 512), memcpy(row[1], row[0], 512), noise(grain, sizeof grain);
    for (int i = 0; i < sizeof grain; i++) grain[i] &= k & 1 ? 31 : 127; /* as the art has it, and the most it may be */
    const int at = 16 + rnd() % 64, n = k < 200 ? k : rnd() % 400, o = rnd() % 8 == 0 ? rnd() % 16 : 0;
    const uint32_t x = at % 16 + 16 * (rnd() % 20) + (rnd() % 8 == 0 ? rnd() % 16 : 0), fg = rnd() % 256;
    PieMut a = slice(row[0] + at, n), b = slice(row[1] + at, n);
    gfx_grain_row_vector(INST, W(&a), W(grain + o), 64, x, fg);
    gfx_grain_row_scalar(INST, W(&b), W(grain + o), 64, x, fg);
    wrong += memcmp(row[0], row[1], 512) != 0;
    taken += pie_grain_row(W(&a), W(grain + o), 64, x, fg);
  }
  check("grain_row", 20000, wrong, taken);
}

/* Strips of 16 rows, with a block on either side that nobody may touch. */
#define STRIP (368 * 16)
static uint8_t strip[2][STRIP + 32] __attribute__((aligned(16))), art[9000 + 4096] __attribute__((aligned(16)));

/* Every ink on every ink with every coverage: 16.7 million pixels. */
static void mix_all(void) {
  static uint8_t cover[STRIP];
  int wrong = 0, rounds = 0, taken = 0;
  for (int fg = 0; fg < 256; fg++)
    for (int from = 0; from < 65536; from += STRIP, rounds++) {
      for (int i = 0; i < STRIP; i++) strip[0][16 + i] = strip[1][16 + i] = (from + i) >> 8, cover[i] = from + i;
      PieMut a = slice(strip[0] + 16, STRIP), b = slice(strip[1] + 16, STRIP);
      taken += pie_mix_rows(W(&a), 0, W(cover), STRIP, 0, 368, 368, 16, fg, 0, 0);
      gfx_mix_rows_scalar(INST, W(&b), 0, W(cover), STRIP, 0, 368, 368, 16, fg, 0, 0);
      wrong += memcmp(strip[0], strip[1], sizeof strip[0]) != 0;
    }
  check("mix, all", rounds, wrong, taken);
}
/* Rectangles anywhere, of any size, mostly letters; now and then something a kernel has to decline. */
static void rows_of(const char *name, int rounds, bool sprites) {
  int wrong = 0, taken = 0;
  for (int k = 0; k < rounds; k++) {
    noise(strip[0], sizeof strip[0]), noise(art, 9000);
    if (k & 1) for (int i = 0; i < STRIP; i++) strip[0][16 + i] &= 31;
    if (k & 2) for (int i = 0; i < 9000; i++) art[i] = art[i] & 64 ? 0 : sprites ? art[i] & 31 : art[i] & 128 ? 255 : art[i];
    if (!sprites) for (int i = 0; i < 4096; i++) art[4800 + i] &= 31;
    memcpy(strip[1], strip[0], sizeof strip[0]);
    const U32 n = k % 3 ? 1 + rnd() % 20 : 1 + rnd() % 368, rows = 1 + rnd() % 16, stride = n + rnd() % 9;
    const U32 at = (rnd() % (17 - rows)) * 368 + rnd() % (369 - n), from = rnd() % 64, off = rnd() % 32 == 0 ? 4 : 0;
    const U32 grain = k % 4 == 0 ? 4800 + (rnd() % 16 == 0 ? 8 : 0) : 0, y = rnd() % 448;
    U32 fg = rnd() % 8 == 0 ? 0 : rnd() & 255;
    if (grain && (fg & 127) < 31) fg += 31; /* less would leave its ramp, and the kernel declines at 31 */
    PieMut a = slice(strip[0] + 16 + off, STRIP), b = slice(strip[1] + 16 + off, STRIP);
    if (at + (rows - 1) * 368 + n > STRIP || from + (rows - 1) * stride + n > sizeof art || off && at + (rows - 1) * 368 + n > STRIP - 4) continue;
    if (sprites) {
      gfx_sprite_rows_vector(INST, W(&a), at, W(art), sizeof art, from, stride, n, rows);
      gfx_sprite_rows_scalar(INST, W(&b), at, W(art), sizeof art, from, stride, n, rows);
      wrong += memcmp(strip[0], strip[1], sizeof strip[0]) != 0;
      taken += pie_sprite_rows(W(&a), at, W(art), sizeof art, from, stride, n, rows);
    } else {
      gfx_mix_rows_vector(INST, W(&a), at, W(art), sizeof art, from, stride, n, rows, fg, grain, y);
      gfx_mix_rows_scalar(INST, W(&b), at, W(art), sizeof art, from, stride, n, rows, fg, grain, y);
      wrong += memcmp(strip[0], strip[1], sizeof strip[0]) != 0;
      taken += pie_mix_rows(W(&a), at, W(art), sizeof art, from, stride, n, rows, fg, grain, y);
    }
  }
  check(name, rounds, wrong, taken);
}

static void memory(void) {
  int wrong = 0, k = 0;
  for (int n = 0; n < 200; n++)
    for (int at = 0; at < 16; at++, k++) {
      noise(row[0], 512), memcpy(row[1], row[0], 512);
      blood_fill(row[0] + 16 + at, k * 7 + 0x100, n), memset(row[1] + 16 + at, k * 7, n);
      wrong += memcmp(row[0], row[1], 512) != 0;
    }
  check("fill", k, wrong, k);
  for (k = wrong = 0; k < 40000; k++) {
    noise(art, 512), noise(row[0], 512), memcpy(row[1], row[0], 512);
    const int n = rnd() % 300, at = 16 + rnd() % 32, from = rnd() % 100;
    if (k & 1) blood_copy(row[0] + at, art + from, n), memcpy(row[1] + at, art + from, n);
    else blood_copy(row[0] + at, row[0] + from, n), memmove(row[1] + at, row[1] + from, n); /* these overlap */
    wrong += memcmp(row[0], row[1], 512) != 0;
  }
  check("copy", k, wrong, k);
}
static void spread(void) {
  int wrong = 0, taken = 0;
  static uint8_t rays[2 * 184 + 64] __attribute__((aligned(16)));
  for (int k = 0; k < 4000; k++) {
    noise(rays, sizeof rays), noise(row[0], 512), memcpy(row[1], row[0], 512);
    for (int i = 0; i < sizeof rays; i++) rays[i] &= 127;
    if (k & 1) for (int i = 0; i < sizeof rays; i++) rays[i] = rnd() & 1 ? 127 : 0;
    const int a = rnd() % 16, b = a + 184 + rnd() % 16, to = k % 9 == 0 ? 40 : 32;
    PieMut m = slice(row[0] + to, 368), w = slice(row[1] + to, 368);
    trace_spread_vector(INST, W(rays + a), 184, W(rays + b), 184, W(&m), k >> 1 & 3);
    trace_spread_scalar(INST, W(rays + a), 184, W(rays + b), 184, W(&w), k >> 1 & 3);
    wrong += memcmp(row[0], row[1], 512) != 0;
    taken += pie_spread(W(rays + a), 184, W(rays + b), 184, W(&m), k >> 1 & 3);
  }
  check("spread", 4000, wrong, taken);
}

static void between(void) {
  int wrong = 0, taken = 0;
  for (int k = 0; k < 4000; k++) {
    noise(strip[0], sizeof strip[0]);
    for (int i = 0; i < sizeof strip[0]; i++) strip[0][i] &= 127;
    memcpy(strip[1], strip[0], sizeof strip[0]);
    const int at = 16 + (k % 9 == 0 ? 4 : 0), n = k & 1 ? 1104 : 736;
    PieMut a = slice(strip[0] + at, n), b = slice(strip[1] + at, n);
    forms_between_vector(INST, W(&a)), forms_between_scalar(INST, W(&b));
    wrong += memcmp(strip[0], strip[1], sizeof strip[0]) != 0;
    taken += pie_between(W(&a));
  }
  check("between", 4000, wrong, taken);
}

/* Blood's sine and cosine as this C compiler built them, in millionths. */
static void trig(void) {
  int wrong = 0, rounds = 0;
  for (float x = -60; x < 60; x += 0.0017f, rounds++)
    wrong += fabsf(drip_keep_sin(&in, x) - sinf(x)) > 1e-6f || fabsf(drip_keep_cos(&in, x) - cosf(x)) > 1e-6f;
  check("sine, cosine", rounds, wrong, 0);
}

void app_main(void) {
  esp_task_wdt_deinit();
  vTaskDelay(pdMS_TO_TICKS(1500)); /* for USB to come up */
  blood_instantiate(&in, NULL);
  trig(), memory(), dither(), screen_row(), grain_row(), spread(), between(), rows_of("mix_rows", 20000, false), rows_of("sprite_rows", 20000, true), mix_all();
  printf("%s\nDONE\n", bad ? "FAILED" : "all the same");
  fflush(stdout), vTaskDelay(pdMS_TO_TICKS(500));
}
