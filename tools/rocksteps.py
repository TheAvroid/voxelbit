# (kept in tools/ 2026-10-11; the raw takes it reads are fetched with tools/rzip.py from ftpmirror.your.org/pub/misc/sonniss{2017,2020}/ -- Part 8of9 "289_Foley_Footsteps_Rocks_Sneaker", Part14of14 "Wav Junction Sound Effects - Rocks/0093", "/0119" -- into <snd>/raw/rockland.wav, drag3.wav, drag29.wav)
# rocksteps.py -- the ROCK footfall bank (user 2026-10-11: "when walking on granite or rock, play a high
# quality walking sound for that material"): game/sound/nature/steps/rock_<n>.mp3
#   rock_1..9   real sneaker-on-rock contacts, sliced from Tovusound's 289 "Rocks Sneaker Jump Land"
#   rock_10..16 designed: a hard boot heel (the stone bank's concrete takes) under a granite grit scuff
#               (Wav Junction 0093 / 0119 "Rock Quick Drag On Rock"), high-passed, 10 ms behind the heel
# Every take levelled to the stone bank's own loudest-100 ms RMS, so the bag never lurches.
import os, subprocess, sys, numpy as np
from scipy.io import wavfile
from scipy.signal import butter, sosfilt, resample_poly

SND = sys.argv[1]            # scratchpad/snd
STEPS = sys.argv[2]          # game/sound/nature/steps
OUT = os.path.join(SND, 'out'); os.makedirs(OUT, exist_ok=True)
SR = 48000

def load(path):
    if path.endswith('.mp3'):
        wav = os.path.join(OUT, os.path.basename(path) + '.wav')
        subprocess.run(['ffmpeg', '-v', 'error', '-y', '-i', path, '-ar', str(SR), '-ac', '1', '-c:a', 'pcm_f32le', wav], check=True)
        path = wav
    sr, x = wavfile.read(path)
    if x.dtype == np.int16: x = x / 32768.0
    elif x.dtype == np.int32: x = x / 2147483648.0
    x = x.astype(np.float64)
    if x.ndim > 1: x = x.mean(axis=1)
    if sr != SR:
        g = np.gcd(sr, SR); x = resample_poly(x, SR // g, sr // g)
    return x

def hp(x, hz, order=2): return sosfilt(butter(order, hz, 'highpass', fs=SR, output='sos'), x)
def lp(x, hz, order=2): return sosfilt(butter(order, hz, 'lowpass', fs=SR, output='sos'), x)

def loud100(x):
    w = int(0.1 * SR)
    if len(x) <= w: return np.sqrt(np.mean(x * x))
    c = np.cumsum(np.concatenate([[0.0], x * x]))
    return np.sqrt((c[w:] - c[:-w]).max() / w)

def cut(x, t0, dur, pre=0.008):
    """from 8 ms before the first sample over a quarter of the peak near t0, dur seconds, faded out"""
    a = max(0, int((t0 - 0.03) * SR)); seg = x[a:a + int(0.25 * SR)]
    pk = np.abs(seg).max(); first = np.argmax(np.abs(seg) > pk / 4)
    s = max(0, a + first - int(pre * SR))
    y = x[s:s + int(dur * SR)].copy()
    f = int(0.07 * SR); y[-f:] *= np.linspace(1, 0, f) ** 2
    fi = int(0.002 * SR); y[:fi] *= np.linspace(0, 1, fi)
    return y

def onsets(x, thr=0.12, gap=0.12):
    hop = int(0.005 * SR)
    env = np.array([np.abs(x[i:i + hop]).max() for i in range(0, len(x) - hop, hop)])
    pk = env.max(); out = []; last = -9
    for i, e in enumerate(env):
        t = i * 0.005
        if e > pk * thr and t - last > gap: out.append(t); last = t
    return out

# the stone bank's weight: the target
stone = [load(os.path.join(STEPS, 'stone_%d.mp3' % k)) for k in range(1, 17) if os.path.exists(os.path.join(STEPS, 'stone_%d.mp3' % k))]
target = float(np.median([loud100(s) for s in stone]))
print('target loudest-100ms rms', round(20 * np.log10(target), 1), 'dBFS over', len(stone), 'stone takes')

takes = []
land = hp(load(os.path.join(SND, 'raw', 'rockland.wav')), 70)
lo = [t for t in onsets(land) if t < 9.0]
# the two-feet landings: keep the strongest 9, one footfall each (0.30 s -- the second foot's
# crunch rides in the tail, which is what a step onto loose granite grit sounds like)
for t in lo[:9]:
    takes.append(cut(land, t, 0.30))
print('rock contacts', len(takes), 'from onsets', [round(t, 2) for t in lo])

drags = [hp(load(os.path.join(SND, 'raw', n)), 1200, 4) for n in ('drag3.wav', 'drag29.wav')]
grit = []
for d in drags:
    for t in onsets(d, 0.2, 0.1)[:4]:
        g = cut(d, t, 0.14, pre=0.002)
        grit.append(g)
rng = np.random.default_rng(0x9E37)
for i in range(7):
    heel = stone[i % len(stone)].copy()
    heel = heel[:int(0.30 * SR)] if len(heel) > int(0.30 * SR) else np.pad(heel, (0, int(0.30 * SR) - len(heel)))
    heel = lp(heel, 6500)                       # the concrete's ring off: granite is duller underfoot
    g = grit[i % len(grit)] * 10 ** (-9.0 / 20) # the grit 9 dB under the heel's level
    g *= loud100(heel) / max(loud100(g), 1e-9) * 10 ** (-9.0 / 20) / 10 ** (-9.0 / 20)
    off = int(0.010 * SR) + int(rng.integers(0, int(0.008 * SR)))
    y = heel.copy(); n = min(len(g), len(y) - off)
    y[off:off + n] += g[:n] * 0.35
    takes.append(y)

for k, y in enumerate(takes, 1):
    # levelled, then a soft knee over 0.6 so a sharp heel transient does not drag the whole take down
    # to the -1 dBFS ceiling; twice, since the knee takes a little of the loudness back
    for _ in range(3):
        y = y * (target / max(loud100(y), 1e-9))
        a = np.abs(y); over = a > 0.6
        y[over] = np.sign(y[over]) * (0.6 + 0.29 * np.tanh((a[over] - 0.6) / 0.29))
    st = np.stack([y, y], axis=1).astype(np.float32)
    wav = os.path.join(OUT, 'rock_%d.wav' % k)
    wavfile.write(wav, SR, st)
    mp3 = os.path.join(STEPS, 'rock_%d.mp3' % k)
    subprocess.run(['ffmpeg', '-v', 'error', '-y', '-i', wav, '-c:a', 'libmp3lame', '-b:a', '128k', mp3], check=True)
    print('rock_%d  %.3f s  peak %.1f dBFS  loud100 %.1f dBFS' % (k, len(y) / SR, 20 * np.log10(np.abs(y).max()), 20 * np.log10(loud100(y))))
