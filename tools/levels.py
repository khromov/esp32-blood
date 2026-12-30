"""Loudness per bar of a WAV, to catch silence, clipping and imbalance. usage: levels.py FILE SECONDS_PER_BAR"""
import array, math, sys, wave
w = wave.open(sys.argv[1]); a = array.array("h", w.readframes(w.getnframes())); n = int(float(sys.argv[2]) * w.getframerate())
for i in range(0, len(a) - n // 2, n):
    b = a[i:i+n]; rms = math.sqrt(sum(x*x for x in b)/len(b))/32768; pk = max(map(abs, b))/32768
    d = [b[k]-b[k-1] for k in range(1,len(b))]; hi = math.sqrt(sum(x*x for x in d)/len(d))/32768
    print(f"bar {i//n - (3 if n > 70000 else 0):3d}  rms {rms:.3f}  peak {pk:.2f}  bright {hi/max(rms,1e-6):.2f}  " + "#"*int(rms*120))
