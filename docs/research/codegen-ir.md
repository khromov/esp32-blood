# Blood to Xtensa through LLVM IR

Verdict: works with patches. Blood code ran as native Xtensa code inside an ESP-IDF 5.5.5 image in Espressif's QEMU
(`-M esp32s3`). Nothing ran on the board.

## Pipeline (`build.sh`, `retarget.py`, `port.c`, `runq.sh`)
1. `BLOOD_CPU=-mno-simd128 blood build --emit ir --target wasm32-unknown-unknown -o irn`: 27 to 29 `.ll` shards.
   - Needs `entry: "hot.main"` and `ffi: Ffi { symbols: ["*"] }` in package.blood (exports must be admitted there).
   - `main` must call each `@export`, or it is dropped. User code lands in `0022-shard_0.ll`, the runtime in `0021-rt.ll`.
   - Another way in: a `BLOOD_CC` wrapper script sees every shard of a `--emit cdylib` build (cached shards are skipped).
2. `python3 retarget.py irn xt`
3. `clang --target=xtensa-esp32s3-elf -mcpu=esp32s3 -O3 -ffunction-sections -fdata-sections -mlongcalls
   -Wno-override-module -c` on each shard (Espressif clang 22.1.4_20260825, sha256 checked).
4. GNU `ld -r --whole-archive` into `all.o`, then link that with the firmware. An archive placed before the sketch fails on link order.

Blood to objects takes about 2 s.

## What broke, and the fix (all in retarget.py or port.c)
| Problem | Fix |
|---|---|
| SIMD on: `Do not know how to split this operator's operand` in one std shard | `BLOOD_CPU=-mno-simd128` |
| `llvm.wasm.memory.size/grow` in the runtime | drop the wasm allocator, use the port's heap |
| Runtime defines its own malloc, memcpy, printf, pthread_*... | mem*/str* come from newlib; the rest get a prefix |
| Backend bug: a call to a `private` function loses `.L`, so the symbol is undefined | `private` to `internal` |
| Backend bug: `a - b` across sections becomes an absolute R_XTENSA_32, silently | one constant (`.rt_site`); trap reporter replaced |
| About 3.5 KB of thread_local; IDF takes TLS from every task's stack (idle task: 1024 bytes) | plain globals: one Blood task only |
| `free` traps `double_free` on a pointer not 8-byte aligned; IDF malloc gives 4 | 16-byte aligned heap in port.c |
| `std.ffi.MutPtr.read/write` are not volatile: 3 writes became 1, a poll became an infinite loop | `reg_read32`/`reg_write32` externs, inlined as volatile with `memw` |
No trouble: textual IR in LLVM 22, windowed ABI, opaque pointers, wasm datalayout to Xtensa, GNU ld.

## Instructions per element
Static = longest path of the inner loop from objdump. QEMU = `-icount shift=0`, 200 calls, call overhead included
(1 count = 25 instructions). These are instructions, not cycles.
| | static | QEMU |
|---|---|---|
| fill_row (`for i in 0..n`, u64) | 10-19 | 11.1 |
| fill_row_u (u32 counter) | 4 | 4.1 |
| C, Espressif clang / GCC 14 | 4 / 2 | 4.0 / - |
| blend_row, all checks | 47-54 | 39 (one call) |
| blend_row_w, wrap | 37-46 | 33.2 |
| blend_row_t, wrap + requires | 27-36 | 28.2 |
| blend_row_u, wrap + requires + u32 | 21 | 21.1 |
| C, clang / GCC | 21 / 19 | 21.1 / - |
| synth_block_w, wrap | 36-42 | 37.2 |
| synth_block_t, + locals + requires | 31-40 | 33.4 |
| synth_block_u, + u32 | 20 | 21.0 |
| C, clang / GCC | 20 / 16 | 20.4 / - |
| scale_f32 (hardware FPU) | 7 | - |
- `for i in 0..n` and `for x in mut xs` count in u64. LLVM does not narrow them on this 32-bit core.
- Recipe: `@overflow(wrap)` on the function (not on a loop), `while i < n` with `i: u32`, state in locals,
  `requires mask.len() == dst.len()`. In the loops I read, no bounds check is left.
- `synth_block` without wrap would trap when a phase overflows, so it was compiled but not run.
- GCC uses zero-overhead `loop`; Espressif clang did not in any loop here.
- Each export also checks its slices for NULL, overlap and overflow (about 30 to 60 instructions a call).

## Runtime a firmware must supply
- Heap-free code: 4 trap functions (`__blood_trap_{assertion_failed,bounds_check,integer_overflow,requires_violation}_id`) and `memset`.
- With Vec, str or C calls: the retargeted runtime shard plus `blood_port_{malloc,free,calloc,realloc,posix_memalign,trap}`,
  mem*/strlen, libgcc (u64 divide, doubles) and `__atomic_load_8`/`__atomic_store_8` (in IDF's libnewlib.a).
- Clocks, files, printf and threads in the runtime are inert stand-ins: go through `extern service`.

## Ran in QEMU
- fill (2 variants), blend (4) and synth (3): output identical to C.
- Vec + string interpolation: right answer, no heap lost over 50 runs.
- Blood called the real `esp_lcd_panel_draw_bitmap` (fake panel behind it, right arguments and buffer) and the real
  `i2s_channel_write` (rejected my dummy handle with 0x102, as it should).
- A broken `requires` reached `blood_port_trap` with its kind. A NULL pointer argument traps on entry, as documented.

## Not proven
- Anything on the board: cycles, cache and PSRAM stalls, 60 fps, DMA, interrupts.
- `reg_strobe` was checked in disassembly only. No register driver ran.
- Blood on both cores or in two tasks: unsafe as built, because its thread state is now shared.
- Most of `std`: it compiles, and only Vec and str paths ran.
- S3 vector instructions from Blood: not tried.
- IR shape is not a stable interface: a Blood update can break retarget.py. `irn/MANIFEST.txt` records hashes.
