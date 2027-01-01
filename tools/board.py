"""Drives the board over USB: one connection, short waits.
usage: board.py PORT STEP...   a step is a console command ("scene 1", "tap 40 40 1500"), "wait S", "until TEXT" (at most a minute), "stats" (the next
report line), "png FILE" (a screenshot of what is being drawn) or "lit PERCENT" (fails when less of the screen shows anything:
a frame rate says nothing about whether there is a picture)."""
import os, re, select, struct, sys, time, tty, zlib

fd = os.open(sys.argv[1], os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
tty.setraw(fd)
buf = b""


def pump(until, limit):
    """Reads until `until(buf)` is true or `limit` seconds pass."""
    global buf
    end = time.time() + limit
    while time.time() < end and not until(buf):
        if select.select([fd], [], [], 0.05)[0]:
            buf += os.read(fd, 65536)
        # A crash is shown once: the board restarts and would repeat it for ever.
        if b"Backtrace:" in buf and buf.rstrip(b"\r").endswith(b"\n"):
            at = max(buf.find(b"BLOOD TRAP"), 0)
            sys.exit("CRASHED: " + buf[at:].split(b"ELF file")[0].decode(errors="replace").strip())
    return until(buf)


def png(path, raw, w=368, h=448):
    rows = bytearray()
    for y in range(h):
        rows.append(0)
        for x in range(w):
            c = raw[(y * w + x) * 2] << 8 | raw[(y * w + x) * 2 + 1]
            rows += bytes(((c >> 11) * 255 // 31, (c >> 5 & 63) * 255 // 63, (c & 31) * 255 // 31))
    part = lambda t, d: struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d))
    open(path, "wb").write(b"\x89PNG\r\n\x1a\n" + part(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
                           + part(b"IDAT", zlib.compress(bytes(rows), 1)) + part(b"IEND", b""))


def show(text):
    for l in text.decode(errors="replace").splitlines():
        if l.strip() and not l.startswith("fps"):
            print("   ", l.strip())


for step in sys.argv[2:]:
    show(buf)
    buf = b""
    if step.startswith("wait "):
        pump(lambda b: False, float(step[5:]))
    elif step.startswith("until "):
        if not pump(lambda b: step[6:].encode() in b, 60):
            show(buf)
            sys.exit(f"no {step[6:]} in a minute")
    elif step == "stats":
        pump(lambda b: b.count(b"fps ") >= 2 and b.rstrip(b"\r").endswith(b"\n"), 5)
        lines = [l for l in buf.decode(errors="replace").splitlines() if l.startswith("fps")]
        print(lines[-1] if lines else "no report")
    elif step.startswith("song "):
        # Every report for S seconds: the slowest second, and all frames missed.
        pump(lambda b: False, float(step[5:]))
        got = [(float(m[1]), int(m[2]), m[0]) for m in re.finditer(r"fps ([\d.]+) missed (\d+)[^\n]*", buf.decode(errors="replace"))]
        print(f"{len(got)} s: missed {sum(g[1] for g in got)} frames in all, slowest second {min(g[0] for g in got)} fps")
        print("missed by second:", " ".join(str(g[1]) for g in got))
        print("worst:", min(got)[2][:200])
    elif step.startswith(("png ", "lit ")):
        os.write(fd, b"shot\n")
        size = 368 * 448 * 2
        mark = b"SHOT\r\n" if pump(lambda b: b"SHOT\r\n" in b or b"SHOT\n" in b, 3) and b"SHOT\r\n" in buf else b"SHOT\n"
        if pump(lambda b: mark in b and len(b.split(mark, 1)[1]) >= size, 6):
            raw = buf.split(mark, 1)[1][:size]
            if step.startswith("png "):
                png(step[4:], raw)
                print("saved", step[4:])
            else:
                lit = 100 * sum(raw[i] | raw[i + 1] != 0 for i in range(0, size, 2)) / (size // 2)
                print(f"{'ok' if lit >= float(step[4:]) else 'NO PICTURE'}: {lit:.0f}% of the screen is lit")
        else:
            print("no screenshot")
        buf = b""
    else:
        os.write(fd, step.encode() + b"\n")
        print(">", step)
show(buf)
