#!/bin/bash
# Renders every scene into DIR, all at once. usage: shots.sh DIR
cd "$(dirname "$0")/.."; d=$1; mkdir -p $d
node sim/sim.mjs $d/beat.png --at 0.3,1,2 --touch "0.35,247,220,60" --cols 3 &
node sim/sim.mjs $d/tilt.png --scene 1 --at 0.4,3 --tilt 0.5,0.8 &
node sim/sim.mjs $d/mic.png --scene 2 --at 0.9,2.05 --clap 2.0 &
node sim/sim.mjs $d/air.png --scene 3 --at 3.5,4.5 --touch "3.6,180,360,400,180,180" &
node sim/sim.mjs $d/hold.png --at 1.2,1.45,1.6 --touch "0.2,40,40,1500" --cols 3 &
node sim/sim.mjs $d/show1.png --scene 4 --at 4,8 &
node sim/sim.mjs $d/show2.png --scene 4 --bar 4 --at 1.5,3.5 &
node sim/sim.mjs $d/show3.png --scene 4 --bar 8 --at 1.5,4 &
node sim/sim.mjs $d/show4.png --scene 4 --bar 12 --at 1.45,3,5.2 --cols 3 &
node sim/sim.mjs $d/show5.png --scene 4 --bar 18 --at 1.2,4.2 &
node sim/sim.mjs $d/show6.png --scene 4 --bar 20 --at 0.45,1.5,3.5 --cols 3 &
wait
