# breath_loops.py -- the player's three breathing loops, from VoiceBosch's BREATHING SOUNDS pack (CC BY-SA 4.0,
# source/audio/breathing/voicebosch/, SOURCE.txt). Measured with breath_voicing.py: only "01 Recovery Breathing (Moderate)"
# (1% voiced) and "07 Exertion Breathing" (2%) are plain breath -- the rest carry the voice's groans.
#   run   <- 07 Exertion Breathing as recorded: a steady breath every ~1.06 s
#            (user 2026-11-29: "make the current walking breathing sound the running sound" -- 03 Intense, 71% voiced, is out:
#             "I dont want the vocals in the ruuning breathing sound. I just want breathing, no voices")
#   walk  <- 01's single breaths, each at its own speed, laid one every ~1.5 s
#   idle  <- the same breaths, softer (4.5 kHz low-pass, -3 dB), one every ~2.4 s
#            (user, the same message: "the idle sound sounds robotic" -- it was 07 slowed to 0.55 by atempo; now NOTHING is
#             stretched: real breaths, spaced)
# Laid breaths get a little timing and level of their own (seeded, so a rebuild is the same file) and the loop is circular
# (a breath crossing its end wraps to its start), so it never repeats audibly at a seam. Levelled (ebur128), 48 kHz stereo.
#   py -3.13 breath_loops.py
import os, re, subprocess, tempfile
import numpy as np
from scipy.io import wavfile

SRC = r'C:\voxelbit\source\audio\breathing\voicebosch'
OUT = r'C:\voxelbit\game\sound\player'
os.makedirs(OUT, exist_ok=True)
SR = 48000


def ff(args):
    subprocess.run(['ffmpeg', '-hide_banner', '-loglevel', 'error', '-y'] + args, check=True)


def lufs(path):
    r = subprocess.run(['ffmpeg', '-hide_banner', '-nostats', '-i', path, '-af', 'ebur128', '-f', 'null', '-'], capture_output=True, text=True)
    return float(re.findall(r'I:\s+(-?[\d.]+) LUFS', r.stderr)[-1])


def unvoice(x):
    """THE VOICE OUT, THE AIR KEPT (user 2026-11-29: "I still hear the mans voice behind the breath.. I just want breathing"):
    a voice is HARMONIC -- a stack of steady partials, horizontal lines in a spectrogram -- breath is broadband noise. Per
    channel: an STFT (46 ms), the magnitude median-filtered along TIME (the harmonic estimate) and along FREQUENCY (the noise
    estimate), and a soft mask that keeps the bins where noise wins (Fitzgerald's HPSS, margin 2, power 2) -- the partials
    go, the hiss stays. Then nothing under 250 Hz (a man's voice hums at 90-150 Hz and its first partials; breath has none)"""
    from scipy.signal import stft, istft
    from scipy.ndimage import median_filter
    out = np.zeros_like(x)
    for c in range(x.shape[1]):
        f, t, Z = stft(x[:, c], fs=SR, nperseg=2048, noverlap=1536)
        M = np.abs(Z)
        Hm = median_filter(M, size=(1, 17))   # along time: the steady partials
        Pm = median_filter(M, size=(17, 1))   # along frequency: the broadband air
        keep = Pm ** 2 / (Pm ** 2 + (2.0 * Hm) ** 2 + 1e-12)
        keep = np.maximum(keep, (Hm < Pm).astype(float))   # (where the air is louder than any partial, all of it)
        hp = np.clip((f - 180.0) / 140.0, 0.0, 1.0)[:, None]   # (a soft high-pass: 0 at 180 Hz, 1 from 320 Hz)
        _, y = istft(Z * keep * hp, fs=SR, nperseg=2048, noverlap=1536)
        out[:, c] = y[:len(x)] if len(y) >= len(x) else np.pad(y, (0, len(x) - len(y)))
    return out


def load(name, filt='anull'):
    tmp = os.path.join(tempfile.gettempdir(), 'breath_src.wav')
    ff(['-i', os.path.join(SRC, name), '-af', filt + ',aresample=48000', '-ac', '2', '-c:a', 'pcm_f32le', tmp])
    return unvoice(wavfile.read(tmp)[1].astype(np.float64))


def write(name, x, target):
    tmp = os.path.join(tempfile.gettempdir(), name + '_pre.wav')
    wavfile.write(tmp, SR, (x / max(np.max(np.abs(x)), 1e-9) * 0.5).astype(np.float32))
    out = os.path.join(OUT, name + '.wav')
    ff(['-i', tmp, '-af', f'volume={target - lufs(tmp):.2f}dB,alimiter=limit=0.89:level=false', '-c:a', 'pcm_s16le', out])
    print(f'{name}: {len(x) / SR:.2f} s loop -> {out} {lufs(out):.1f} LUFS')


