// Runs the firmware's own wasm on the Mac: the same drawing and sound code, without the board.
//   node sim/sim.mjs OUT.png [--scene N] [--at 0.5,1,2] [--touch "t,x,y,ms;..."] [--tilt ax,ay] [--wav out.wav] [--clap t,t] [--boot t,t]
import fs from "node:fs";
import zlib from "node:zlib";
const arg = (n, d) => { const i = process.argv.indexOf("--" + n); return i < 0 ? d : process.argv[i + 1]; };
const W = 368, H = 448, out = process.argv[2];
const at = arg("at", "1").split(",").map(Number), scene = Number(arg("scene", 0));
const touches = arg("touch", "").split(";").filter(Boolean).map((s) => s.split(",").map(Number));
const tilt = arg("tilt", "0,1").split(",").map(Number), claps = arg("clap", "").split(",").filter(Boolean).map(Number);
const boots = arg("boot", "").split(",").filter(Boolean).map(Number), bar0 = arg("bar"), wav = arg("wav"), cols = Number(arg("cols", 4)), scale = Number(arg("scale", 1));

let seed = 9; const rnd = () => (seed = (seed * 16807) % 2147483647) / 2147483647;
const page = new Uint32Array(1024);
let mem, now = 0;
const text = (p, n) => Buffer.from(mem.buffer, p, n).toString();
const hw = {
  hw_reg_read: (a) => page[a >>> 2], hw_reg_write: (a, v) => { page[a >>> 2] = v; }, hw_shared: () => 0,
  hw_micros: () => (now * 1e6) >>> 0, hw_log: (p, n, v) => console.log(text(p, n), v >>> 0),
};
const mod = new WebAssembly.Module(fs.readFileSync(new URL("../build/drip.wasm", import.meta.url)));
const env = Object.fromEntries(WebAssembly.Module.imports(mod).map((i) => [i.name, hw[i.name] ?? (() => 0)]));
const { exports: x } = new WebAssembly.Instance(mod, { env });
mem = x.memory;
let top = mem.buffer.byteLength;
const pack = fs.existsSync(new URL('../build/rays.bin', import.meta.url)) ? fs.readFileSync(new URL('../build/rays.bin', import.meta.url)) : Buffer.alloc(0);
mem.grow(64 + Math.ceil(pack.length / 65536));
const room = (n) => { const p = top; top += (n + 63) & ~63; return p; };
const assets = fs.readFileSync(new URL("../build/assets.bin", import.meta.url));
const art = room(assets.length); new Uint8Array(mem.buffer).set(assets, art);
const app = room(x.drip_app_size()), lut = room(8192), ink = room(5888), strip = room(11776), input = room(64);
const f32 = (p, n) => new Float32Array(mem.buffer, p, n), u32 = (p, n) => new Uint32Array(mem.buffer, p, n);
const rays = room(pack.length); new Uint8Array(mem.buffer).set(pack, rays);
const sky = room(32768), PACK = [rays, pack.length >> 2]; const SKY = [sky, 32768];
const sound = x.drip_audio_size ? { s: room(x.drip_audio_size()), delay: room(65536), verb: room(32768), pcm: room(128) } : null;
const mic = room(1024 * 2), nets = room(64 * 48);
page[77] = Number(arg("seed", 1));
if (sound) x.drip_audio_start(sound.s);
if (bar0 !== undefined) page[75] = Number(bar0); // start the song at this bar
x.drip_start(app, lut, 4096);
if (scene) x.drip_goto?.(app, scene);

function draw() {
  const px = new Uint8Array(W * H * 3);
  for (let y = 0; y < H; y += 16) {
    x.drip_draw(app, y, ink, 5888, art, assets.length, ...PACK, ...SKY);
    x.drip_dither(ink, 1472, lut, 4096, strip, 2944);
    const s = new Uint8Array(mem.buffer, strip, 11776);
    for (let i = 0; i < W * 16; i++) {
      const c = (s[i * 2] << 8) | s[i * 2 + 1], o = (y * W + i) * 3;
      px[o] = ((c >> 11) * 255) / 31; px[o + 1] = (((c >> 5) & 63) * 255) / 63; px[o + 2] = ((c & 31) * 255) / 31;
    }
  }
  return px;
}
function png(w, h, rgb) {
  const chunk = (t, d) => { const b = Buffer.concat([Buffer.from(t), d]), l = Buffer.alloc(4), c = Buffer.alloc(4); l.writeUInt32BE(d.length); c.writeUInt32BE(zlib.crc32(b)); return Buffer.concat([l, b, c]); };
  const raw = Buffer.alloc((w * 3 + 1) * h);
  for (let y = 0; y < h; y++) Buffer.from(rgb.buffer, y * w * 3, w * 3).copy(raw, y * (w * 3 + 1) + 1);
  const head = Buffer.alloc(13); head.writeUInt32BE(w, 0); head.writeUInt32BE(h, 4); head[8] = 8; head[9] = 2;
  return Buffer.concat([Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]), chunk("IHDR", head), chunk("IDAT", zlib.deflateSync(raw)), chunk("IEND", Buffer.alloc(0))]);
}

