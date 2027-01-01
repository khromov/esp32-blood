/* The ESP32-S3's 128-bit vector unit ("PIE", the ee.* instructions) for code written in Blood.

   1. pie_fill and pie_copy do every memory.fill and memory.copy in the program, whatever it is: nothing to ask for.
   2. tools/wasm2c.py puts each of the other kernels in front of the Blood function it stands for (its table PIE). Same
      arguments, and exactly the same result: port/pie_test.c compares them (`make test-pie`). Returning 0 means "not with
      these buffers", and the Blood code runs instead.

   GCC does not know the q registers and never touches them, but each piece of assembly here loads what it needs itself.
   FreeRTOS saves them on a task switch, and never in an interrupt: there a kernel would panic, or spoil a task's registers.
   A 128-bit load or store ignores the low four address bits instead of failing. So sources are read with ee.ld.128.usar
   and ee.src.q, which join two blocks (and may read up to 16 bytes around the source), and what a kernel stores are whole
   blocks with the pixels outside the span as they were. Two cores must not draw into one block at once. */
#pragma once
typedef struct { U32 at, pad; U64 len; } PieMut; /* how Blood passes a `mut` slice */
#define PIE_MUT(a) ((const PieMut *)BLOOD_FROM_WASM(a))
#define PIE_ALIGNED(a) ((((a) + BLOOD_OFF) & 15) == 0)
#define PIE_INLINE static inline __attribute__((always_inline))
typedef uint32_t __attribute__((may_alias)) PieWord; /* 32 bits at any address: the chip splits what is not aligned */

/* ---- memory.fill, memory.copy ----
   The first and last 16 bytes go by words, at any address, and the blocks in between by the vector unit. */
#define PIE_WORTH 32 /* bytes */
static __attribute__((noinline)) BLOOD_HOT void pie_fill(uint8_t *to, U32 v, U32 n) {
  const U32 w = (v & 255) * 0x01010101;
  PieWord *a = (PieWord *)to, *z = (PieWord *)(to + n - 16);
  a[0] = w, a[1] = w, a[2] = w, a[3] = w, z[0] = w, z[1] = w, z[2] = w, z[3] = w;
  uint8_t *block = (uint8_t *)(((uintptr_t)to + 15) & ~15);
  __asm__ volatile("ee.vldbc.32 q0, %1\n loopnez %2, 1f\n ee.vst.128.ip q0, %0, 16\n 1:" : "+r"(block) : "r"(&w), "r"((to + n - block) >> 4) : "memory");
}
static __attribute__((noinline)) BLOOD_HOT void pie_copy(uint8_t *to, const uint8_t *from, U32 n) {
  const PieWord *p = (const PieWord *)from, *q = (const PieWord *)(from + n - 16);
  PieWord *a = (PieWord *)to, *z = (PieWord *)(to + n - 16);
  a[0] = p[0], a[1] = p[1], a[2] = p[2], a[3] = p[3], z[0] = q[0], z[1] = q[1], z[2] = q[2], z[3] = q[3];
  uint8_t *block = (uint8_t *)(((uintptr_t)to + 15) & ~15);
  const uint8_t *s = from + (block - to);
  const U32 blocks = (to + n - block) >> 4;
  /* Never a block that holds nothing of the source: behind it there may be no memory. */
  if (((uintptr_t)s & 15) == 0)
    __asm__ volatile("loopnez %2, 1f\n ee.vld.128.ip q0, %1, 16\n ee.vst.128.ip q0, %0, 16\n 1:" : "+r"(block), "+r"(s) : "r"(blocks) : "memory");
  else
    __asm__ volatile("ee.ld.128.usar.ip q0, %1, 16\n loopnez %2, 1f\n ee.vld.128.ip q1, %1, 16\n ee.src.q.qup q2, q0, q1\n ee.vst.128.ip q2, %0, 16\n 1:"
                     : "+r"(block), "+r"(s) : "r"(blocks) : "memory");
}
PIE_INLINE void blood_fill(uint8_t *to, U32 v, U32 n) {
  if (n >= PIE_WORTH && !xPortInIsrContext()) pie_fill(to, v, n);
  else memset(to, v, n);
}
PIE_INLINE void blood_copy(uint8_t *to, const uint8_t *from, U32 n) {
  const U32 apart = to > from ? to - from : from - to;
  if (n >= PIE_WORTH && apart >= n && !xPortInIsrContext()) pie_copy(to, from, n);
  else memmove(to, from, n);
}
#define wasmMemoryFill(m, d, v, n) blood_fill(BLOOD_FROM_WASM(d), v, n)
#define wasmMemoryCopy(dm, sm, d, s, n) blood_copy(BLOOD_FROM_WASM(d), BLOOD_FROM_WASM(s), n)

