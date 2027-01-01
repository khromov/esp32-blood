"""Blood's wasm -> C for the ESP32-S3: runs w2c2, then makes its output fit a microcontroller.

usage: wasm2c.py W2C2 IN.wasm OUTDIR

- imports become plain calls to `hw_*` in port/port.h, so register access is inlined
- exports get their own names back, declared in blood_exports.h
- every Blood trap goes to `blood_trap(name, id)` and never returns
- functions named in HOT are placed in internal RAM
- functions named in PIE are done by the vector unit: port/pie.h
- functions named in INLINE become a few instructions where they are called: port/port.h
"""
import re, subprocess, sys
from pathlib import Path

w2c2, wasm, out = str(Path(sys.argv[1]).resolve()), Path(sys.argv[2]), Path(sys.argv[3])
HOT = re.compile(r"drip_(gfx|dither|draw|spi_|synth|audio_block|panel_(dma_isr|te_isr|send|passed|scan|kick|window)|word_(pass|beyond)|(beat|vessel|hear|air|show|trace)_\w*(draw|row|sparks|tone|weather|crack|joint|scene|ball|ground|spread|seen))")
# Called once a strip or less: these can run from flash, and the radios need the room. They are `@inline(never)` in Blood:
# inlined into a HOT caller they would land in internal RAM after all, and add their stack frames to its own.
COLD = ("Beat_draw", "Air_draw", "Hear_draw", "Show_crack", "gfx_frame", "gfx_screens", "gfx_palette", "spi_init")

# Blood function (the end of its name) -> the kernel in port/pie.h that does the same with the chip's vector instructions.
# The Blood body stays: the simulator and the tests run it, port/pie_test.c compares the kernel with it, and it runs when
# the kernel declines (returns 0). It moves to flash. The kernel gets the C arguments: a slice is an address and a length,
# a `mut` slice one address, of those two. A private Blood function has to be @inline(never), or there is nothing to
# replace, and in src/kernels.blood, so that no argument is left out.
PIE = {"drip_dither": "pie_dither", "gfx_screen_row": "pie_screen_row", "gfx_grain_row": "pie_grain_row", "gfx_mix_rows": "pie_mix_rows",
       "gfx_sprite_rows": "pie_sprite_rows", "trace_spread": "pie_spread", "forms_between": "pie_between"}
# Blood function of numbers only -> the C function in port/port.h that stands in at every call. It has to be @inline(never).
INLINE = {"fast_rsqrt": "fpu_rsqrt", "fast_over": "fpu_over"}


def leb(b, i):
    r = s = 0
    while True:
        r |= (b[i] & 127) << s
        i += 1
        if b[i - 1] < 128:
            return r, i
        s += 7


def names(b):
    """Function index -> name, from the wasm name section."""
    i, r = 8, {}
    while i < len(b):
        kind = b[i]
        size, i = leb(b, i + 1)
        end = i + size
        if kind == 0:
            n, j = leb(b, i)
            if b[j : j + n] == b"name":
                j += n
                while j < end:
                    sub = b[j]
                    size, j = leb(b, j + 1)
                    stop = j + size
                    if sub == 1:
                        count, j = leb(b, j)
                        for _ in range(count):
                            k, j = leb(b, j)
                            n, j = leb(b, j)
                            r[k] = b[j : j + n].decode()
                            j += n
                    j = stop
        i = end
    return r


def heap_base(b):
    """Where Blood's stack, constants and zeroed data end: the exported global `__heap_base`."""
    i, start, index = 8, {}, None
    while i < len(b):
        kind = b[i]
        size, i = leb(b, i + 1)
        end, j = i + size, i
        count = 0
        if kind in (6, 7):
            count, j = leb(b, j)
        for g in range(count):
            if kind == 6:
                assert b[j + 2] == 0x41, "a global that is not an i32 constant"
                v, k = 0, j + 3
                shift = 0
                while True:
                    v |= (b[k] & 127) << shift
                    shift += 7
                    k += 1
                    if b[k - 1] < 128:
                        break
                start[g], j = v, k + 1
            else:
                n, j = leb(b, j)
                name, j = b[j : j + n], j + n
                k = b[j]
                x, j = leb(b, j + 1)
                if k == 3 and name == b"__heap_base":
                    index = x
        i = end
    return start[index]


def plain(s):
    """w2c2 escapes: X5F is '_', and so on."""
    return re.sub(r"X([0-9A-F]{2})", lambda m: chr(int(m[1], 16)), s)


out.mkdir(parents=True, exist_ok=True)
subprocess.run([w2c2, "-p", wasm.resolve(), "blood.c"], cwd=out, check=True, stderr=subprocess.DEVNULL)
src, head = (out / "blood.c").read_text(), (out / "blood.h").read_text()
fn = names(wasm.read_bytes())

imports = set(re.findall(r"\b(i\d+_env\d+_(\w+))\(wasmModuleInstance\*", head))
head = re.sub(r"^.*\bi\d+_env\d+_\w+\(wasmModuleInstance\*.*\n", "", head, flags=re.M)
for sym, esc in imports:
    src = re.sub(rf"\b{sym}\(instance(?:, )?", plain(esc) + "(", src)

module = re.search(r"typedef struct (\w+)Instance \{", head)[1]
exports = []
for sym, esc in re.findall(rf"\b({module}Export\d+_(\w+))\(", head):
    exports.append((sym, plain(esc)))
exports = sorted(set(exports), key=lambda e: e[1])

