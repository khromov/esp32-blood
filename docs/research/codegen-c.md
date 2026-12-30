# codegen-c: Blood -> wasm -> C -> Xtensa GCC, for the ESP32-S3

Everything under "Ran" was executed here on 2026-12-30. Nothing ran on the physical board; "run" means Espressif QEMU (`-M esp32s3`,
real S3 ROM boot, bare-metal image, no IDF). QEMU with `-icount` counts instructions, not cycles.

## Verdict
Works today, with no new compiler. Loop quality equals hand-written C when two rules are followed (below). Good enough to be the main route,
not only the fallback. Limit: Blood cannot do register access (no volatile), so drivers stay in C.

## Pipeline (scripts/build.sh PKG OPT flat|rebase GCCOPT [hostheap])
1. `BLOOD_CPU=-mno-simd128 BLOOD_WASM_LD=scripts/wasm-ld-esp.sh blood build demo --emit cdylib --target wasm32-unknown-unknown --opt 2 -o demo.wasm`
   (the linker wrapper sets stack-size=4096 instead of 1 MiB, keeps function names, optionally sets --global-base)
2. `w2c2 -p demo.wasm demo.raw.c` (w2c2 b0df88f, built from source)
3. `python3 scripts/fix.py ...` marks trap functions noreturn/cold, gives symbols readable names, optionally swaps the heap for the firmware's
4. `xtensa-esp32s3-elf-gcc -O2 -mlongcalls -mno-strict-align -ffunction-sections -Iflat -I<w2c2> -c demo.c`  (`flat/w2c2_base.h` is the shim)
Whole build incl. link and image: 0.7 s.

Tool notes: WABT 1.0.42's macOS binary needs openssl@3 (absent here), so it was built from source with -DUSE_INTERNAL_SHA256=ON.
Blood needs an entry on the command line (`blood build demo`), each @export listed in ffi.symbols, and `--allow-undefined` in ld_flags for C imports.

## Executed instructions, QEMU (ccount / 0.16, calibrated with nops), blood --opt 2, gcc -O2
| | C reference | Blood |
|---|---|---|
| fill_row, per px | 2.0 | 1.8 |
| blend_row, per px | 17.0 | 17.1 |
| synth_block, per sample, as specified | 14.5 | 24.2 |
| synth with table length proven, u64 counter | | 24.4 |
| synth with table length proven, u32 counter | | 17.3 |
| frame(): fill + blend + C import, per px | ~19 | 23.9 (rebase), 25.9 (flat) |
Output compared bit for bit with the C reference over 50 random-ish rounds per function: 0 mismatches, in every mode and option set tried.
`-mno-strict-align` is essential: without it GCC splits every 16/32-bit access into bytes (blend loop 24 instead of 17; code 60% larger).
The S3 core config says unaligned access is done in hardware (XCHAL_UNALIGNED_LOAD_HW 1).
Avoid blood `--opt s` for pixels: fill 4.6-9, frame up to 71-100 per px. gcc -O3 gains only fill (1.6).

### Where the remaining overhead comes from
- Blood lengths and `for i in 0..n` counters are u64: 5 extra instructions per iteration and no hardware loop, unless GCC can remove it
  (it does in blend_row). Rule: hot loops use a `u32` counter with `while`. The LLVM-IR route will see the same 64-bit counters.
- Blood's own slice bounds checks where the index is not provable (2 per sample in synth_block). Rule: slice once (`sine[0..1024]`), then mask/shift.
- Entry checks of each @export (null, overflow, overlap): about 30 instructions per call. Irrelevant per row or strip.
- Default checked arithmetic cost nothing in blend_checked: LLVM proved the ranges; same code as the @overflow(wrap) version.
- f32 uses the FPU (mul.s, add.s), no library calls. No madd.s (wasm forbids fusing; W2C2_ALLOW_FP_CONTRACTION=1 should allow it, not tried).
- No S3 vector (PIE) instructions: GCC does not generate them. Such kernels must be asm behind a C import.