/* What to add to a table's address for ee.ldxq.32. The chip reads table + 4 * index, as the manual says; Espressif's QEMU
   reads the word before that. So ask the machine: word 1 or word 0? */
PIE_INLINE U32 pie_ldxq_bias(void) {
  const uint32_t probe[2] = {4, 0};
  U32 bias;
  __asm__ volatile("ee.movi.32.q q0, %1, 0\n ee.ldxq.32 q1, q0, %2, 0, 0\n ee.movi.32.a q1, %0, 0" : "=r"(bias) : "r"(1), "r"(probe), "m"(probe));
  return bias;
}

/* ---- drip_dither: 8-bit inks to RGB565 through eight tables of 256 words, two for each row of a 4 x 4 screen ----
   A word holds the colours of two neighbouring cells. ee.ldxq.32 fetches one word at table + 4 * index, the index being a
   16-bit lane. Even pixels keep the low half of their word, odd ones the high half. 27 instructions for 16 pixels. */
PIE_INLINE int pie_dither(U32 ink, U32 inks, U32 lut, U32 luts, U32 out, U32 outs) {
  if (inks != 1472 || luts != 4096 || outs != 2944 || !PIE_ALIGNED(ink) || !PIE_ALIGNED(lut) || !PIE_ALIGNED(out)) return 0;
  const uint8_t *from = BLOOD_FROM_WASM(ink), *tables = (const uint8_t *)BLOOD_FROM_WASM(lut) + pie_ldxq_bias();
  uint8_t *to = BLOOD_FROM_WASM(out);
  const uint32_t low = 0xffff;
  __asm__ volatile("ee.vldbc.32 q6, %0\n ee.notq q7, q6" :: "r"(&low), "m"(low));
  for (int row = 0; row < 16; row++) {
    const uint8_t *a = tables + (row & 3) * 2048, *b = a + 1024;
    int any;
    /* Much of the picture is black, and black needs no tables: the sum of all squares is 0 only then. */
    __asm__ volatile(
        "ee.zero.q q0\n ee.zero.accx\n loopnez %2, 1f\n"
        "ee.vmulas.u8.accx.ld.ip q0, %1, 16, q0, q0\n 1:\n"
        "ee.vmulas.u8.accx q0, q0\n movi %0, 0\n ee.srs.accx %0, %0, 0"
        : "=&r"(any), "+r"(from) : "r"(23) : "memory");
    if (!any) {
      __asm__ volatile("ee.zero.q q0\n loopnez %1, 1f\n ee.vst.128.ip q0, %0, 16\n 1:" : "+r"(to) : "r"(46) : "memory");
      continue;
    }
    from -= 368;
    __asm__ volatile(
        "loopnez %4, 1f\n"
        "ee.vld.128.ip q0, %0, 16\n ee.zero.q q1\n ee.vzip.8 q0, q1\n" /* 16 inks, each in a 16-bit lane */
        "ee.ldxq.32 q2, q0, %2, 0, 0\n ee.ldxq.32 q2, q0, %3, 1, 2\n ee.ldxq.32 q2, q0, %2, 2, 4\n ee.ldxq.32 q2, q0, %3, 3, 6\n"
        "ee.ldxq.32 q3, q0, %2, 0, 1\n ee.ldxq.32 q3, q0, %3, 1, 3\n ee.ldxq.32 q3, q0, %2, 2, 5\n ee.ldxq.32 q3, q0, %3, 3, 7\n"
        "ee.ldxq.32 q4, q1, %2, 0, 0\n ee.ldxq.32 q4, q1, %3, 1, 2\n ee.ldxq.32 q4, q1, %2, 2, 4\n ee.ldxq.32 q4, q1, %3, 3, 6\n"
        "ee.ldxq.32 q5, q1, %2, 0, 1\n ee.ldxq.32 q5, q1, %3, 1, 3\n ee.ldxq.32 q5, q1, %2, 2, 5\n ee.ldxq.32 q5, q1, %3, 3, 7\n"
        "ee.andq q2, q2, q6\n ee.andq q3, q3, q7\n ee.orq q2, q2, q3\n ee.vst.128.ip q2, %1, 16\n"
        "ee.andq q4, q4, q6\n ee.andq q5, q5, q7\n ee.orq q4, q4, q5\n ee.vst.128.ip q4, %1, 16\n 1:"
        : "+r"(from), "+r"(to) : "r"(a), "r"(b), "r"(23) : "memory");
  }
  return 1;
}

