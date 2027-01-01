#!/bin/bash
# Blood's linker ($BLOOD_WASM_LD): function names kept for readable C symbols, and the hw_* functions left for the C
# side to fill in.
a=()
for x in "$@"; do case "$x" in
  --strip-all) ;;
  *) a+=("$x") ;;
esac; done
exec "$(command -v wasm-ld)" "${a[@]}" --strip-debug --allow-undefined --export=__heap_base