## Size
- The three spec functions + trap runtime, linked with gc-sections: about 0.75 KB text (C: 212 B), 72 B RAM. No allocator.
- First use of heap + string formatting adds about 12.9 KB text; 10.0 KB when the firmware's heap replaces Blood's.
- Linear memory actually needed without heap: stack (2-4 KB, chosen) + static data (~0.3-0.6 KB). wasm's 64 KB page is only a nominal
  number: we own the memory. With Blood's own allocator plan on one 64 KB block (w2c2 rejects 1-byte pages; wasm2c accepts them).
- Blood constants live in linear memory: copied from flash to RAM at start. Big assets must NOT be Blood constants; pass flash/PSRAM pointers as slices.

## Memory model (both tested, heap and no heap)
- rebase (recommended): linear memory is an ordinary C array `blood_ram[]`; every access is `addr + (u32)blood_ram`, a link-time constant.
  Any real pointer is passed as `(u32)p - (u32)blood_ram`; u32 wrap-around makes SRAM, PSRAM and flash all reachable. No linker-script tricks.
  In-loop cost 0; about 1 KB more text over the demo. Leave 16 bytes unused before blood_ram: a buffer ending exactly there would trip the entry check.
- flat (base 0): wasm address == machine address, via `--global-base=0x3FCA0000` and that DRAM block reserved. Pointers need no conversion.
  Needs a fixed reserved region; in IDF probably SOC_RESERVE_MEMORY_REGION (not tried).
- wasm-level bounds checks: w2c2 has none by default. wasm2c's checked mode costs 3x in blend (52 vs 17 instructions) and ~8x in fill.
  Dropping them is reasonable: Blood's own slice checks remain; only `std.Unsafe` code and wrong pointers from C are unprotected.

## Calls in and out
- Blood -> C: `extern service Host { fn flush(strip: [u16], y: u32) = "host_flush"; }` becomes a direct C call (no table). Slices arrive as (ptr, len).
- C -> Blood: `@export` functions are plain C functions taking an instance pointer.
- Traps call one C `trap()`; tested: overlapping buffers trapped, caught with longjmp. After a caught trap reset the instance's stack pointer (g0).
- MMIO: tested and broken. Three writes to one GPIO register became one; a double read vanished. wasm has no volatile. Use C drivers or
  `reg_write`/`reg_read` imports.
- Two cores (inferred, only linking tested): build render and audio as two wasm modules (w2c2 -m), each with its own memory, stack and heap,
  sharing C-owned buffers. Do not share one instance: Blood's wasm runtime is single-threaded and its atomics compile to plain accesses.
  Cross-core flags and ring-buffer indices must go through C imports with real atomics.

## Interpreter / AOT on the device (read, not run)
WAMR has an Xtensa AOT target and an Espressif component; its README gives ~29.4 KB for the AOT runtime. The AOT compiler needs a
self-built LLVM with Xtensa, and there is no arm64 macOS release binary. wasm3 needs ~64 KB code, ~10 KB RAM, is in minimal maintenance and,
being an interpreter, will not do per-pixel work at 60 fps. With a 0.7 s rebuild, hot reload is not worth either one now. If wanted later,
run only scene logic in it and keep the pixel kernels compiled.

## Other candidate
llvm-cbe (LLVM IR -> C) would avoid linear memory altogether, but wants LLVM 22 (23 is installed). Not tried.

## Budget note (arithmetic, not measured)
368 x 448 x 60 = 9.9 Mpx/s, so one 240 MHz core has 24 cycles per pixel. A full-screen fill + blend (24-26 instructions) already fills one core.

## Unproven
Cycles, cache misses, flash/PSRAM latency, DMA, FreeRTOS/IDF link, two cores at once, panel output. QEMU shows correctness and instruction counts only.

## Own mistakes found on the way
Bulk copies use `memory->data`, so the shim must set it (first run crashed). The heap swap must also replace `realloc`.
