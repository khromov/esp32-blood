/* The C side: start-up, tasks and interrupts. Everything that draws, plays or talks to the panel is Blood (src/). */
#include <stdio.h>
#include <string.h>
#include "blood_exports.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/i2s_std.h"
#include "driver/usb_serial_jtag.h"
#include "esp_heap_caps.h"
#include "esp_random.h"
#include "esp_rom_crc.h"
#include "esp_intr_alloc.h"
#include "esp_private/gdma.h"
#include "esp_system.h"
#include "esp_task_wdt.h"
#include "freertos/semphr.h"
#include "soc/interrupts.h"
#include "air.h"

#define PIN_TE 13
#define PIN_TOUCH 21
#define PIN_BOOT 0
#define PIN_AMP 46
#define RATE 32000
#define STRIPS 28
#define CLOCK_MHZ 80

/* ---- memory Blood uses ---- */
#define STACKS 5
static const uint16_t stack_bytes[STACKS] = {0, 4608, 2560, 1024, 1024}; /* the first one's is inside blood_ram */
U8 blood_ram[BLOOD_RAM_BYTES] __attribute__((aligned(16)));
wasmMemory blood_memory = {.data = blood_ram, .size = 0x100000000ull};
DRAM_ATTR __attribute__((aligned(16))) uint32_t hw_page[512];
DMA_ATTR __attribute__((aligned(16))) uint8_t hw_strips[STRIP_COUNT][STRIP_BYTES];
portMUX_TYPE hw_mux = portMUX_INITIALIZER_UNLOCKED;

/* One instance per thread of control: the same memory, a stack of its own. */
enum { AT_FRAME, AT_HELPER, AT_AUDIO, AT_BOARD, AT_ISR };
static DRAM_ATTR BloodInstance at[STACKS];
static uint8_t stacks[4608 + 2560 + 1024 + 1024] __attribute__((aligned(16)));

static void blood_begin(void) {
  blood_instantiate(&at[0], NULL);
  uint8_t *top = stacks;
  for (int i = 1; i < STACKS; i++) {
    at[i] = at[0];
    top += stack_bytes[i];
    at[i].g0 = BLOOD_TO_WASM(top);
  }
}

void blood_trap(const char *what, U32 a, U32 b) {
  esp_rom_printf("\nBLOOD TRAP %s (%u, %u) on core %d in %s\n", what, (unsigned)a, (unsigned)b, xPortGetCoreID(),
                 xPortInIsrContext() ? "an interrupt" : pcTaskGetName(NULL));
  abort();
}
void trap(Trap t) { blood_trap("wasm", (U32)t, 0); }

/* ---- small services ---- */
void hw_log(uint32_t what, uint32_t n, uint32_t v) { printf("%.*s %u\n", (int)n, (char *)BLOOD_FROM_WASM(what), (unsigned)v); }

static int dma_channel;
uint32_t hw_dma_claim(void) {
  gdma_channel_alloc_config_t c = {.direction = GDMA_CHANNEL_DIRECTION_TX};
  gdma_channel_handle_t h;
  ESP_ERROR_CHECK(gdma_new_ahb_channel(&c, &h));
  ESP_ERROR_CHECK(gdma_get_channel_id(h, &dma_channel));
  return (uint32_t)dma_channel;
}

static i2c_master_bus_handle_t i2c;
static struct { uint8_t addr; i2c_master_dev_handle_t h; } devs[10];
static i2c_master_dev_handle_t dev(uint32_t a) {
  int i = 0;
  while (devs[i].h) { if (devs[i].addr == a) return devs[i].h; i++; }
  i2c_device_config_t c = {.device_address = a, .scl_speed_hz = 400000};
  devs[i].addr = a;
  ESP_ERROR_CHECK(i2c_master_bus_add_device(i2c, &c, &devs[i].h));
  return devs[i].h;
}
uint32_t hw_i2c_probe(uint32_t a) { return i2c_master_probe(i2c, a, 50) != ESP_OK; }
uint32_t hw_i2c_write(uint32_t a, uint32_t r, uint32_t v) {
  uint8_t b[2] = {r, v};
  return i2c_master_transmit(dev(a), b, 2, 20) != ESP_OK;
}
uint32_t hw_i2c_read(uint32_t a, uint32_t r, uint32_t out, uint32_t n) {
  uint8_t b = r;
  return i2c_master_transmit_receive(dev(a), &b, 1, BLOOD_FROM_WASM(out), n, 20) != ESP_OK;
}

