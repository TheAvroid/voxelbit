# canyonsteps.py -- the CANYON footfall bank (user 2026-10-30: "in the canyons world, can you play footsteps that would
# make sense on the canyon. maybe like a stone floor? make sure its high quality"): game/sound/nature/steps/canyon_<n>.mp3
#   sixteen real boot-on-bare-stone footfalls, sliced from Joshua Reinhardt's "BOOT_CONC CLEAN_WALK" (Ultimate Bare Feet
#   Expansion, GDC 2018 -- 48 kHz mono, the source the stone bank's short takes came from) with their natural tail kept
#   (0.34 s, where the stone bank's are cut at ~0.15), and under each a faint SANDSTONE GRIT: the high-passed scuff of
#   a PMSFX dirt & gravel single step (GDC 2019, 96 kHz), 16 dB under the heel and 6-14 ms behind it -- the dust and
#   sand that lies on the canyon's rock. Levelled to the stone bank's loudest-100 ms RMS, so the bag never lurches.
# The raw takes are fetched with tools/rzip.py into <snd>/dl/.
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

def loud100(x):
    w = int(0.1 * SR)
    if len(x) <= w: return np.sqrt(np.mean(x * x))
    c = np.cumsum(np.concatenate([[0.0], x * x]))
    return np.sqrt((c[w:] - c[:-w]).max() / w)

def onsets(x, thr=0.15, gap=0.3):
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
    if len(y) < int(dur * SR): y = np.pad(y, (0, int(dur * SR) - len(y)))
    f = int(0.09 * SR); y[-f:] *= np.linspace(1, 0, f) ** 2
    fi = int(0.002 * SR); y[:fi] *= np.linspace(0, 1, fi)
    return y

stone = [load(os.path.join(STEPS, 'stone_%d.mp3' % k)) for k in range(1, 17) if os.path.exists(os.path.join(STEPS, 'stone_%d.mp3' % k))]
target = float(np.median([loud100(s) for s in stone]))
print('target loudest-100ms rms', round(20 * np.log10(target), 1), 'dBFS over', len(stone), 'stone takes')

boot = hp(load(os.path.join(SND, 'dl', 'BOOT_CONC CLEAN_WALK.R.wav')), 40)
on = onsets(boot)
print('%d onsets, step gap median %.3f s' % (len(on), float(np.median(np.diff(on)))))
dur = 0.34
cand = [cut(boot, t, dur) for t in on if t + dur < len(boot) / SR]
lv = np.array([loud100(c) for c in cand])
pick = sorted(np.argsort(np.abs(np.log(lv / np.median(lv))))[:16])

grit = []
for n in ('PM_SDNG_Single_Step_Footstep_46.wav', 'PM_SDNG_Single_Step_Footstep_19.wav'):
    g = hp(load(os.path.join(SND, 'dl', n)), 1500, 4)
    for t in onsets(g, 0.2, 0.08)[:4]:
        grit.append(cut(g, t, 0.16, pre=0.002))
print('grit layers', len(grit))

rng = np.random.default_rng(0xCA7)
for k, i in enumerate(pick, 1):
    y = cand[i].copy()
    g = grit[(k - 1) % len(grit)]
    g = g * (loud100(y) / max(loud100(g), 1e-9)) * 10 ** (-16.0 / 20)
    off = int(0.006 * SR) + int(rng.integers(0, int(0.008 * SR)))
    n = min(len(g), len(y) - off)
    y[off:off + n] += g[:n]
    for _ in range(3):
        y = y * (target / max(loud100(y), 1e-9))
        a = np.abs(y); over = a > 0.6
        y[over] = np.sign(y[over]) * (0.6 + 0.29 * np.tanh((a[over] - 0.6) / 0.29))
    st = np.stack([y, y], axis=1).astype(np.float32)
    wav = os.path.join(OUT, 'canyon_%d.wav' % k)
    wavfile.write(wav, SR, st)
    subprocess.run(['ffmpeg', '-v', 'error', '-y', '-i', wav, '-c:a', 'libmp3lame', '-b:a', '192k',
                    os.path.join(STEPS, 'canyon_%d.mp3' % k)], check=True)
    print('canyon_%d  step %d at %.2f s  %.3f s  peak %.1f dBFS  loud100 %.1f dBFS' % (
        k, i, on[i], len(y) / SR, 20 * np.log10(np.abs(y).max()), 20 * np.log10(loud100(y))))