const RATE = 32000, FRAME = 1 / 59, pcm = [], shots = [];
let made = 0;
const names = ["HEMOGLOBIN-5G", "vein", "the red room", "FRITZ!Box 7590", "clot", "AMOLED-1.8", "Kitchen speaker", "platelet_guest", "WH-1000XM5", "o-negative"];
for (let n = 0; now <= Math.max(...at) + FRAME; n++, now += FRAME) {
  if (sound) while (made < (now + 0.024) * RATE) {
    x.drip_audio_block(sound.s, sound.delay, 16384, sound.verb, 8192, sound.pcm, 64);
    if (wav) pcm.push(Buffer.from(new Uint8Array(mem.buffer, sound.pcm, 128).slice()));
    made += 64;
  }
  if (process.argv.includes("--solo")) page[65] = 0; // no drums: only the tune
  page[73] = (now * RATE) >>> 0;
  let word = 0;
  for (const [t, tx, ty, ms, tx2, ty2] of touches) if (now >= t && now < t + ms / 1000) {
    const k = (now - t) / (ms / 1000);
    word = (0x80000000 | (Math.round(tx + ((tx2 ?? tx) - tx) * k) << 16) | Math.round(ty + ((ty2 ?? ty) - ty) * k)) >>> 0;
  }
  if (x.drip_hear) {
    const m = new Int16Array(mem.buffer, mic, 512), loud = claps.some((c) => now >= c && now < c + 0.06) ? 20000 : 260 + 900 * Math.max(0, Math.sin(now * 2.2));
    for (let i = 0; i < 512; i++) m[i] = loud * (0.5 * Math.sin((now * RATE + i) * 0.09) + 0.3 * Math.sin((now * RATE + i) * 0.31) + 0.3 * (rnd() * 2 - 1));
    x.drip_hear(app, mic, 512);
  }
  if (x.drip_found && n % 20 === 0 && n / 20 < names.length) {
    const s = Buffer.from(names[n / 20]); new Uint8Array(mem.buffer).set(s, nets);
    x.drip_found(app, nets, s.length, (n / 20) % 3 === 2 ? 1 : 0, -40 - n / 4, 1000 + n);
  }
  f32(input, 1)[0] = FRAME; u32(input, 9)[1] = word;
  f32(input, 5)[2] = tilt[0] * (tilt.length > 2 ? Math.sin(now * tilt[2]) : 1); f32(input, 5)[3] = tilt[1]; f32(input, 5)[4] = 0;
  u32(input, 9)[5] = 591; u32(input, 9)[6] = names.length; u32(input, 9)[7] = 1; u32(input, 10)[8] = 0; u32(input, 10)[9] = boots.some((t) => now >= t && now < t + 0.1) ? 1 : 0;
  x.drip_update(app, input, lut, 4096, ...PACK, ...SKY);
  if (shots.length < at.length && now >= at[shots.length]) shots.push(draw());
}
const c = Math.min(cols, shots.length), rows = Math.ceil(shots.length / c), gap = 8, SW = c * (W + gap) - gap, SH = rows * (H + gap) - gap;
const sheet = new Uint8Array(SW * SH * 3).fill(60);
shots.forEach((s, i) => { for (let y = 0; y < H; y++) sheet.set(s.subarray(y * W * 3, (y + 1) * W * 3), ((Math.floor(i / c) * (H + gap) + y) * SW + (i % c) * (W + gap)) * 3); });
let fin = sheet, FW = SW, FH = SH;
if (scale > 1) { FW = SW * scale; FH = SH * scale; fin = new Uint8Array(FW * FH * 3); for (let y = 0; y < FH; y++) for (let q = 0; q < FW; q++) for (let k = 0; k < 3; k++) fin[(y * FW + q) * 3 + k] = sheet[(Math.floor(y / scale) * SW + Math.floor(q / scale)) * 3 + k]; }
fs.writeFileSync(out, png(FW, FH, fin));
if (wav) {
  const d = Buffer.concat(pcm), h = Buffer.alloc(44);
  h.write("RIFF"); h.writeUInt32LE(36 + d.length, 4); h.write("WAVEfmt ", 8); h.writeUInt32LE(16, 16); h.writeUInt16LE(1, 20); h.writeUInt16LE(1, 22);
  h.writeUInt32LE(RATE, 24); h.writeUInt32LE(RATE * 2, 28); h.writeUInt16LE(2, 32); h.writeUInt16LE(16, 34); h.write("data", 36); h.writeUInt32LE(d.length, 40);
  fs.writeFileSync(wav, Buffer.concat([h, d]));
}
console.log(`${out}: ${shots.length} shots, app ${x.drip_app_size()} bytes`);
