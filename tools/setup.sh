#!/bin/bash
# Fetches and builds the one tool this project needs beyond Blood, Homebrew's lld and the Arduino ESP32 package:
# w2c2 (MIT), which turns Blood's wasm into C. Everything lands in .tools/ (git-ignored).
set -euo pipefail
cd "$(dirname "$0")/.."
REV=b0df88f5f877aed16eae32b1699c55cd0b4d2027
SHA=5d41f60d030e4d07276fe83bc1b427659cbf3075c1d02ca999bd41b13f2d2098
mkdir -p .tools/w2c2
if [ ! -x .tools/w2c2/build/w2c2 ]; then
  curl -fsSL "https://github.com/turbolent/w2c2/archive/$REV.tar.gz" -o .tools/w2c2.tar.gz
  echo "$SHA  .tools/w2c2.tar.gz" | shasum -a 256 -c -
  tar -xzf .tools/w2c2.tar.gz -C .tools/w2c2 --strip-components 1
  cmake -S .tools/w2c2/w2c2 -B .tools/w2c2/build -DCMAKE_BUILD_TYPE=Release >/dev/null
  cmake --build .tools/w2c2/build -j >/dev/null
fi
ls -la .tools/w2c2/build/w2c2
for t in blood wasm-ld node esptool; do command -v $t >/dev/null || echo "missing: $t"; done
E=$HOME/Library/Arduino15/packages/esp32/tools
[ -d "$E/esp32s3-libs/3.3.11" ] || echo "missing: arduino-cli core install esp32:esp32@3.3.11"