/* ---- the app's memory: internal RAM for what every pixel or sample touches ---- */
extern const uint8_t assets_start[], assets_end[];
#define ART BLOOD_TO_WASM(assets_start), (U32)(assets_end - assets_start)
static uint8_t app[21 * 1024] __attribute__((aligned(16)));
static uint8_t synth[1024] __attribute__((aligned(16)));
static DRAM_ATTR uint16_t lut[4096] __attribute__((aligned(16)));
static DRAM_ATTR uint8_t ink[2][368 * 16] __attribute__((aligned(16)));
static float *verb, *delay_line; /* PSRAM: read and written in order, so the cache hides it */

/* The show's light. Set aside for good: after a wireless scan there may be no room left. */
static DRAM_ATTR uint8_t sky[16384] __attribute__((aligned(16)));
#define SKY BLOOD_TO_WASM(sky), sizeof sky

/* ---- filming: tools/film.py asks for a frame at a time, and between two frames no time passes ----
   A frame is exactly 1/60 s. The synth runs up to it, the app takes one step, the panel is drawn as always, and what the
   panel was sent goes over USB with the sound. */
#define PIXELS (STRIPS * STRIP_BYTES / 2)
#define FILM_BLOCKS 24
static struct {
  volatile bool on, picture; /* picture: this frame is wanted, not only its sound */
  uint32_t n, touch;
  uint16_t *now, *before, *packed;
  int16_t *pcm;
  struct { char mark[4]; uint32_t n, samples, packed, crc; } head;
  SemaphoreHandle_t go, sound_go, sound_done, done;
} film;

/* Runs of pixels, each after a word with its length and, in the top two bits, its kind: 0 as four to the left (the dither
   repeats after four), 1 as in the frame before, 2 as they come. */
static uint32_t film_pack(void) {
  const uint16_t *a = film.now, *b = film.before;
  uint16_t *o = film.packed;
  int i = 0, from = 0;
  for (;;) {
    int l = i, p = i;
    if (i >= 4) while (l < PIXELS && a[l] == a[l - 4]) l++;
    while (p < PIXELS && a[p] == b[p]) p++;
    const int to = l > p ? l : p;
    if (i < PIXELS && to - i < 3) { i++; continue; }
    while (from < i) {
      const int k = i - from < 16383 ? i - from : 16383;
      *o++ = 2 << 14 | k;
      memcpy(o, a + from, k * 2), o += k, from += k;
    }
    while (from < to) {
      const int k = to - from < 16383 ? to - from : 16383;
      *o++ = (l > p ? 0 : 1) << 14 | k, from += k;
    }
    if (to >= PIXELS) return (uint8_t *)o - (uint8_t *)film.packed;
    i = to;
  }
}

static void film_write(const void *from, uint32_t n) {
  for (uint32_t o = 0; o < n; o += 1024) usb_serial_jtag_write_bytes((const uint8_t *)from + o, n - o < 1024 ? n - o : 1024, portMAX_DELAY);
}
static void film_send(void) {
  film_write(&film.head, sizeof film.head);
  film_write(film.pcm, film.head.samples * 2);
  film_write(film.packed, film.head.packed);
}