/* ---- edges ----
   Sixteen bytes of this from 16 - head on are a mask without the first `head` bytes of a block; from 16 + tail on, without
   the last `tail`. */
static const uint8_t pie_edge[48] = {[16 ... 31] = 255};

/* For kernels that store every pixel: open keeps the first and the last block, close puts back what is outside the span. */
typedef struct { uint8_t keep[32] __attribute__((aligned(16))); uint8_t *at, *end; int head, tail, blocks; } PieSpan;
PIE_INLINE void pie_open(PieSpan *s, uint8_t *to, int n) {
  s->head = (uintptr_t)to & 15, s->at = to - s->head, s->blocks = (s->head + n + 15) >> 4;
  s->end = s->at + s->blocks * 16 - 16, s->tail = s->end + 16 - to - n;
  __asm__ volatile("ee.vld.128.ip q0, %0, 0\n ee.vld.128.ip q1, %1, 0\n ee.vst.128.ip q0, %2, 16\n ee.vst.128.ip q1, %2, -16" :: "r"(s->at), "r"(s->end), "r"(s->keep) : "memory");
}
PIE_INLINE void pie_patch(uint8_t *block, const uint8_t *keep, const uint8_t *edge) {
  __asm__ volatile(
      "ee.ld.128.usar.ip q0, %0, 16\n ee.vld.128.ip q1, %0, 0\n ee.vld.128.ip q2, %1, 0\n ee.src.q q0, q0, q1\n ee.vld.128.ip q3, %2, 0\n nop\n"
      "ee.xorq q3, q3, q2\n ee.andq q3, q3, q0\n ee.xorq q2, q2, q3\n ee.vst.128.ip q2, %2, 0" : "+r"(edge) : "r"(keep), "r"(block) : "memory");
}
PIE_INLINE void pie_close(const PieSpan *s) {
  if (s->head) pie_patch(s->at, s->keep, pie_edge + 16 - s->head);
  if (s->tail) pie_patch(s->end, s->keep + 16, pie_edge + 16 + s->tail);
}

/* For kernels where a 0 in the source changes nothing: masks for the first block of a row, those between, and the last. */
typedef struct { uint8_t mask[3][16] __attribute__((aligned(16))); int head, last; } PieEdges;
PIE_INLINE void pie_edges(PieEdges *e, const uint8_t *to, int n) {
  e->head = (uintptr_t)to & 15, e->last = (e->head + n - 1) >> 4;
  const PieWord *a = (const PieWord *)(pie_edge + 16 - e->head), *z = (const PieWord *)(pie_edge + 16 + 16 * (e->last + 1) - e->head - n);
  for (int i = 0; i < 4; i++) ((PieWord *)e->mask[0])[i] = a[i] & (e->last ? ~0u : z[i]), ((PieWord *)e->mask[1])[i] = ~0u, ((PieWord *)e->mask[2])[i] = z[i];
}
#define PIE_EDGE(e, b) ((e).mask[(b) == 0 ? 0 : (b) == (e).last ? 2 : 1])
PIE_INLINE void pie_each(uint8_t *to, const uint8_t *bytes, int n) { /* each byte sixteen times */
  while (n--) __asm__ volatile("ee.vldbc.8 q0, %1\n ee.vst.128.ip q0, %0, 16" : "+r"(to) : "r"(bytes++) : "memory");
}
/* Do `rows` rows of `n` pixels lie inside both, and the strip on a block? */
PIE_INLINE int pie_inside(const PieMut *ink, U32 at, U64 arts, U32 from, U32 stride, U32 n, U32 rows) {
  return n <= 368 && rows <= 1024 && stride <= 65536 && PIE_ALIGNED(ink->at) && (U64)at + (rows - 1) * 368 + n <= ink->len && (U64)from + (rows - 1) * stride + n <= arts;
}

