# esp32-blood

A ray-traced demo and a drum machine for the
[Waveshare ESP32-S3-Touch-AMOLED-1.8](https://www.waveshare.com/esp32-s3-touch-amoled-1.8.htm?&aff_id=202794) (affilate link), written in
[Blood](https://blood-lang.org/): drivers, graphics, synth and ray tracer. Runs at the panel's full 60 fps,
with the chip's 128-bit vector instructions doing the pixels (`port/pie.h`).

![The show, captured from the board](docs/img/show-on-the-board.png)

[Watch it with sound](docs/demo.mp4): 40 seconds, every frame from the board.

**BOOT button:** swaps the demo and the drum pad. The tabs hold three more scenes: tilt, microphone, wireless.

## Build

Needs Blood 0.0.29 and:

```sh
brew install arduino-cli lld cmake esptool uv node
arduino-cli core install esp32:esp32@3.3.11   # for its compiler and ESP-IDF libraries
tools/setup.sh
make flash
```

`make test-pie` checks the vector code against the Blood it stands for, on the board.

`python3 tools/film.py PORT demo.mp4` films the show and the drum pad off the board, frame by frame, with sound (needs `ffmpeg`).

No board? `node sim/sim.mjs out.png --scene 4 --bar 12 --at 1,2` renders the same code on your computer.

## Credits

Look, logo, drum machine and song: [blood-lang.org](https://blood-lang.org/) (MIT, Anomaly). Display pacing:
[HaloWatch](https://github.com/PopaSpinka/HaloWatch) (MIT, PopaSpinka). Codec setup: Espressif (Apache-2.0). Fonts: Anton,
OpenMono (OFL). Licence texts are in `assets/`.

## License

[MIT](LICENSE). What is credited above keeps its own licence.
