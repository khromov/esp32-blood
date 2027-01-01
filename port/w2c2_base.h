/* Stands in front of w2c2's runtime header. Blood's linear memory is an ordinary array, `blood_ram`, whose address is
   a link-time constant: a wasm address plus BLOOD_OFF is a machine address. 32-bit wrap-around makes every pointer the
   chip has (internal RAM, PSRAM, flash) reachable from Blood. */
#pragma once
#include_next "w2c2_base.h"
#include <string.h>

extern U8 blood_ram[];
#define BLOOD_OFF ((U32)(uintptr_t)blood_ram)
#define BLOOD_TO_WASM(p) ((U32)(uintptr_t)(p) - BLOOD_OFF)
#define BLOOD_FROM_WASM(a) ((void *)(uintptr_t)((U32)(a) + BLOOD_OFF))
extern void blood_trap(const char *what, U32 a, U32 b) __attribute__((noreturn, cold));

#define FL(name, mt, rt) static inline __attribute__((always_inline)) rt flat_##name(U32 a) { \
  typedef mt __attribute__((may_alias)) T; return (rt)*(const T *)(uintptr_t)(a + BLOOD_OFF); }
#define FS(name, mt, vt) static inline __attribute__((always_inline)) void flat_##name(U32 a, vt v) { \
  typedef mt __attribute__((may_alias)) T; *(T *)(uintptr_t)(a + BLOOD_OFF) = (mt)v; }
FL(i32_load, U32, U32) FL(i64_load, U64, U64) FL(f32_load, F32, F32) FL(f64_load, F64, F64)
FL(i32_load8_s, I8, I32) FL(i32_load8_u, U8, U32) FL(i32_load16_s, I16, I32) FL(i32_load16_u, U16, U32)
FL(i64_load8_s, I8, I64) FL(i64_load8_u, U8, U64) FL(i64_load16_s, I16, I64) FL(i64_load16_u, U16, U64)
FL(i64_load32_s, I32, I64) FL(i64_load32_u, U32, U64)
FS(i32_store, U32, U32) FS(i64_store, U64, U64) FS(f32_store, F32, F32) FS(f64_store, F64, F64)
FS(i32_store8, U8, U32) FS(i32_store16, U16, U32) FS(i64_store8, U8, U64) FS(i64_store16, U16, U64) FS(i64_store32, U32, U64)
#define i32_load_cached(d, s, a) flat_i32_load(a)
#define i64_load_cached(d, s, a) flat_i64_load(a)
#define f32_load_cached(d, s, a) flat_f32_load(a)
#define f64_load_cached(d, s, a) flat_f64_load(a)
#define i32_load8_s_cached(d, s, a) flat_i32_load8_s(a)
#define i32_load8_u_cached(d, s, a) flat_i32_load8_u(a)
#define i32_load16_s_cached(d, s, a) flat_i32_load16_s(a)
#define i32_load16_u_cached(d, s, a) flat_i32_load16_u(a)
#define i64_load8_s_cached(d, s, a) flat_i64_load8_s(a)
#define i64_load8_u_cached(d, s, a) flat_i64_load8_u(a)
#define i64_load16_s_cached(d, s, a) flat_i64_load16_s(a)
#define i64_load16_u_cached(d, s, a) flat_i64_load16_u(a)
#define i64_load32_s_cached(d, s, a) flat_i64_load32_s(a)
#define i64_load32_u_cached(d, s, a) flat_i64_load32_u(a)
#define i32_store_cached(d, s, a, v) flat_i32_store(a, v)
#define i64_store_cached(d, s, a, v) flat_i64_store(a, v)
#define f32_store_cached(d, s, a, v) flat_f32_store(a, v)
#define f64_store_cached(d, s, a, v) flat_f64_store(a, v)
#define i32_store8_cached(d, s, a, v) flat_i32_store8(a, v)
#define i32_store16_cached(d, s, a, v) flat_i32_store16(a, v)
#define i64_store8_cached(d, s, a, v) flat_i64_store8(a, v)
#define i64_store16_cached(d, s, a, v) flat_i64_store16(a, v)
#define i64_store32_cached(d, s, a, v) flat_i64_store32(a, v)
#undef LOAD_DATA
#define LOAD_DATA(m, o, i, s) memcpy(BLOOD_FROM_WASM(o), i, s)
extern wasmMemory blood_memory;
#define wasmMemoryAllocate(a, b, c) (&blood_memory)
#define wasmMemorySize(m) 1u
#define wasmMemoryGrow(m, n) ((U32)-1)

/* wasm spells out what min, max and float-to-int do with NaN; nothing here makes one. The chip's own instructions:
   TRUNC.S already stops at the limits of an i32. */
#undef FMIN
#undef FMAX
#define FMIN(x, y) ({ __typeof__(x) a_ = (x), b_ = (y); a_ < b_ ? a_ : b_; })
#define FMAX(x, y) ({ __typeof__(x) a_ = (x), b_ = (y); a_ > b_ ? a_ : b_; })
static inline __attribute__((always_inline)) U32 trunc_s(F32 x) { I32 r; __asm__("trunc.s %0, %1, 0" : "=a"(r) : "f"(x)); return (U32)r; }
static inline __attribute__((always_inline)) U32 trunc_u(F32 x) { U32 r; if (!(x > 0)) return 0; __asm__("utrunc.s %0, %1, 0" : "=a"(r) : "f"(x)); return r; }
#undef I32_TRUNC_SAT_S_F32
#undef I32_TRUNC_SAT_U_F32
#define I32_TRUNC_SAT_S_F32(x) trunc_s(x)
#define I32_TRUNC_SAT_U_F32(x) trunc_u(x)

#include "port.h"
#include "pie.h"
