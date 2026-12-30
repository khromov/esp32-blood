# /// script
# dependencies = ["numpy"]
# ///
"""Ray-traces every shot of the show with bake/ (Blood, native) and packs build/rays.bin.
usage: uv run tools/rays.py        Frames whose .rays file is newer than the tracer are kept."""
import os, re, struct, subprocess
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import numpy as np

root = Path(__file__).resolve().parent.parent
work = root / "build/rays"
(work / "out").mkdir(parents=True, exist_ok=True)
exe = work / "bake"
src = root / "bake/bake.blood"
if not exe.exists() or exe.stat().st_mtime < src.stat().st_mtime:
    subprocess.run(["blood", "build", "bake.main", "-o", str(exe)], cwd=root / "bake", check=True)
word = re.search(r"pub const WORD: u32 = (\d+)", (root / "src/art.blood").read_text())[1]
FRAMES = [1, 1, 16, 24, 12]


def trace(job):
    shot, frame = job
    out = work / f"out/s{shot}_{frame}.rays"
    if not out.exists() or out.stat().st_mtime < exe.stat().st_mtime:
        subprocess.run([str(exe), str(shot), str(frame), str(root / "build/assets.bin"), word], cwd=work, check=True)
    return np.frombuffer(out.read_bytes(), dtype=np.uint8).reshape(448, 368, 4)


jobs = [(s, f) for s, n in enumerate(FRAMES) for f in range(n)]
with ThreadPoolExecutor(max(2, (os.cpu_count() or 4) - 2)) as pool:  # leaves the Mac two cores
    frames = list(pool.map(trace, jobs))

# Header: magic, then for each shot its first frame and how many; then where each frame starts, in words. A frame is
# 448 words saying where each row starts (0: nothing there), then the rows. A row is runs: a word with the first column,
# how many pixels << 16, and bit 31 on the last run; then the pixels. The dark between runs is not stored.
head = [0x53594152, len(FRAMES)]
at = 0
for n in FRAMES:
    head += [at, n]
    at += n
body, starts, base = [], [], len(head) + len(frames)
for (shot, _), f in zip(jobs, frames):
    starts.append(base)
    f = f.copy()
    bare = f[..., 2] == 0
    # Bare floor stays black: at the edges it would catch the lamps and draw a halo, and it is most of the picture.
    f[..., 3] = np.where(bare, 0, f[..., 3])
    lit = ~bare
    four = lit.reshape(448, 92, 4).any(2)
    rows, out, here = [], [], base + 448
    for y in range(448):
        x = np.flatnonzero(four[y])
        if not len(x):
            rows.append(0)
            continue
        rows.append(here)
        for run in np.split(x, np.flatnonzero(np.diff(x) > 2) + 1):
            c, n = int(run[0]) * 4, int(run[-1] - run[0] + 1) * 4
            last = 0x80000000 if run[-1] == x[-1] else 0
            out += [struct.pack("<I", c | n << 16 | last), f[y, c:c + n].tobytes()]
            here += n + 1
    body.append(struct.pack("<448I", *rows) + b"".join(out))
    base = here
for k, n in enumerate(FRAMES):
    print(f"shot {k}: {n} frames, {sum(len(b) for (s, _), b in zip(jobs, body) if s == k) / n / 1000:.0f} KB each")
data = struct.pack(f"<{len(head) + len(starts)}I", *head, *starts) + b"".join(body)
(root / "build/rays.bin").write_bytes(data)
print(f"rays.bin: {len(frames)} frames, {len(data) / 1e6:.2f} MB")
assert len(data) <= 0xDF0000, "does not fit the rays partition"