/* ---- touch and motion: one task owns the slow chips ---- */
static volatile uint32_t touch_word, fake_touch, fake_until;
static volatile bool fake_on, boot_down;
static volatile uint32_t fake_boot; /* the console pressed it: polls left */
static volatile float grav[3] = {0, 1, 0};
static TaskHandle_t board_h;
static uint32_t touch_chip;
static void IRAM_ATTR touch_isr(void *arg) {
  BaseType_t woken = pdFALSE;
  vTaskNotifyGiveFromISR(board_h, &woken);
  if (woken) portYIELD_FROM_ISR();
}
static void board_task(void *arg) {
  BloodInstance *in = &at[AT_BOARD];
  drip_touch_init(in, touch_chip);
  const bool motion = drip_motion_init(in);
  printf("motion sensor: %s\n", motion ? "ok" : "not found");
  gpio_config_t io = {.pin_bit_mask = 1ull << PIN_TOUCH, .mode = GPIO_MODE_INPUT, .pull_up_en = 1, .intr_type = GPIO_INTR_NEGEDGE};
  gpio_config(&io);
  gpio_isr_handler_add(PIN_TOUCH, touch_isr, NULL);
  gpio_config_t boot = {.pin_bit_mask = 1ull << PIN_BOOT, .mode = GPIO_MODE_INPUT, .pull_up_en = 1};
  gpio_config(&boot);
  uint32_t boot_since = 0;
  uint32_t last_report = 0, last_motion = 0;
  static int32_t g[3];
  for (;;) {
    if (ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(8))) {
      touch_word = drip_touch_read(in, touch_chip);
      last_report = hw_micros();
    } else if (touch_word && hw_micros() - last_report > 60000) touch_word = 0;
    /* The BOOT button, low when pressed. A change counts once it has lasted 20 ms. */
    const bool pressed = !gpio_get_level(PIN_BOOT) || fake_boot;
    if (pressed == boot_down) boot_since = hw_micros();
    else if (hw_micros() - boot_since > 20000) boot_down = pressed;
    if (fake_boot) fake_boot--;
    if (motion && hw_micros() - last_motion > 12000) {
      last_motion = hw_micros();
      if (drip_motion_read(in, BLOOD_TO_WASM(g), 3)) {
        /* The chip sits on the back: its +X points up the screen, +Y to the right. It reads +1 g on the side facing up,
           so what is "down" on the screen is +X, and what is "right" is -Y. */
        grav[0] = -g[1] / 8192.0f, grav[1] = g[0] / 8192.0f, grav[2] = g[2] / 8192.0f;
      }
    }
  }
}

/* ---- sound ---- */
static i2s_chan_handle_t tx, rx;
static DRAM_ATTR volatile uint32_t sent;
static volatile uint32_t audio_us, audio_blocks, underruns;
static int16_t mic_ring[1024];
static volatile uint32_t mic_at;
static bool IRAM_ATTR on_sent(i2s_chan_handle_t h, i2s_event_data_t *e, void *ctx) {
  sent += 128;
  return false;
}
static void audio_task(void *arg) {
  BloodInstance *in = &at[AT_AUDIO];
  static int16_t mono[64], st[128], got[256];
  drip_audio_power(in);
  vTaskDelay(pdMS_TO_TICKS(5));
  i2s_chan_config_t cc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
  cc.dma_desc_num = 6, cc.dma_frame_num = 128, cc.auto_clear = true;
  ESP_ERROR_CHECK(i2s_new_channel(&cc, &tx, &rx));
  i2s_std_config_t sc = {.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(RATE),
                         .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
                         .gpio_cfg = {.mclk = 16, .bclk = 9, .ws = 45, .dout = 8, .din = 10}};
  ESP_ERROR_CHECK(i2s_channel_init_std_mode(tx, &sc));
  ESP_ERROR_CHECK(i2s_channel_init_std_mode(rx, &sc));
  i2s_event_callbacks_t cb = {.on_sent = on_sent};
  i2s_channel_register_event_callback(tx, &cb, NULL);
  i2s_channel_enable(tx);
  i2s_channel_enable(rx);
  const bool codec = drip_codec_init(in);
  printf("codec: %s\n", codec ? "ES8311 ok" : "NOT FOUND");
  size_t n;
  for (int i = 0; i < 40; i++) i2s_channel_write(tx, st, sizeof st, &n, portMAX_DELAY); /* zeros first: no pop */
  gpio_set_direction(PIN_AMP, GPIO_MODE_OUTPUT);
  gpio_set_level(PIN_AMP, 1);
  uint32_t made = 0, base = sent - 6 * 128, film_base = 0;
  for (;;) {
    if (film.on) { /* all that is heard by the middle of the frame, and a little more; none of it goes to the speaker */
      if (xSemaphoreTake(film.sound_go, pdMS_TO_TICKS(50)) != pdTRUE) continue;
      if (!film.n) film_base = made;
      const uint32_t at_frame = film.n * (uint64_t)RATE / 60;
      film.head.samples = 0;
      while (made - film_base < at_frame + 267 + 128 && film.head.samples < FILM_BLOCKS * 64) {
        drip_audio_block(in, BLOOD_TO_WASM(synth), BLOOD_TO_WASM(delay_line), 16384, BLOOD_TO_WASM(verb), 8192, BLOOD_TO_WASM(mono), 64);
        memcpy(film.pcm + film.head.samples, mono, sizeof mono);
        film.head.samples += 64, made += 64;
      }
      hw_page[73] = film_base + at_frame + 267 - 800; /* the picture looks 800 samples ahead: see src/link.blood */
      xSemaphoreGive(film.sound_done);
      continue;
    }
    const uint32_t t0 = esp_cpu_get_cycle_count();
    drip_audio_block(in, BLOOD_TO_WASM(synth), BLOOD_TO_WASM(delay_line), 16384, BLOOD_TO_WASM(verb), 8192, BLOOD_TO_WASM(mono), 64);
    audio_us += esp_cpu_get_cycle_count() - t0, audio_blocks++;
    for (int i = 0; i < 64; i++) st[2 * i] = st[2 * i + 1] = mono[i];
    i2s_channel_write(tx, st, sizeof st, &n, portMAX_DELAY);
    made += 64;
    if ((int32_t)(sent - base - made) > 0) base = sent - made, underruns++; /* it played silence: line up again */
    hw_page[73] = sent - base;
    while (i2s_channel_read(rx, got, sizeof got, &n, 0) == ESP_OK && n)
      for (int i = 0; i < n / 4; i++) mic_ring[mic_at++ & 1023] = (got[2 * i] + got[2 * i + 1]) / 2;
  }
}