protos, traps, hot, cold, pie, pairs, calls = [], 0, 0, set(), set(), [], {}
pat = re.compile(r"^((?:void|U32|U64|F32|F64) f(\d+)\([^)]*\)) \{\n(.*?)^\}", re.M | re.S)


def fix(m):
    global traps, hot
    sig, idx, body = m[1], int(m[2]), m[3]
    name = re.sub(r"[^A-Za-z0-9_]", "_", re.sub(r"\$[0-9a-f]{32}$", "", fn.get(idx, f"f{idx}")))
    attr = f'__asm__("b{idx}_{name}")'
    trap = re.search(r"__blood_trap_(\w+?)(_id)?$", name)
    if trap:
        traps += 1
        attr += " __attribute__((noreturn,cold,noinline))"
        got = re.findall(r"\bl\d+\b", sig)[:2]
        args = ", ".join(got + ["0"] * (2 - len(got)))
        body = f'  blood_trap("{trap[1]}", {args});\n'
    elif re.search(r"__blood_export_(enter|leave)$", name):
        body = ""  # only keeps a breadcrumb for Blood's own trap report, shared by both cores
    elif re.search(r"__blood_wasm_host_(enter|leave)$", name):
        # From 0.0.27: one counter around every call to C, to retire an instance after a trap. It takes a memory to have
        # one thread. Here two cores, the audio task and the interrupts share it, and would trip each other. A trap ends
        # the program anyway.
        body = "  return 0;\n" if sig.startswith("U32") else ""
    elif re.search(r"UNREACHABLE;\n\s*L0:;\n$", body) and "goto L0;" not in body:
        attr += " __attribute__((noreturn,cold,noinline))"
    elif simple := next((k for k in INLINE if name.endswith(k)), None):
        args = re.findall(r"\bl\d+\b", sig)
        calls[simple] = f"#define f{idx}(instance, {', '.join(args)}) {INLINE[simple]}({', '.join(args)})"
        return ""
    elif kernel := next((k for k in PIE if name.endswith(k)), None) if "drip_keep" not in name else None:
        pie.add(kernel)
        args = re.findall(r"\bl\d+\b", sig)
        slow = sig.replace(f" f{idx}(", f" f{idx}_scalar(")
        protos.append(f'{slow} __asm__("b{idx}_{name}_scalar") __attribute__((noinline,cold));')
        protos.append(f'{sig} {attr} BLOOD_HOT;')
        for end, kind in (("", "vector"), ("_scalar", "scalar")):  # for port/pie_test.c
            pairs.append(re.sub(r" f\d+\(", f" {kernel}_{kind}(", sig) + f' __asm__("b{idx}_{name}{end}");')
        # A function without a result returns nothing or 0.
        call = f"  if (!{PIE[kernel]}({', '.join(args)})) f{idx}_scalar({', '.join(['instance'] + args)});\n" + ("" if sig.startswith("void") else "  return 0;\n")
        return f"{slow} {{\n{body}}}\n\n{sig} {{\n{call}}}"
    elif name.endswith(COLD):
        cold.add(name)
    elif HOT.search(name):
        hot += 1
        attr += " BLOOD_HOT"
    protos.append(f"{sig} {attr};")
    return f"{sig} {{\n{body}}}"


src = pat.sub(fix, src)
# The table for finding exports by name: nobody here does, and it takes internal RAM and keeps every export alive.
src, n = re.subn(r"^(wasmFuncExport \w+FuncExports)\[\d+\] = \{.*?^\};", r"\1[1] = {{0}};", src, flags=re.M | re.S)
assert n == 1, "w2c2 writes its table of exports in another way now"
at = src.index("\n", src.index('#include "blood.h"')) + 1
src = src[:at] + "\n".join(protos) + "\n" + "\n".join(calls.values()) + "\n" + src[at:]
(out / "blood.c").write_text(src)
(out / "blood.h").write_text(head)

lines = ["/* Generated by tools/wasm2c.py: Blood's exports by their own names. */", "#pragma once", '#include "blood.h"',
         f"typedef {module}Instance BloodInstance;", f"#define blood_instantiate {module}Instantiate"]
end = heap_base(wasm.read_bytes())
lines.append(f"#define BLOOD_RAM_BYTES {(end + 63) & ~63}")
lines += [f"#define {name} {sym}" for sym, name in exports if name.startswith("drip_")]
lines += ["#ifdef PIE_TEST"] + pairs + ["#endif"]
(out / "blood_exports.h").write_text("\n".join(lines) + "\n")
left = [n for n in fn.values() if re.search(r"__blood_wasm_(host|instance|retire)", n) and not re.search(r"host_(enter|leave)$", n)]
if left:
    sys.exit(f"new runtime hooks that may not expect several threads, look at them first: {left}")
lost = [c for c in COLD if not any(n.endswith(c) for n in cold)]
if lost:
    sys.exit(f"inlined, so probably in internal RAM now: {lost}. Mark them @inline(never), or take them out of COLD")
if copies := [n for n in fn.values() if "drip_keep" not in n and any(k in n and not re.sub(r"\$[0-9a-f]{32}$", "", n).replace(".", "_").endswith(k) for k in PIE)]:
    sys.exit(f"LLVM made a copy of a function that has a vector kernel, and calls that instead: {copies}")
if lost := [k for k in PIE if k not in pie] + [k for k in INLINE if k not in calls]:
    sys.exit(f"no such function any more, so the chip's own instructions are not used for: {lost}. Inlined or renamed?")
print(f"blood.c: {end} bytes of RAM; {len(protos)} functions, {hot} in internal RAM, {len(pie)} vector kernels, {len(exports)} exports, {len(imports)} imports")
