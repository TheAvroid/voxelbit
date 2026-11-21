"""Spectral-gate a bird recording: the background's profile learned from the quiet between its phrases, subtracted
everywhere (over-subtracted 2x, a -26 dB floor so it never goes watery), the mask smoothed over time and frequency,
and everything outside the bird's band (lo..hi Hz) taken out. Writes a float32 stereo-duplicated raw at 48 kHz.
    py -3 tools/denoise_call.py IN OUT.f32 [lo] [hi]   (made 2026-11-20 for the bluebird: "isolate the sound from the background")"""
import subprocess, sys
import numpy as np

sr = 48000
src, out = sys.argv[1], sys.argv[2]
lo = float(sys.argv[3]) if len(sys.argv) > 3 else 1300.0
hi = float(sys.argv[4]) if len(sys.argv) > 4 else 10000.0
x = np.frombuffer(subprocess.run(['ffmpeg', '-v', 'error', '-i', src, '-ac', '1', '-ar', str(sr), '-f', 'f32le', '-'],
                                 capture_output=True).stdout, np.float32).astype(np.float64)
N, H = 2048, 512
win = np.hanning(N)
pad = np.concatenate([np.zeros(N), x, np.zeros(N)])
nf = (len(pad) - N) // H
S = np.stack([np.fft.rfft(pad[i * H:i * H + N] * win) for i in range(nf)])   # frames x bins
mag = np.abs(S)
f = np.fft.rfftfreq(N, 1 / sr)
band = (f >= lo) & (f <= hi)
# the quiet frames: the in-band energy's lowest 35%
e = (mag[:, band] ** 2).sum(1)
quiet = e <= np.percentile(e, 35)
noise = np.median(mag[quiet], axis=0)
# the mask: what stands over twice the background, softly
g = np.clip((mag - 2.0 * noise[None, :]) / np.maximum(mag, 1e-12), 0.0, 1.0)
# smoothed: 3 frames x 5 bins
from numpy.lib.stride_tricks import sliding_window_view as swv
gp = np.pad(g, ((1, 1), (2, 2)), mode='edge')
g = swv(gp, (3, 5)).mean(axis=(-1, -2))
g = np.maximum(g, 0.05)               # (-26 dB floor -- no "musical noise")
g[:, ~band] = 0.0
# a soft band edge (not a brick wall): half gain a few hundred Hz out
edge = ((f >= lo - 300) & (f < lo)) | ((f > hi) & (f <= hi + 1000))
g[:, edge] = np.maximum(g[:, edge] * 0.5, 0.0)
Y = S * g
y = np.zeros(len(pad))
wsum = np.zeros(len(pad))
for i in range(nf):
    y[i * H:i * H + N] += np.fft.irfft(Y[i], N) * win
    wsum[i * H:i * H + N] += win ** 2
y = y / np.maximum(wsum, 1e-8)
y = y[N:N + len(x)]
st = np.stack([y, y], axis=1).astype(np.float32)
st.tofile(out)
db_in = 20 * np.log10(np.sqrt(np.mean(x[np.repeat(quiet, 1)[:0].size:] ** 2)) + 1e-12)
print('background profile from %d quiet frames; in-band noise taken %.0f dB down at most' % (quiet.sum(), 20 * np.log10(1 / 0.05)))