/* ---- display plumbing ---- */
static SemaphoreHandle_t strips_free, helper_go, helper_done;
static TaskHandle_t frame_task_h;
static DRAM_ATTR volatile uint32_t te_seen;

static void IRAM_ATTR dma_isr(void *arg) {
  BaseType_t woken = pdFALSE;
  if (drip_panel_dma_isr(&at[AT_ISR])) xSemaphoreGiveFromISR(strips_free, &woken);
  if (woken) portYIELD_FROM_ISR();
}
static void IRAM_ATTR te_isr(void *arg) {
  BaseType_t woken = pdFALSE;
  if (drip_panel_te_isr(&at[AT_ISR], hw_micros(), gpio_get_level(PIN_TE))) {
    te_seen++;
    if (frame_task_h) vTaskNotifyGiveFromISR(frame_task_h, &woken);
  }
  if (woken) portYIELD_FROM_ISR();
}

static void wait_until(uint32_t t) {
  for (;;) {
    int32_t left = (int32_t)(t - hw_micros());
    if (left <= 0 || left > 40000) return;
    if (left > 1500) vTaskDelay(left / 1000 - 0);
  }
}

/* A frame is 28 strips. Both cores take the next undrawn strip, draw it into its buffer, and send in order.
   Strip s has buffer s % 4, and only a core that holds a free buffer may take a strip. Strips go out in order, so the
   buffers come free in order, and the one a new strip gets is always the one that came free. (Buffers used to be handed
   out on their own count: when the cores took strip and buffer in a different order, one was drawn over while it was
   still on its way to the panel. It showed as a line of the next frame's top at the bottom of the screen.) */
_Static_assert(STRIPS % STRIP_COUNT == 0, "a frame has to start with the first buffer");
static struct {
  volatile uint32_t next, turn;
  uint32_t start, period, t;
} job;
static SemaphoreHandle_t turn_changed[2];
static uint32_t busy_us[2];