/* ---- gfx.mix_rows: letters, masks and prints, `rows` rows at a time ----
   `mix` for 16 pixels at once, all its cases worked out and the right one picked for each pixel:
     coverage under 8 leaves the pixel, over 247 makes it ink
     two inks of one ramp, or ink on black: from + ((to - from) * coverage >> 8)
     two ramps: one or the other, whichever covers more
   and for ink 0, which is black in both ramps: what is there * (255 - coverage) >> 8. */
#define PIE_COVER /* q0: coverage, 0 outside the span; q2: what is there */ \
  "ee.ld.128.usar.ip q0, %0, 16\n ee.vld.128.ip q1, %0, 0\n ee.vld.128.ip q2, %1, 0\n ee.src.q q0, q0, q1\n ee.vld.128.ip q1, %3, 0\n"
static const uint8_t pie_bare[16] __attribute__((aligned(16))) = {0};
PIE_INLINE int pie_mix_rows(U32 ink, U32 at, U32 art, U64 arts, U32 from, U32 stride, U32 n, U32 rows, U32 fg, U32 grain, U32 y) {
  const PieMut *to = PIE_MUT(ink);
  if (!n || !rows) return 1;
  const uint8_t *bytes = BLOOD_FROM_WASM(art);
  if (!pie_inside(to, at, arts, from, stride, n, rows) || fg > 255) return 0;
  /* Worn ink has to stay in its ramp. The grain of the art is at most 18. */
  if (grain && ((uintptr_t)(bytes + grain) & 15 || (U64)grain + 4096 > arts || (fg & 127) < 32)) return 0;
  PieEdges e;
  uint8_t *o = (uint8_t *)BLOOD_FROM_WASM(to->at) + at;
  const uint8_t *p = bytes + from;
  pie_edges(&e, o, n);
  o -= e.head, p -= e.head;
  uint8_t k[6][16] __attribute__((aligned(16)));
  const uint8_t each[6] = {127, fg & 127, fg & 128, 128, 119, 136};
  pie_each(k[0], each, 6);
  const U32 x = at % 368 - e.head;
  for (U32 r = 0; r < rows; r++, o += 368, p += stride) {
    const uint8_t *s = p, *g = grain ? bytes + grain + (((y + r) & 63) << 6) : pie_bare, *c = k[0];
    uint8_t *d = o;
    if (fg == 0) for (int b = 0; b <= e.last; b++)
      __asm__ volatile(PIE_COVER "ee.vld.128.ip q7, %2, 48\n ee.vld.128.ip q6, %2, 16\n ee.andq q0, q0, q1\n ee.andq q4, q2, q7\n ee.notq q5, q0\n ssai 8\n"
          "ee.vmul.u8 q4, q4, q5\n ee.andq q5, q2, q6\n ee.vld.128.ip q1, %2, 16\n ee.xorq q0, q0, q6\n ee.orq q4, q4, q5\n ee.vld.128.ip q3, %2, -80\n"
          "ee.vcmp.gt.s8 q6, q0, q1\n ee.notq q6, q6\n ee.vcmp.lt.s8 q7, q0, q3\n ee.andq q4, q4, q6\n"
          "ee.xorq q2, q2, q4\n ee.andq q2, q2, q7\n ee.xorq q4, q4, q2\n ee.vst.128.ip q4, %1, 16"
          : "+r"(s), "+r"(d), "+r"(c) : "r"(PIE_EDGE(e, b)) : "memory");
    else for (int b = 0; b <= e.last; b++)
      __asm__ volatile(PIE_COVER "ee.vld.128.ip q7, %2, 16\n ee.vld.128.ip q3, %4, 0\n ee.vld.128.ip q6, %2, 16\n ee.andq q0, q0, q1\n"
          "ee.andq q4, q2, q7\n ee.vsubs.s8 q3, q6, q3\n ee.zero.q q1\n ee.vsubs.s8 q5, q3, q4\n ee.orq q7, q0, q0\n ee.vcmp.lt.s8 q6, q5, q1\n" /* to - from, and its sign */
          "ee.vzip.8 q7, q1\n ee.vzip.8 q5, q6\n ssai 8\n ee.vmul.s16 q5, q5, q7\n ee.vmul.s16 q6, q6, q1\n ee.vld.128.ip q7, %2, 16\n ee.vunzip.8 q5, q6\n"
          "ee.zero.q q1\n ee.vadds.s8 q5, q4, q5\n ee.orq q3, q3, q7\n ee.orq q5, q5, q7\n" /* q3: the ink, q5: the mixture */
          "ee.xorq q7, q2, q7\n ee.vcmp.eq.s8 q4, q4, q1\n ee.vcmp.lt.s8 q7, q7, q1\n ee.notq q4, q4\n ee.vld.128.ip q6, %2, 16\n ee.andq q7, q7, q4\n" /* q7: two ramps */
          "ee.vcmp.lt.s8 q4, q0, q1\n ee.vld.128.ip q1, %2, 16\n ee.xorq q0, q0, q6\n ee.vcmp.gt.s8 q6, q0, q1\n ee.andq q1, q7, q4\n ee.notq q4, q4\n"
          "ee.orq q6, q6, q1\n ee.andq q7, q7, q4\n ee.vld.128.ip q1, %2, -80\n ee.xorq q3, q3, q5\n ee.vcmp.lt.s8 q1, q0, q1\n ee.andq q3, q3, q6\n"
          "ee.orq q7, q7, q1\n ee.xorq q5, q5, q3\n ee.xorq q2, q2, q5\n ee.andq q2, q2, q7\n ee.xorq q5, q5, q2\n ee.vst.128.ip q5, %1, 16"
          : "+r"(s), "+r"(d), "+r"(c) : "r"(PIE_EDGE(e, b)), "r"(grain ? g + ((x + 16 * b) & 63) : g) : "memory");
  }
  return 1;
}

