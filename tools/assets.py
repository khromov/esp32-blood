# /// script
# dependencies = ["pillow", "fonttools", "brotli", "numpy"]
# ///
"""Bakes fonts, logo, drum sprites and noise into build/assets.bin, and their addresses into src/art.blood.
usage: uv run tools/assets.py        The look follows blood-lang.org (MIT, (c) 2026 Anomaly)."""
import io, math
from pathlib import Path
import numpy as np
from fontTools.ttLib import TTFont
from PIL import Image, ImageDraw, ImageFont

root = Path(__file__).resolve().parent.parent
blob, consts = bytearray(), []


def put(data, align=4):
    while len(blob) % align:
        blob.append(0)
    at = len(blob)
    blob.extend(data)
    return at


def const(name, value, doc=None):
    if doc:
        consts.append(f"/// {doc}")
    consts.append(f"pub const {name}: u32 = {value}")


def face(name, px):
    f = TTFont(root / "assets/fonts" / name)
    f.flavor = None
    b = io.BytesIO()
    f.save(b)
    b.seek(0)
    return ImageFont.truetype(b, px)


def font(name, file, px, cell):
    """95 glyphs of 8 bytes (offset u32, w, h, x, y), then 8-bit coverage. All monospaced."""
    f = face(file, px)
    ascent, descent = f.getmetrics()
    table, masks = bytearray(), bytearray()
    for c in range(32, 127):
        x0, y0, x1, y1 = f.getbbox(chr(c), anchor="ls")
        w, h = max(0, x1 - x0), max(0, y1 - y0)
        table += len(masks).to_bytes(4, "little") + bytes([w, h, (x0 + 16), (y0 + ascent)])
        if w and h:
            im = Image.new("L", (w, h))
            ImageDraw.Draw(im).text((-x0, -y0), chr(c), font=f, fill=255, anchor="ls")
            masks += im.tobytes()
    at = put(bytes(table) + bytes(masks))
    const(name, at | cell << 24, f"{file} at {px} px: address, and the cell width in the top byte.")
    print(f"{name}: {len(table) + len(masks)} bytes, ascent {ascent}, descent {descent}")


rng = np.random.default_rng(7)


def noise(n, cells, octaves=3, seed=0):
    """Tileable value noise, 0..1."""
    r = np.random.default_rng(seed)
    out, amp, total = np.zeros((n, n)), 1.0, 0.0
    for o in range(octaves):
        c = cells << o
        g = r.random((c, c))
        t = np.arange(n) * c / n
        i = t.astype(int)
        f = t - i
        f = f * f * (3 - 2 * f)
        a, b = g[i % c], g[(i + 1) % c]
        row = a * (1 - f)[:, None] + b * f[:, None]
        out += amp * (row[:, i % c] * (1 - f) + row[:, (i + 1) % c] * f)
        total += amp
        amp *= 0.5
    out /= total
    return (out - out.min()) / (out.max() - out.min())


def worn(im, amount):
    """The site's worn print edge: the shape displaced by slow noise. Drawn at 4x."""
    a = np.asarray(im, dtype=np.float32)
    n = 1024
    dx, dy = noise(n, 24, 2, 3) - 0.5, noise(n, 24, 2, 4) - 0.5
    h, w = a.shape
    yy, xx = np.mgrid[0:h, 0:w]
    sx = np.clip(xx + dx[yy % n, xx % n] * amount * 4, 0, w - 1).astype(int)
    sy = np.clip(yy + dy[yy % n, xx % n] * amount * 4, 0, h - 1).astype(int)
    return Image.fromarray(a[sy, sx].astype(np.uint8))


def drop_shape(h, wear):
    """The logo's drop: a circle of r=158 with tangents to a tip of r=20, 316 x 450.54 units."""
    s = 4 * h / 450.54
    w = round(316 * s / 4)
    im = Image.new("L", (w * 4 + 16, h * 4 + 16))
    d = ImageDraw.Draw(im)
    p = lambda x, y: ((x - 354) * s + 8, (y - 297.48) * s + 8)
    d.polygon([p(494.75, 307.36), p(529.25, 307.36), p(648.24, 510), p(375.76, 510)], fill=255)
    for cx, cy, r in ((512, 317.48, 20), (512, 590.02, 158)):
        d.ellipse([*p(cx - r, cy - r), *p(cx + r, cy + r)], fill=255)
    im = worn(im, wear) if wear else im
    return im.crop((8, 8, 8 + w * 4, 8 + h * 4)).resize((w, h), Image.BOX)


