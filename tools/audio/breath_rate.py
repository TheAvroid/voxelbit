# breath_rate.py -- each take's breaths: the envelope's peaks (inhale/exhale bursts), their times and the rate
#   py -3.13 breath_rate.py <wav>...
import sys
import numpy as np
from scipy.io import wavfile
from scipy.signal import find_peaks

for f in sys.argv[1:]:
    sr, x = wavfile.read(f)
    x = x.astype(np.float32)
    if x.ndim > 1: x = x.mean(axis=1)
    x /= 32768.0
    hop = sr // 100
    env = np.sqrt(np.convolve(x * x, np.ones(hop * 4) / (hop * 4), mode='same'))[::hop]   # 40 ms RMS, 10 ms steps
    db = 20 * np.log10(env + 1e-9)
    floor, top = np.percentile(db, 10), np.percentile(db, 99)
    pk, _ = find_peaks(db, height=floor + 0.5 * (top - floor), distance=25, prominence=6)
    t = pk / 100.0
    gaps = np.diff(t)
    print(f'{f.split(chr(92))[-1]:<42} {len(x)/sr:5.1f} s  floor {floor:6.1f} dB  top {top:6.1f}  bursts {len(pk):2d}  '
          f'every {np.median(gaps) if len(gaps) else 0:4.2f} s  at {np.round(t, 2).tolist()[:24]}')