/* ---- gfx.sprite_rows: a source pixel wins if it is over 18 or brighter than what is there ----
   The comparisons are signed, so both sides have their top bit flipped. */
PIE_INLINE int pie_sprite_rows(U32 ink, U32 at, U32 art, U64 arts, U32 from, U32 stride, U32 n, U32 rows) {
  const PieMut *to = PIE_MUT(ink);
  if (!n || !rows) return 1;
  if (!pie_inside(to, at, arts, from, stride, n, rows)) return 0;
  PieEdges e;
  uint8_t *o = (uint8_t *)BLOOD_FROM_WASM(to->at) + at;
  const uint8_t *p = (const uint8_t *)BLOOD_FROM_WASM(art) + from;
  pie_edges(&e, o, n);
  o -= e.head, p -= e.head;
  uint8_t k[2][16] __attribute__((aligned(16)));
  pie_each(k[0], (const uint8_t[]){128, 128 ^ 18}, 2);
  for (U32 r = 0; r < rows; r++, o += 368, p += stride) {
    const uint8_t *s = p, *c = k[0];
    uint8_t *d = o;
    for (int b = 0; b <= e.last; b++)
      __asm__ volatile(PIE_COVER "ee.vld.128.ip q6, %2, 16\n ee.vld.128.ip q7, %2, -16\n ee.andq q0, q0, q1\n ee.xorq q2, q2, q6\n ee.xorq q0, q0, q6\n"
          "ee.vcmp.gt.s8 q4, q0, q7\n ee.vcmp.gt.s8 q5, q0, q2\n ee.orq q4, q4, q5\n ee.xorq q0, q0, q2\n ee.andq q0, q0, q4\n ee.xorq q2, q2, q0\n ee.xorq q2, q2, q6\n"
          "ee.vst.128.ip q2, %1, 16" : "+r"(s), "+r"(d), "+r"(c) : "r"(PIE_EDGE(e, b)) : "memory");
  }
  return 1;
}

/* ---- gfx.screen_row: ink where a row of 8 thresholds, each two pixels wide, is under a level that may rise or fall ----
   10 instructions for 16 pixels. "threshold < level >> 8" is "not level < (threshold + 1) * 256", in 16-bit lanes. */