def word_shape(h, wear):
    f = face("anton.woff2", h * 4 * 1.16)
    x0, y0, x1, y1 = f.getbbox("BLOOD", anchor="ls")
    im = Image.new("L", (x1 - x0 + 16, y1 - y0 + 16))
    ImageDraw.Draw(im).text((8 - x0, 8 - y0), "BLOOD", font=f, fill=255, anchor="ls")
    im = worn(im, wear) if wear else im
    im = im.crop((8, 8, 8 + x1 - x0, 8 + y1 - y0))
    w = round(im.width * h / im.height)
    return im.resize((w, h), Image.BOX)


def mask(name, im, doc):
    const(name, put(im.tobytes()), doc)
    const(name + "_W", im.width)
    const(name + "_H", im.height)
    print(name, im.size)


font("BODY", "openmono-kinky-400.woff2", 15, 9)
font("SMALL", "openmono-kinky-400.woff2", 11.67, 7)
font("BOLD", "openmono-brand-700.woff2", 15, 9)
font("BIG", "openmono-brand-700.woff2", 30, 18)
mask("DROP", drop_shape(88, 1.9), "The drop at the site's phone size: 8-bit coverage.")
mask("WORD", word_shape(88, 1.9), "BLOOD, same height.")
mask("DROP_S", drop_shape(38, 0.8), "The header's drop.")
mask("WORD_S", word_shape(38, 0.8), "The header's word.")
mask("DROP_L", drop_shape(150, 1.9), "The listening drop.")

# ---- drums: lit solids printed as small squares on a staggered grid (ex_ui_art.blood) ----
DEEP, RED, CORAL, ROSE, BONE = 64, 80, 92, 108, 127


def unit(x):
    return min(1.0, max(0.0, x))


def shade(track, x, y):
    s = lambda v: math.sqrt(max(0.0, v))
    if track == 0:
        d2 = x * x + y * y
        if d2 >= 0.96: return 0, 0
        n, m = (x, y, s(1 - d2)), 1.0
    elif track == 1:
        r = math.hypot(x, y)
        a = (r - 0.64) / 0.36
        if a * a >= 0.92: return 0, 0
        k = a / r if r > 0.001 else 0
        n, m = (x * k, y * k, s(1 - a * a)), 0.92
    elif track == 2:
        bx, by = x / 0.35, (y + 0.13) / 0.23
        b2 = bx * bx + by * by
        if b2 < 1 and y < 0.06:
            n, m = (bx * 0.85, by * 0.85 - 0.08, s(1 - b2)), 1.05
        else:
            wx, wy = x / 1.14, (y - 0.10) / 0.37
            w2 = wx * wx + wy * wy
            if w2 >= 1: return 0, 0
            v = (wx * 0.68, wy * 0.90 - 0.16, s(1 - w2) * 0.72 + 0.26)
            l = math.sqrt(sum(c * c for c in v))
            n, m = tuple(c / l for c in v), 0.86
    else:
        bx, by = x / 0.70, (y - 0.28) / 0.70
        d2 = bx * bx + by * by
        if y > -0.10:
            if d2 >= 0.97: return 0, 0
            n, m = (bx, by, s(1 - d2)), 1.0
        else:
            t = (y + 1) / 0.90
            if t <= 0: return 0, 0
            rx = x / (0.588 * t * (0.82 + 0.18 * t))
            if rx * rx >= 1: return 0, 0
            n, m = (rx * 0.84, -0.543, s(1 - rx * rx) * 0.84), unit(t * 1.6 - 0.6)
    nx, ny, nz = n
    wrap = unit((-0.56 * nx - 0.58 * ny + 0.59 * nz + 0.12) / 1.12)
    diff = 0.11 + 0.89 * wrap * (0.30 + 0.70 * wrap)
    spec = unit(-0.314 * nx - 0.325 * ny + 0.892 * nz) ** 28 * m
    rim = (1 - nz) ** 2 * unit(0.58 * nx + 0.54 * ny + 0.22 * nz) * 0.26
    return unit(diff * 0.92 + rim + spec * 0.45), spec


SIZE, SS = 52, 4


def drum(track, radius, glow):
    """Ink indices, 0 where nothing is printed. A dim glow stays under 19, so it only shows on black."""
    big = np.zeros((SIZE * SS, SIZE * SS))
    pitch, mid = 2.0, SIZE / 2
    for row in range(int(SIZE / pitch)):
        gy = (row + 0.5) * pitch
        for col in range(int(SIZE / pitch) + 1):
            gx = (col + (0.25 if row % 2 else 0.75)) * pitch
            tone, spec = shade(track, (gx - mid) / radius, (gy - mid) / radius)
            if tone <= 0.04: continue
            j = (((row * 37 + col * 17 + (row & 1) * 5) % 13) / 13 - 0.5) * 0.09
            half = pitch * (0.52 if spec > 0.65 else 0.47) * math.sqrt(tone)
            g, l = spec + j * 0.45, tone + j
            ink = BONE if g > 0.62 else ROSE if g > 0.30 else CORAL if l > 0.66 else DEEP if l < 0.24 else RED
            a, b, c, d = (round(v * SS) for v in (gy - half, gy + half, gx - half, gx + half))
            big[max(0, a):b, max(0, c):d] = ink
    im = big.reshape(SIZE, SS, SIZE, SS).mean((1, 3))
    yy, xx = np.mgrid[0:SIZE, 0:SIZE] + 0.5
    halo = np.clip(1 - np.hypot(xx - mid, yy - mid) / 25.5, 0, 1) ** 1.5 * glow
    return np.maximum(im, halo).round().astype(np.uint8)


