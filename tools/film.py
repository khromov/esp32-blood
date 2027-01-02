"""Films the show and the drum pad on the board, a frame at a time, and makes an mp4 of them.
usage: film.py PORT OUT.mp4 [SECONDS]   or   film.py OUT.mp4   to encode what was filmed last once more

Every picture is the bytes the panel was sent, every sample is from the board's synth. No time passes on the board between
two frames, so the film runs at exactly 60 fps however long a frame takes to come over USB. What came stays in build/film."""
import os, select, struct, subprocess, sys, time, tty, wave, zlib

W, H, FPS, RATE, LENGTH = 368, 448, 60, 32000, 39.5
# The finger, once the show has given way to the drum pad at 30.6 s: seconds, x, y, how long, and where it drags to.
# It fills in the hats, adds a kick, and turns to "rush".
TOUCHES = [(33.2, 79, 233, 0.6, 247, 233), (34.3, 289, 117, 0.06), (35.5, 266, 345, 0.06)]
QUIET = 2 * FPS  # frames before the first picture: what the drum pad was playing dies away
DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "build", "film")
PICTURE, SOUND = os.path.join(DIR, "board.rgb"), os.path.join(DIR, "board.wav")


def finger(n):
    for t, x, y, long, *to in TOUCHES:
        k = (n - round(t * FPS)) / max(round(long * FPS), 1)
        if 0 <= k < 1:
            tx, ty = to or (x, y)
            return 1 << 31 | round(x + (tx - x) * k) << 16 | round(y + (ty - y) * k)
    return 0


class Board:
    def __init__(self, port):
        self.fd = os.open(port, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
        tty.setraw(self.fd)
        self.buf = bytearray()
        self.before = bytes(W * H * 2)
        self.again = 0

    def say(self, line):
        os.write(self.fd, line.encode() + b"\n")

    def fill(self, n):
        """Until `n` bytes are here. False when the board says nothing for two seconds."""
        while len(self.buf) < n:
            if not select.select([self.fd], [], [], 2)[0]:
                return False
            self.buf += os.read(self.fd, 65536)
            if b"Backtrace:" in self.buf or b"BLOOD TRAP" in self.buf:
                time.sleep(0.3)
                sys.exit("CRASHED: " + bytes(self.buf + os.read(self.fd, 4096)).decode(errors="replace"))
        return True

    def take(self, want):
        """One frame: its sound and its picture, or None when it did not come whole."""
        while (at := self.buf.find(b"FILM")) < 0:
            if not self.fill(len(self.buf) + 1):
                return None
        del self.buf[:at]
        if not self.fill(20):
            return None
        n, samples, packed, crc = struct.unpack("<4I", self.buf[4:20])
        if n != want or samples > 4096 or packed > W * H * 2 + 256 or not self.fill(20 + samples * 2 + packed):
            return None
        pcm = bytes(self.buf[20:20 + samples * 2])
        picture = self.unpack(bytes(self.buf[20 + samples * 2:20 + samples * 2 + packed])) if packed else b""
        if zlib.crc32(picture, zlib.crc32(pcm)) != crc:
            return None
        del self.buf[:20 + samples * 2 + packed]
        self.before = picture or self.before
        return pcm, picture

    def unpack(self, data):
        """See film_pack in port/main.c."""
        out, i = bytearray(), 0
        while i < len(data):
            word = data[i] | data[i + 1] << 8
            kind, n = word >> 14, (word & 16383) * 2
            i += 2
            if kind == 0:
                out += (bytes(out[-8:]) * (n // 8 + 1))[:n]
            elif kind == 1:
                out += self.before[len(out):len(out) + n]
            else:
                out += data[i:i + n]
                i += n
        return bytes(out)

    def frame(self, n, touch, picture):
        self.say(f"film {touch:x} {picture:d}")
        for _ in range(5):
            got = self.take(n)
            if got:
                return got
            while select.select([self.fd], [], [], 0.3)[0]:
                os.read(self.fd, 65536)
            self.buf.clear()
            self.again += 1
            self.say("film again")
        sys.exit(f"frame {n} did not come in five tries")


def shoot(port, seconds):
    os.makedirs(DIR, exist_ok=True)
    board, frames, began, sound = Board(port), round(seconds * FPS), time.time(), bytearray()
    board.say("")
    board.say("scene 2")
    with open(PICTURE, "wb") as out:
        for n in range(-QUIET, frames):
            if n == 0:
                board.say("scene 4")
            pcm, picture = board.frame(n + QUIET, finger(n), n >= 0)
            sound += pcm
            out.write(picture)
            if n > 0 and n % 300 == 0:
                print(f"{n} of {frames} frames, {(time.time() - began) / 60:.1f} minutes, {board.again} sent again", flush=True)
    board.frame(frames + QUIET, 0xffffffff, False)
    first = QUIET * RATE // FPS
    with wave.open(SOUND, "wb") as w:
        w.setparams((1, 2, RATE, 0, "NONE", ""))
        w.writeframes(bytes(sound[first * 2:(first + frames * RATE // FPS) * 2]))
    print(f"{frames} frames in {(time.time() - began) / 60:.1f} minutes, {board.again} sent again")


def encode(out):
    """Three times the size with hard edges: a video keeps colour at half the resolution, and this way none is lost.
    The synth peaks just under full scale, and AAC needs a little room above that."""
    seconds = os.path.getsize(PICTURE) / (W * H * 2 * FPS)
    subprocess.run(["ffmpeg", "-v", "error", "-y", "-f", "rawvideo", "-pix_fmt", "rgb565be", "-s", f"{W}x{H}", "-r", str(FPS), "-i", PICTURE,
                    "-i", SOUND, "-vf", f"scale={W * 3}:{H * 3}:flags=neighbor:out_color_matrix=bt709:out_range=tv,format=yuv420p",
                    "-c:v", "libx264", "-preset", "medium", "-crf", "16", "-colorspace", "bt709", "-color_primaries", "bt709", "-color_trc", "bt709",
                    "-af", f"volume=-1dB,afade=t=out:st={seconds - 0.3}:d=0.3", "-c:a", "aac", "-b:a", "192k", "-ar", "48000", "-movflags", "+faststart", out], check=True)
    print("saved", out)


if len(sys.argv) > 2:
    shoot(sys.argv[1], float(sys.argv[3]) if len(sys.argv) > 3 else LENGTH)
encode(sys.argv[-1] if len(sys.argv) == 2 else sys.argv[2])