static void draw_strips(int core, BloodInstance *in) {
  for (;;) {
    if (__atomic_load_n(&job.next, __ATOMIC_RELAXED) >= STRIPS) return;
    while (xSemaphoreTake(strips_free, pdMS_TO_TICKS(4)) != pdTRUE)
      if (drip_panel_rescue(in)) xSemaphoreGive(strips_free);
    const uint32_t s = __atomic_fetch_add(&job.next, 1, __ATOMIC_RELAXED);
    if (s >= STRIPS) { xSemaphoreGive(strips_free); return; }
    const uint32_t b = s % STRIP_COUNT;
    const uint32_t t0 = hw_micros();
    drip_draw(in, BLOOD_TO_WASM(app), s * 16, BLOOD_TO_WASM(ink[core]), sizeof ink[core], ART, SKY);
    drip_dither(in, BLOOD_TO_WASM(ink[core]), sizeof ink[core] / 4, BLOOD_TO_WASM(lut), 4096, BLOOD_TO_WASM(hw_strips[b]), STRIP_BYTES / 4);
    busy_us[core] += hw_micros() - t0;
    if (film.picture) memcpy((uint8_t *)film.now + s * STRIP_BYTES, hw_strips[b], STRIP_BYTES);
    while (__atomic_load_n(&job.turn, __ATOMIC_ACQUIRE) != s) xSemaphoreTake(turn_changed[core], 1);
    wait_until(drip_panel_passed(in, job.start, job.period, s * 16));
    drip_panel_send(in, b, s * 16);
    __atomic_store_n(&job.turn, s + 1, __ATOMIC_RELEASE);
    xSemaphoreGive(turn_changed[!core]);
  }
}

static void helper_task(void *arg) {
  for (;;) {
    xSemaphoreTake(helper_go, portMAX_DELAY);
    draw_strips(0, &at[AT_HELPER]);
    xSemaphoreGive(helper_done);
  }
}

typedef struct { float dt; uint32_t touch; float ax, ay, az; uint32_t nets, scan, boot; } Input;
static volatile int want_scene = -1;
static volatile bool want_shot, shot_ready, want_bench, verbose = true;
static uint16_t *shot;

/* Everything Blood should know, then one step of the app. */
static void step(float dt) {
  BloodInstance *in = &at[AT_FRAME];
  static Input i;
  static int16_t pcm[512];
  static AirItem it;
  static bool mic_on;
  if (fake_on && (int32_t)(hw_micros() - fake_until) > 0) fake_on = false;
  i.dt = dt, i.touch = fake_on ? fake_touch : touch_word;
  i.ax = grav[0], i.ay = grav[1], i.az = grav[2], i.scan = air_state, i.boot = boot_down;
  if (film.on) i.touch = film.touch, i.ax = 0, i.ay = 1, i.az = 0, i.boot = 0; /* held upright, and still */
  if (want_scene >= 0) drip_goto(in, BLOOD_TO_WASM(app), want_scene), want_scene = -1;
  for (int k = 0; k < 4 && xQueueReceive(air_found, &it, 0); k++)
    drip_found(in, BLOOD_TO_WASM(app), BLOOD_TO_WASM(it.name), it.len, it.kind, it.rssi, it.key);
  if (mic_on) {
    const uint32_t end = mic_at;
    for (int k = 0; k < 512; k++) pcm[k] = mic_ring[(end - 512 + k) & 1023];
    drip_hear(in, BLOOD_TO_WASM(app), BLOOD_TO_WASM(pcm), 512);
  }
  const uint32_t wants = drip_update(in, BLOOD_TO_WASM(app), BLOOD_TO_WASM(&i), BLOOD_TO_WASM(lut), 4096, SKY);
  mic_on = wants & 1, air_wanted = wants & 2;
}

