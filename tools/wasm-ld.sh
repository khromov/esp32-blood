#!/bin/bash
# Blood's linker ($BLOOD_WASM_LD): a small stack instead of 1 MiB, and function names kept for readable C symbols.
a=()
for x in "$@"; do case "$x" in
  --strip-all) ;;
  stack-size=*) a+=("stack-size=${DRIP_STACK:-4608}") ;;
  *) a+=("$x") ;;
esac; done
exec "$(command -v wasm-ld)" "${a[@]}" --strip-debug --export=__heap_base
