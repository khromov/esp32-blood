#!/bin/bash
# After a change to the renderer: does every scene still look exactly as in build/ref?
cd "$(dirname "$0")/.."; rm -rf build/new; sim/shots.sh build/new >/dev/null
for f in build/ref/*.png; do cmp -s $f build/new/$(basename $f) && echo "same $(basename $f)" || echo "DIFFERENT $(basename $f)"; done