static void frame_task(void *arg) {
  frame_task_h = xTaskGetCurrentTaskHandle();
  BloodInstance *in = &at[AT_FRAME];
  uint32_t last = 0, frames = 0, missed = 0, fps = 590, report = hw_micros(), worst = 0, up = 0;
  struct { uint32_t count, start, period; } scan;
  for (;;) {
    const bool filming = film.on;
    if (filming) {
      xSemaphoreTake(film.go, portMAX_DELAY);
      if (!film.on) { last = 0; continue; }
      xSemaphoreGive(film.sound_go);
      xSemaphoreTake(film.sound_done, portMAX_DELAY);
    }
    drip_panel_scan(in, BLOOD_TO_WASM(&scan));
    if (filming) last = scan.count;
    while (scan.count == last) {
      if (!ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(100))) { printf("no TE signal from the panel\n"); break; }
      drip_panel_scan(in, BLOOD_TO_WASM(&scan));
    }
    const uint32_t late = last ? scan.count - last - 1 : 0;
    missed += late;
    const uint32_t passes = last ? scan.count - last : 1;
    last = scan.count;
    const uint32_t t0 = hw_micros();
    step(filming ? 1 / 60.0f : passes * scan.period * 1e-6f);
    up += hw_micros() - t0;
    job.start = scan.start, job.period = scan.period;
    job.turn = 0;
    __atomic_store_n(&job.next, 0, __ATOMIC_RELEASE);
    xSemaphoreGive(helper_go);
    draw_strips(1, in);
    xSemaphoreTake(helper_done, portMAX_DELAY);
    if (filming) xSemaphoreGive(film.done);
    const uint32_t took = hw_micros() - t0;
    if (took > worst) worst = took;
    frames++;
    if (want_bench) { /* cycles a pixel for each primitive over the whole screen, this core, the other one idle */
      static const char *const name[] = {"clear", "wash", "ring", "torn", "screen", "text", "print", "sprites", "dither"};
      for (int k = 0; k < 9; k++) {
        const uint32_t c0 = esp_cpu_get_cycle_count();
        for (int s = 0; s < STRIPS; s++)
          if (k < 8) drip_bench(in, BLOOD_TO_WASM(app), k, s * 16, BLOOD_TO_WASM(ink[1]), sizeof ink[1], ART);
          else drip_dither(in, BLOOD_TO_WASM(ink[1]), sizeof ink[1] / 4, BLOOD_TO_WASM(lut), 4096, BLOOD_TO_WASM(hw_strips[0]), STRIP_BYTES / 4);
        const uint32_t c = esp_cpu_get_cycle_count() - c0;
        printf("bench %-8s %6u us  %2u.%u cycles/px\n", name[k], (unsigned)c / 240, (unsigned)(c / 164864), (unsigned)(c * 10ull / 164864 % 10));
      }
      static const char *const task[] = {"frame", "helper", "audio", "board", "console", "air", "nimble_host"};
      for (int k = 0; k < 7; k++) { TaskHandle_t t = xTaskGetHandle(task[k]); if (t) printf("stack %s %u bytes never used\n", task[k], (unsigned)uxTaskGetStackHighWaterMark(t)); }
      uint8_t *base = stacks;
      for (int k = 1; k < STACKS; base += stack_bytes[k++]) { int n = 0; while (n < stack_bytes[k] && !base[n]) n++; printf("blood stack %d: %d of %d bytes never used\n", k, n, stack_bytes[k]); }
      want_bench = false, last = 0;
    }
    if (want_shot) {
      for (int s = 0; s < STRIPS; s++) {
        drip_draw(in, BLOOD_TO_WASM(app), s * 16, BLOOD_TO_WASM(ink[1]), sizeof ink[1], ART, SKY);
        drip_dither(in, BLOOD_TO_WASM(ink[1]), sizeof ink[1] / 4, BLOOD_TO_WASM(lut), 4096, BLOOD_TO_WASM((uint8_t *)shot + s * STRIP_BYTES), STRIP_BYTES / 4);
      }
      want_shot = false, shot_ready = true, last = 0;
    }
    if (hw_micros() - report >= 1000000) {
      const uint32_t span = hw_micros() - report;
      fps = frames * 10000000ull / span;
      const uint32_t load = audio_us / (span * 240 / 1000);
      if (verbose)
        printf("fps %u.%u missed %u | update %u draw %u+%u us, worst %u | synth %u.%u%% underruns %u | stalls %u heap %u | g %.2f %.2f %.2f\n",
               (unsigned)fps / 10, (unsigned)fps % 10, (unsigned)missed, (unsigned)(up / frames), (unsigned)(busy_us[0] / frames),
               (unsigned)(busy_us[1] / frames), (unsigned)worst, (unsigned)load / 10, (unsigned)load % 10, (unsigned)underruns,
               (unsigned)drip_panel_stalls(in), (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), grav[0], grav[1], grav[2]);
      report = hw_micros(), frames = missed = worst = up = busy_us[0] = busy_us[1] = 0;
      audio_us = audio_blocks = 0;
    }
  }
}