FRAMES = [0.45, 0.62, 0.80, 0.92, 1.0, 1.08, 1.16]
data = b"".join(drum(t, 17 * f, 12 + 8 * (f > 1.05)).tobytes() for t in range(4) for f in FRAMES)
const("DRUMS", put(data), f"Four drums, each at {len(FRAMES)} sizes, {SIZE} x {SIZE} ink indices.")
const("DRUM_SIZE", SIZE)
const("DRUM_FRAMES", len(FRAMES))
ghosts = bytearray()
for t, r in enumerate((9.5, 10.5, 11.7, 9.5)):
    g = np.zeros((SIZE * SS, SIZE * SS))
    for row in range(26):
        for col in range(27):
            gx, gy = (col + (0.25 if row % 2 else 0.75)) * 2, (row + 0.5) * 2
            if shade(t, (gx - 26) / r, (gy - 26) / r)[0] > 0:
                a, c = round((gy - 0.5) * SS), round((gx - 0.5) * SS)
                g[max(0, a):a + SS, max(0, c):c + SS] = 255
    ghosts += g.reshape(SIZE, SS, SIZE, SS).mean((1, 3)).round().astype(np.uint8).tobytes()
const("GHOSTS", put(bytes(ghosts)), "Their unlit outlines, as coverage.")

# ---- textures ----
const("FOG", put((noise(128, 4, 3, 11) * 255).astype(np.uint8).tobytes()), "Tileable noise, 128 x 128.")
grain = noise(64, 32, 2, 5)
speck = np.where(rng.random((64, 64)) < 0.05, 14, 0) + (grain * 5).astype(int)
const("GRAIN", put(speck.astype(np.uint8).tobytes()), "How much the print is worn, 64 x 64, in ink steps.")
tear, i = [], 0
while len(tear) < 512:
    tear += [int(rng.choice([1, 1, 1, 0, 2, 1, 0]))] * int(rng.integers(4, 26))
const("TEAR", put(bytes(tear[:512])), "A torn edge: how many pixels are missing, 0 to 2.")

(root / "build").mkdir(exist_ok=True)

# ---- the word as something solid (src/word.blood): which way its rounded edge faces, and where its ink is ----
def facets(im):
    """A byte a cell: 0 no ink, 128 flat, else 1 + 4 * direction (32 to a circle, from +x towards down) + how far over the
    edge it leans, 0 to 2. The edge is 3.4 cells wide."""
    ink = np.pad(np.asarray(im) > 127, 8)
    soft = ink.astype(float)
    for axis in (0, 1):
        k = np.exp(-np.arange(-5, 6) ** 2 / 4.5)
        soft = np.apply_along_axis(lambda r: np.convolve(r, k / k.sum(), "same"), axis, soft)
    gy, gx = np.gradient(soft)
    way = (np.round(np.arctan2(-gy, -gx) / (2 * math.pi) * 32) % 32).astype(int)
    near = np.full(ink.shape, 9.0)
    for dy in range(-4, 5):
        for dx in range(-4, 5):
            out = ~np.roll(ink, (-dy, -dx), (0, 1))
            near = np.where(out, np.minimum(near, math.hypot(dx, dy)), near)
    lean = np.select([near < 1.6, near < 2.7, near < 3.9], [2, 1, 0], 3)
    byte = np.where(lean == 3, 128, 1 + way * 4 + lean)
    return np.where(ink, byte, 0)[8:-8, 8:-8].astype(np.uint8)


solid = facets(word_shape(88, 1.9))
const("SOLID", put(solid.tobytes()), "The word, 236 x 88: which way each cell of it faces. See tools/assets.py.")
bits = np.packbits(np.pad(solid > 0, ((0, 0), (0, 256 - solid.shape[1]))), axis=1, bitorder="little")
const("SOLID_INK", put(bits.tobytes()), "And where it has ink, a bit a cell: 88 rows of 8 words.")

(root / "build/assets.bin").write_bytes(blob)
(root / "src/art.blood").write_text(
    "/// Generated by tools/assets.py: where everything is in assets.bin.\nnamespace drip.art\n\n" + "\n".join(consts) + "\n")
print(f"assets.bin: {len(blob)} bytes")