PIE_INLINE int pie_screen_row(U32 span, U32 x, U32 low, U32 high, U32 from, U32 step, U32 v) {
  const int n = PIE_MUT(span)->len, level = (I32)from, each = (I32)step;
  uint8_t *to = BLOOD_FROM_WASM(PIE_MUT(span)->at);
  if (n < 1) return 1;
  /* The thresholds are bound to x, the blocks to the address: they have to agree. And the levels have to fit 16 bits. */
  if (((uintptr_t)to ^ x) & 15 || each > 1000 || each < -1000 || n > 4096) return 0;
  const int first = level - each * (int)((uintptr_t)to & 15), last = level + each * n;
  if (first > 32767 || first < -32768 || last > 32767 || last < -32768) return 0;
  PieSpan s;
  pie_open(&s, to, n);
  int16_t ramp[8] __attribute__((aligned(16))), by[2] = {each * 8, each * 16};
  for (int i = 0; i < 8; i++) ramp[i] = first + each * i;
  low += 0x01010101, high += 0x01010101;
  __asm__ volatile(
      "ee.movi.32.q q0, %3, 0\n ee.movi.32.q q0, %4, 1\n ee.orq q1, q0, q0\n ee.vzip.8 q0, q1\n" /* every threshold twice */
      "ee.zero.q q3\n ee.vzip.8 q3, q0\n ee.orq q4, q0, q0\n"                                   /* times 256 */
      "ee.vld.128.ip q1, %5, 0\n ee.vldbc.16 q2, %6\n ee.vldbc.16 q5, %7\n ee.vldbc.8 q6, %8\n ee.vadds.s16 q2, q2, q1\n"
      "loopnez %2, 1f\n"
      "ee.vcmp.lt.s16 q7, q1, q3\n ee.vcmp.lt.s16 q0, q2, q4\n ee.vadds.s16 q1, q1, q5\n ee.vunzip.8 q7, q0\n"
      "ee.vld.128.ip q0, %0, 0\n ee.vadds.s16 q2, q2, q5\n"
      "ee.xorq q0, q0, q6\n ee.andq q0, q0, q7\n ee.xorq q0, q0, q6\n ee.vst.128.ip q0, %0, 16\n 1:"
      : "=&r"(to) : "0"(s.at), "r"(s.blocks), "r"(low), "r"(high), "r"(ramp), "r"(by), "r"(by + 1), "r"(&v) : "memory");
  pie_close(&s);
  return 1;
}

/* ---- gfx.grain_row: fg less a grain that repeats every 64 pixels ----
   The 64 pixels are made once, then only stored. The top bit is set aside, so that the signed subtraction is exact for a
   grain under 128. */
PIE_INLINE int pie_grain_row(U32 span, U32 grain, U64 grains, U32 x, U32 fg) {
  const int n = PIE_MUT(span)->len;
  uint8_t *to = BLOOD_FROM_WASM(PIE_MUT(span)->at);
  const uint8_t *g = BLOOD_FROM_WASM(grain);
  if (n < 1) return 1;
  if (grains < 64 || ((uintptr_t)to ^ x) & 15 || (uintptr_t)g & 15) return 0;
  const U32 at = x - (x & 15);
  const uint8_t low = fg & 127, high = fg & 128;
  PieSpan s;
  pie_open(&s, to, n);
  to = s.at;
  __asm__ volatile(
      "ee.vldbc.8 q4, %1\n ee.vldbc.8 q5, %2\n ee.vld.128.ip q0, %3, 0\n ee.vld.128.ip q1, %4, 0\n ee.vld.128.ip q2, %5, 0\n ee.vld.128.ip q3, %6, 0\n"
      "ee.vsubs.s8 q0, q4, q0\n ee.vsubs.s8 q1, q4, q1\n ee.vsubs.s8 q2, q4, q2\n ee.vsubs.s8 q3, q4, q3\n"
      "ee.xorq q0, q0, q5\n ee.xorq q1, q1, q5\n ee.xorq q2, q2, q5\n ee.xorq q3, q3, q5\n loopnez %7, 1f\n"
      "ee.vst.128.ip q0, %0, 16\n ee.vst.128.ip q1, %0, 16\n ee.vst.128.ip q2, %0, 16\n ee.vst.128.ip q3, %0, 16\n 1:\n"
      "blti %8, 1, 2f\n ee.vst.128.ip q0, %0, 16\n blti %8, 2, 2f\n ee.vst.128.ip q1, %0, 16\n blti %8, 3, 2f\n ee.vst.128.ip q2, %0, 16\n 2:"
      : "+r"(to) : "r"(&low), "r"(&high), "r"(g + (at & 63)), "r"(g + ((at + 16) & 63)), "r"(g + ((at + 32) & 63)), "r"(g + ((at + 48) & 63)), "r"(s.blocks >> 2), "r"(s.blocks & 3) , "m"(low), "m"(high) : "memory");
  pie_close(&s);
  return 1;
}

