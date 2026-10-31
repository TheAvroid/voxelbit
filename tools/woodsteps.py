# woodsteps.py -- the WOOD footfall bank (user 2026-10-30: "play wooden footsteps when walking in the cabin and on the
# stairs. find a high quality sound"): game/sound/nature/steps/wood_<n>.mp3
#   sixteen real shoe-on-wooden-stair footfalls, sliced from "1879 - Footsteps - Wooden Stairs - Down - 80 fpm - Loop"
#   (Sonniss GDC bundle, 96 kHz / 24-bit mono; fetched with tools/rzip.py into <snd>/dl/stairs.wav)
# The steadiest sixteen of its ~40 steps (loudness nearest the median), a 30 Hz high-pass for the rumble, each levelled
# to the stone bank's own loudest-100 ms RMS, 1.5 dB under it -- a floor indoors, not a stone yard.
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

def loud100(x):
    w = int(0.1 * SR)
    if len(x) <= w: return np.sqrt(np.mean(x * x))
    c = np.cumsum(np.concatenate([[0.0], x * x]))
    return np.sqrt((c[w:] - c[:-w]).max() / w)

def onsets(x, thr=0.12, gap=0.35):
    hop = int(0.005 * SR)
    env = np.array([np.abs(x[i:i + hop]).max() for i in range(0, len(x) - hop, hop)])
    pk = env.max(); out = []; last = -9
    for i, e in enumerate(env):
        t = i * 0.005
        if e > pk * thr and t - last > gap: out.append(t); last = t
    return out

def cut(x, t0, dur, pre=0.008):
    a = max(0, int((t0 - 0.03) * SR)); seg = x[a:a + int(0.25 * SR)]
    pk = np.abs(seg).max(); first = np.argmax(np.abs(seg) > pk / 4)
    s = max(0, a + first - int(pre * SR))
    y = x[s:s + int(dur * SR)].copy()
    f = int(0.08 * SR); y[-f:] *= np.linspace(1, 0, f) ** 2
    fi = int(0.002 * SR); y[:fi] *= np.linspace(0, 1, fi)
    return y

stone = [load(os.path.join(STEPS, 'stone_%d.mp3' % k)) for k in range(1, 17) if os.path.exists(os.path.join(STEPS, 'stone_%d.mp3' % k))]
target = float(np.median([loud100(s) for s in stone])) * 10 ** (-1.5 / 20)
print('target loudest-100ms rms', round(20 * np.log10(target), 1), 'dBFS')

x = sosfilt(butter(2, 30, 'highpass', fs=SR, output='sos'), load(os.path.join(SND, 'dl', 'stairs.wav')))
on = onsets(x)
gaps = np.diff(on)
print('%d onsets, step gap median %.3f s' % (len(on), float(np.median(gaps))))
dur = min(0.42, float(np.median(gaps)) - 0.05)
cand = [cut(x, t, dur) for t in on if t + dur < len(x) / SR]
lv = np.array([loud100(c) for c in cand])
pick = np.argsort(np.abs(np.log(lv / np.median(lv))))[:16]
for k, i in enumerate(sorted(pick), 1):
    y = cand[i]
    for _ in range(3):
        y = y * (target / max(loud100(y), 1e-9))
        a = np.abs(y); over = a > 0.6
        y[over] = np.sign(y[over]) * (0.6 + 0.29 * np.tanh((a[over] - 0.6) / 0.29))
    st = np.stack([y, y], axis=1).astype(np.float32)
    wav = os.path.join(OUT, 'wood_%d.wav' % k)
    wavfile.write(wav, SR, st)
    subprocess.run(['ffmpeg', '-v', 'error', '-y', '-i', wav, '-c:a', 'libmp3lame', '-b:a', '128k',
                    os.path.join(STEPS, 'wood_%d.mp3' % k)], check=True)
    print('wood_%d  step %d at %.2f s  %.3f s  peak %.1f dBFS  loud100 %.1f dBFS' % (
        k, i, on[i], len(y) / SR, 20 * np.log10(np.abs(y).max()), 20 * np.log10(loud100(y))))