def breaths(x):
    """the take's single breaths: runs of the 20 ms envelope over its floor + 18 dB, each with 60 ms either side"""
    mono = x.mean(axis=1)
    hop = SR // 100
    env = np.sqrt(np.convolve(mono * mono, np.ones(hop * 2) / (hop * 2), mode='same'))[::hop]
    db = 20 * np.log10(env + 1e-9)
    on = db > np.percentile(db, 10) + 18
    out, s = [], None
    for i, v in enumerate(np.append(on, False)):
        if v and s is None: s = i
        if not v and s is not None:
            if i - s >= 12:   # (at least 120 ms: a breath, not a click)
                a, b = max(0, (s - 6) * hop), min(len(x), (i + 6) * hop)
                seg = x[a:b].copy()
                f = min(len(seg) // 4, int(0.03 * SR))
                ramp = np.linspace(0, 1, f)[:, None]
                seg[:f] *= ramp
                seg[-f:] *= ramp[::-1]
                out.append(seg)
            s = None
    return out


def airflow(segs, seed=3):
    """EACH BREATH AS AIR ALONE (user 2026-11-29, of the walking breath: "no voice in it"): the recording's vowel colour (the
    mouth's formants -- the "hah" a voice actor's breath carries) survives any filter. So each breath keeps its own SHAPE --
    its 10 ms loudness and how bright it is, frame by frame -- and its SOUND is airflow: noise in two broad bands (300-1500 Hz
    and 1500-6500 Hz, too wide to hold a formant), mixed by the original's own low/high balance and riding its envelope"""
    from scipy.signal import butter, sosfiltfilt
    rng = np.random.default_rng(seed)
    lo_sos = butter(2, [300, 1500], btype='band', fs=SR, output='sos')
    hi_sos = butter(2, [1500, 6500], btype='band', fs=SR, output='sos')
    hop = SR // 100
    out = []
    for seg in segs:
        m = seg.mean(axis=1)
        n = len(m)
        el = np.sqrt(np.convolve(sosfiltfilt(lo_sos, m) ** 2, np.ones(hop) / hop, mode='same'))
        eh = np.sqrt(np.convolve(sosfiltfilt(hi_sos, m) ** 2, np.ones(hop) / hop, mode='same'))
        noise = rng.standard_normal(n + 2 * SR // 10)
        nl = sosfiltfilt(lo_sos, noise)[SR // 10:SR // 10 + n]
        nh = sosfiltfilt(hi_sos, noise)[SR // 10:SR // 10 + n]
        nl /= np.sqrt(np.mean(nl ** 2)) + 1e-12
        nh /= np.sqrt(np.mean(nh ** 2)) + 1e-12
        y = nl * el + nh * eh
        out.append(np.stack([y, y], axis=1))
    return out


def laid(segs, period, count, seed, jitter=0.12, level_db=1.5):
    """`count` breaths in turn, one every `period` s (+-jitter), on a circular buffer"""
    rng = np.random.default_rng(seed)
    starts, t = [], 0.0
    for k in range(count):
        starts.append(t)
        t += period * (1.0 + rng.uniform(-jitter, jitter))
    n = int(t * SR)
    buf = np.zeros((n, 2))
    for k, st in enumerate(starts):
        seg = segs[k % len(segs)] * 10 ** (rng.uniform(-level_db, level_db) / 20)
        i0 = int(st * SR)
        for j in range(len(seg)):   # (wrapped)
            pass
        idx = (i0 + np.arange(len(seg))) % n
        np.add.at(buf, idx, seg)
    return buf


# run: 07 as recorded, cut at two quiet gaps and crossfaded (the old walk loop)
x = load('07. Exertion Breathing.wav')
mono = x.mean(axis=1)
hop = SR // 100
env = np.sqrt(np.convolve(mono * mono, np.ones(hop * 4) / (hop * 4), mode='same'))[::hop]
db = 20 * np.log10(env + 1e-9)
n = len(db)
s = 30 + int(np.argmin(db[30:int(0.3 * n)]))
e = int(0.7 * n) + int(np.argmin(db[int(0.7 * n):n - 105]))
S, E, X = s * hop, e * hop, int(0.25 * SR)
seg = x[S:E + X]
t = np.linspace(0, np.pi / 2, X)[:, None]
run = seg[:E - S].copy()
run[:X] = seg[:X] * np.sin(t) + seg[E - S:E - S + X] * np.cos(t)
write('breath_run', run, -21.0)

# walk + idle: 01's own breaths, spaced
segs = breaths(load('01. Recovery Breathing (Moderate).wav'))
print('01: %d breaths, %.2f..%.2f s' % (len(segs), min(len(q) for q in segs) / SR, max(len(q) for q in segs) / SR))
soft_w = breaths(load('01. Recovery Breathing (Moderate).wav', 'lowpass=f=5000'))
write('breath_walk', laid(airflow(soft_w), 1.5, 12, seed=7), -36.0)   # (-24 -> -30: "the walking breath is too loud"; -36 and softened: "I want the walking breath more subtle still")
soft = breaths(load('01. Recovery Breathing (Moderate).wav', 'lowpass=f=4500,volume=-3dB'))
write('breath_idle', laid(soft, 2.4, 10, seed=11, jitter=0.15), -27.0)
