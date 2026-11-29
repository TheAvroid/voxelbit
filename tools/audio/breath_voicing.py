# breath_voicing.py -- how much of each breathing take is VOICED (a pitched grunt or groan) rather than plain breath:
# per 40 ms frame above the noise floor, the normalised autocorrelation's best peak at 70..400 Hz -- breath is noise
# (peak < 0.4), a voice is periodic (peak > 0.6). Prints the voiced share of the take's breath and where the voiced runs are.
#   py -3.13 breath_voicing.py <wav>...
import sys
import numpy as np
from scipy.io import wavfile
from scipy.signal import butter, sosfilt

for f in sys.argv[1:]:
    sr, x = wavfile.read(f)
    x = x.astype(np.float64)
    if x.ndim > 1: x = x.mean(axis=1)
    x /= max(1.0, np.max(np.abs(x)))
    x = sosfilt(butter(4, [60, 1500], btype='band', fs=sr, output='sos'), x)
    n = int(0.04 * sr); hop = n // 2
    lo, hi = int(sr / 400), int(sr / 70)
    rms, peak = [], []
    for s in range(0, len(x) - n, hop):
        w = x[s:s + n] * np.hanning(n)
        e = float(np.sqrt(np.mean(w * w)))
        ac = np.correlate(w, w, 'full')[n - 1:]
        p = float(np.max(ac[lo:hi]) / ac[0]) if ac[0] > 0 else 0.0
        rms.append(e), peak.append(p)
    rms, peak = np.array(rms), np.array(peak)
    db = 20 * np.log10(rms + 1e-9)
    active = db > np.percentile(db, 95) - 25
    voiced = active & (peak > 0.6)
    t = np.arange(len(db)) * hop / sr
    runs, cur = [], None
    for i, v in enumerate(voiced):
        if v and cur is None: cur = t[i]
        if not v and cur is not None:
            if t[i] - cur >= 0.08: runs.append((round(cur, 2), round(t[i] - cur, 2)))
            cur = None
    print(f"{f.split(chr(92))[-1]:<42} {len(x)/sr:5.1f} s  voiced {100*voiced.sum()/max(1,active.sum()):4.0f}% of the breath  runs {runs[:8]}")