static void film_frame(uint32_t touch, bool picture) {
  static bool talks;
  if (!film.pcm) {
    film.now = heap_caps_malloc(PIXELS * 2, MALLOC_CAP_SPIRAM), film.before = heap_caps_malloc(PIXELS * 2, MALLOC_CAP_SPIRAM);
    film.packed = heap_caps_malloc(PIXELS * 2 + 256, MALLOC_CAP_SPIRAM), film.pcm = heap_caps_malloc(FILM_BLOCKS * 128, MALLOC_CAP_SPIRAM);
    film.go = xSemaphoreCreateBinary(), film.sound_go = xSemaphoreCreateBinary();
    film.sound_done = xSemaphoreCreateBinary(), film.done = xSemaphoreCreateBinary();
  }
  if (!film.on) {
    talks = verbose, verbose = false;
    vTaskDelay(pdMS_TO_TICKS(30));
    memset(film.before, 0, PIXELS * 2);
    memset(mic_ring, 0, sizeof mic_ring);
    memcpy(film.head.mark, "FILM", 4);
    film.n = 0, film.on = true;
  }
  const bool last = touch == ~0u;
  film.touch = last ? 0 : touch, film.picture = picture;
  xSemaphoreGive(film.go);
  xSemaphoreTake(film.done, portMAX_DELAY);
  film.head.n = film.n++;
  film.head.packed = picture ? film_pack() : 0;
  film.head.crc = esp_rom_crc32_le(0, (uint8_t *)film.pcm, film.head.samples * 2);
  if (picture) {
    film.head.crc = esp_rom_crc32_le(film.head.crc, (uint8_t *)film.now, PIXELS * 2);
    uint16_t *const old = film.before;
    film.before = film.now, film.now = old;
  }
  film_send();
  if (last) film.on = film.picture = false, verbose = talks, xSemaphoreGive(film.go); /* the last one */
}

/* ---- serial console: "scene 0-4", "bar N", "boot" (press it), "bench", "tap X Y [MS]", "shot", "quiet", "stats", and
   "film TOUCH PICTURE" (hex, 0 or 1) with "film again" ---- */
static void console_task(void *arg) {
  static char line[64];
  int n = 0;
  for (;;) {
    char c;
    if (usb_serial_jtag_read_bytes(&c, 1, portMAX_DELAY) != 1) continue;
    if (c != '\n' && c != '\r') { if (n < 63) line[n++] = c; continue; }
    line[n] = 0, n = 0;
    int a, b, ms = 60;
    unsigned word;
    if (sscanf(line, "scene %d", &a) == 1) hw_page[75] = 0, want_scene = a;
    else if (sscanf(line, "bar %d", &a) == 1) hw_page[75] = a, want_scene = 4; /* the show from bar A (0 to 18) */
    else if (sscanf(line, "tap %d %d %d", &a, &b, &ms) >= 2) fake_touch = 0x80000000u | a << 16 | b, fake_until = hw_micros() + ms * 1000, fake_on = true;
    else if (sscanf(line, "film %x %d", &word, &a) == 2) film_frame(word, a);
    else if (!strcmp(line, "film again")) film_send();
    else if (!strcmp(line, "boot")) fake_boot = 12;
    else if (!strcmp(line, "bench")) want_bench = true;
    else if (!strcmp(line, "quiet")) verbose = false;
    else if (!strcmp(line, "stats")) verbose = true;
    else if (!strcmp(line, "shot")) {
      if (!shot) shot = heap_caps_malloc(368 * 448 * 2, MALLOC_CAP_SPIRAM);
      want_shot = true;
      while (!shot_ready) vTaskDelay(5);
      shot_ready = false;
      const bool v = verbose;
      verbose = false;
      vTaskDelay(pdMS_TO_TICKS(30));
      printf("\nSHOT\n");
      fflush(stdout);
      vTaskDelay(pdMS_TO_TICKS(30));
      for (int o = 0; o < 368 * 448 * 2; o += 1024) usb_serial_jtag_write_bytes((uint8_t *)shot + o, 368 * 448 * 2 - o < 1024 ? 368 * 448 * 2 - o : 1024, portMAX_DELAY);
      verbose = v;
    }
  }
}