/* ---- trace.spread: 184 inks become 368, `part` quarters of the way from row a to row b, averages in between ----
   18 instructions for 32 pixels. Two inputs, each aligned in its own way: ee.ld.128.usar notes how, ee.src.q.qup joins two
   blocks accordingly. Inks are under 128, so the signed instructions do. Reads up to 16 bytes past each row. */
#define PIE_SPREAD \
  "ee.ld.128.usar.ip q1, %0, 16\n ee.zero.qacc\n ee.src.q.qup q4, q0, q1\n" \
  "ee.ld.128.usar.ip q1, %1, 16\n ee.vmulas.u8.qacc q4, q6\n ee.src.q.qup q5, q2, q1\n" \
  "ee.vmulas.u8.qacc.ldbc.incp q1, %3, q5, q7\n wur.sar_byte %5\n ee.srcmb.s8.qacc q4, %6, 0\n" \
  "ee.src.q.qup q5, q3, q4\n ee.xorq q4, q3, q5\n ee.vmul.u8 q4, q4, q1\n ee.andq q5, q3, q5\n ee.vadds.s8 q4, q4, q5\n" \
  "ee.orq q1, q3, q3\n ee.vzip.8 q4, q1\n ee.vst.128.ip q4, %2, 16\n"
PIE_INLINE int pie_spread(U32 a, U64 as, U32 b, U64 bs, U32 to, U32 part) {
  if (as < 184 || bs < 184 || PIE_MUT(to)->len < 368 || !PIE_ALIGNED(PIE_MUT(to)->at) || part > 3) return 0;
  const uint8_t *p = BLOOD_FROM_WASM(a), *q = BLOOD_FROM_WASM(b);
  uint8_t *o = BLOOD_FROM_WASM(PIE_MUT(to)->at);
  /* The pixel before the first is the first; the kernel takes its constant 1 from a row of them, for free. */
  const uint32_t first = ((p[0] * (4 - part) + q[0] * part) >> 2) << 24, ones[3] = {0x01010101, 0x01010101, 0x01010101};
  const uint8_t weight[2] = {4 - part, part}, *one = (const uint8_t *)ones;
  __asm__ volatile(
      "ssr %9\n ee.movi.32.q q3, %4, 3\n ee.vldbc.8 q6, %7\n ee.vldbc.8 q7, %8\n"
      "ee.vld.128.ip q0, %0, 16\n ee.vld.128.ip q2, %1, 16\n" /* the first of each: aligned down, offset kept in the address */
      "loopnez %10, 1f\n" PIE_SPREAD "ee.vst.128.ip q1, %2, 16\n 1:\n" PIE_SPREAD
      : "+r"(p), "+r"(q), "+r"(o), "+r"(one) : "r"(first), "r"(15), "r"(2), "r"(weight), "r"(weight + 1), "r"(1), "r"(11) : "memory");
  return 1;
}

/* ---- forms.between: the average of two rows, 368 apart from the one between them ----
   (a & b) + ((a ^ b) >> 1), 16 pixels at once: the sum itself would not fit a byte. */
PIE_INLINE int pie_between(U32 rows) {
  const PieMut *m = PIE_MUT(rows);
  if (m->len < 736 || !PIE_ALIGNED(m->at)) return 0;
  const uint8_t *a = BLOOD_FROM_WASM(m->at), *b = m->len < 1104 ? a : a + 736, one = 1;
  uint8_t *to = (uint8_t *)a + 368;
  __asm__ volatile(
      "ssai 1\n ee.vldbc.8 q7, %3\n ee.vld.128.ip q0, %0, 16\n loopnez %4, 1f\n"
      "ee.vld.128.ip q1, %1, 16\n nop\n ee.xorq q2, q0, q1\n ee.andq q3, q0, q1\n ee.vmul.u8 q2, q2, q7\n ee.vld.128.ip q0, %0, 16\n ee.vadds.s8 q2, q2, q3\n"
      "ee.vst.128.ip q2, %2, 16\n 1:" : "+r"(a), "+r"(b), "+r"(to) : "r"(&one), "r"(23), "m"(one) : "memory");
  return 1;
}
