#!/bin/bash
# Renders every scene into DIR, all at once. usage: shots.sh DIR
cd "$(dirname "$0")/.."; d=$1; mkdir -p $d
node sim/sim.mjs $d/beat.png --at 0.3,1,2 --touch "0.35,247,220,60" --cols 3 --wav $d/beat.wav &
node sim/sim.mjs $d/tilt.png --scene 1 --at 0.4,3 --tilt 0.5,0.8 &
node sim/sim.mjs $d/mic.png --scene 2 --at 0.9,2.05 --clap 2.0 &
node sim/sim.mjs $d/air.png --scene 3 --at 3.5,4.5 --touch "3.6,180,360,400,180,180" &
node sim/sim.mjs $d/hold.png --at 1.2,1.45,1.6 --touch "0.2,40,40,1500" --cols 3 &
node sim/sim.mjs $d/show1.png --scene 4 --at 1.2,2.4,4 --cols 3 &
node sim/sim.mjs $d/show2.png --scene 4 --bar 3 --at 1,2.6,4.2,5.8 &
node sim/sim.mjs $d/show3.png --scene 4 --bar 7 --at 1,2.4 &
node sim/sim.mjs $d/show4.png --scene 4 --bar 9 --at 0.6,2.5,4.1,7.4 &
node sim/sim.mjs $d/show5.png --scene 4 --bar 14 --at 0.8,3 &
node sim/sim.mjs $d/show6.png --scene 4 --bar 16 --at 0.3,1.5,4 --cols 3 &
wait