static void display_start(void *arg) {
  /* On core 1, so both display interrupts live there. */
  BloodInstance *in = &at[AT_FRAME];
  drip_panel_init(in, touch_chip == 0x38 ? 0 : 16, touch_chip == 0x38 ? 40 : CLOCK_MHZ);
  drip_start(in, BLOOD_TO_WASM(app), BLOOD_TO_WASM(lut), 4096);
  strips_free = xSemaphoreCreateCounting(STRIP_COUNT, STRIP_COUNT);
  helper_go = xSemaphoreCreateBinary(), helper_done = xSemaphoreCreateBinary();
  turn_changed[0] = xSemaphoreCreateBinary(), turn_changed[1] = xSemaphoreCreateBinary();
  intr_handle_t h;
  ESP_ERROR_CHECK(esp_intr_alloc(ETS_DMA_OUT_CH0_INTR_SOURCE + dma_channel, 0, dma_isr, NULL, &h));
  gpio_config_t te = {.pin_bit_mask = 1ull << PIN_TE, .mode = GPIO_MODE_INPUT, .intr_type = GPIO_INTR_ANYEDGE};
  gpio_config(&te);
  gpio_install_isr_service(0);
  gpio_isr_handler_add(PIN_TE, te_isr, NULL);
  xTaskCreatePinnedToCore(helper_task, "helper", 3072, NULL, 10, NULL, 0);
  xTaskCreatePinnedToCore(board_task, "board", 3072, NULL, 12, &board_h, 0);
  xTaskCreatePinnedToCore(audio_task, "audio", 3584, NULL, 15, NULL, 0);
  air_begin();
  xTaskCreatePinnedToCore(console_task, "console", 3072, NULL, 2, NULL, 0);
  frame_task(NULL);
}

void app_main(void) {
  esp_task_wdt_deinit();
  usb_serial_jtag_driver_config_t uc = {.tx_buffer_size = 2048, .rx_buffer_size = 256};
  usb_serial_jtag_driver_install(&uc);
  printf("\ndrip: up at %u ms, reset reason %d\n", (unsigned)(hw_micros() / 1000), esp_reset_reason());
  blood_begin();
  if (drip_app_size(&at[0]) > sizeof app || drip_audio_size(&at[0]) > sizeof synth) blood_trap("app or synth outgrew its memory", drip_app_size(&at[0]), drip_audio_size(&at[0]));
  delay_line = heap_caps_calloc(16384, sizeof(float), MALLOC_CAP_SPIRAM);
  verb = heap_caps_calloc(8192, sizeof(float), MALLOC_CAP_SPIRAM);
  hw_page[77] = esp_random();
  drip_audio_start(&at[0], BLOOD_TO_WASM(synth));
  i2c_master_bus_config_t bc = {.i2c_port = 0, .sda_io_num = 15, .scl_io_num = 14, .clk_source = I2C_CLK_SRC_DEFAULT,
                                .glitch_ignore_cnt = 7, .flags.enable_internal_pullup = 1};
  ESP_ERROR_CHECK(i2c_new_master_bus(&bc, &i2c));
  touch_chip = drip_board_init(&at[AT_BOARD]);
  printf("board: %s\n", touch_chip == 0x15 ? "V2 (CO5300, CST820)" : touch_chip == 0x38 ? "V1 (SH8601, FT3168)" : "touch chip silent, taken as V2");
  xTaskCreatePinnedToCore(display_start, "frame", 4608, NULL, 5, NULL, 1);
  vTaskDelete(NULL);
}
