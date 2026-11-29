# heartbeat_loop.py -- the near-death heartbeat (user 2026-11-29: "when the player is close to death, play a heartbeat sound,
# high quality"), from Beeld en Geluid's "70 hartslagen per minuut" (a real heart, 96 kHz, CC BY-SA 3.0 -- Wikimedia Commons;
# source/audio/heartbeat/SOURCE.txt). Its lub-dub is steady (lub, dub 0.27 s later, the next lub 0.80 s on -- ~75 bpm).
#   1. 22 Hz - 900 Hz band: the thump and its knock kept, the recording's hiss above it gone
#   2. a downward expander between the beats (the room under them -10 dB at most, slow release -- never gated dead)
#   3. 12 whole beats cut at the quiet before a lub, from the steadiest stretch, looped with a 60 ms crossfade in that quiet
#   4. levelled to -21 LUFS (breath_run.wav's), 48 kHz stereo 16-bit -> game/sound/player/heartbeat.wav
#   5. THE FAST ONE (user 2026-11-29: "have the heart beat start on the second to last step. but on the last step, have the
#      heartbeat a little faster"): the same 12 beats, each cut 80 ms before its lub and held FAST_S long -- the quiet after
#      the dub shortened, nothing resampled, so the heart keeps its pitch -> heartbeat_fast.wav (~97 bpm)
#   py -3.13 heartbeat_loop.py
import os, re, subprocess, tempfile
import numpy as np
from scipy.io import wavfile
from scipy.signal import butter, sosfiltfilt

SRC = r'C:\voxelbit\source\audio\heartbeat\beeldengeluid_70bpm.ogg'
OUT = r'C:\voxelbit\game\sound\player\heartbeat.wav'
OUT_FAST = r'C:\voxelbit\game\sound\player\heartbeat_fast.wav'
FAST_S = 0.62
SR = 48000
BEATS = 12


def ff(args):
    subprocess.run(['ffmpeg', '-hide_banner', '-loglevel', 'error', '-y'] + args, check=True)


def lufs(path):
    r = subprocess.run(['ffmpeg', '-hide_banner', '-nostats', '-i', path, '-af', 'ebur128', '-f', 'null', '-'], capture_output=True, text=True)
    return float(re.findall(r'I:\s+(-?[\d.]+) LUFS', r.stderr)[-1])


def main():
    tmp = tempfile.mkdtemp()
    raw = os.path.join(tmp, 'raw.wav')
    ff(['-i', SRC, '-ar', str(SR), '-ac', '2', '-c:a', 'pcm_f32le', raw])
    sr, x = wavfile.read(raw)
    x = x.astype(np.float64)
    # 1. the band
    x = sosfiltfilt(butter(4, [22.0, 900.0], btype='bandpass', fs=SR, output='sos'), x, axis=0)
    m = x.mean(1)
    hop = SR // 200   # 5 ms
    env = np.sqrt(np.convolve(m * m, np.ones(hop * 2) / (hop * 2), 'same'))
    e = env[::hop]
    db = 20 * np.log10(e + 1e-12)
    floor = np.percentile(db, 20)
    # the beats: peaks over floor + 14 dB, 75 ms apart at least
    pk = [i for i in range(1, len(db) - 1) if db[i] >= db[i - 1] and db[i] > db[i + 1] and db[i] > floor + 14]
    beats = []
    for i in pk:
        if beats and i - beats[-1] < 15:
            if db[i] > db[beats[-1]]: beats[-1] = i
            continue
        beats.append(i)
    t = np.array(beats) * hop / SR
    # the lubs: a beat whose NEXT comes ~0.27 s later (the dub) and whose previous was ~0.5 s before
    lubs = [k for k in range(1, len(t) - 1) if 0.18 < t[k + 1] - t[k] < 0.36 and t[k] - t[k - 1] > 0.4]
    lt = t[lubs]
    lv = db[np.array(beats)[lubs]]
    # 3. the steadiest BEATS cycles: periods and levels with the least spread, past the first 5 s
    best, bestS = None, 1e9
    for a in range(len(lt) - BEATS):
        if lt[a] < 5.0: continue
        per = np.diff(lt[a:a + BEATS + 1])
        if per.max() > 1.0 or per.min() < 0.6: continue
        s = per.std() * 40.0 + lv[a:a + BEATS + 1].std()
        if s < bestS: best, bestS = a, s
    assert best is not None, 'no steady stretch'
    per = np.diff(lt[best:best + BEATS + 1])
    print(f'stretch at {lt[best]:.2f} s, {BEATS} beats, period {per.mean():.3f} s (+-{per.std()*1000:.0f} ms) = {60/per.mean():.1f} bpm, levels +-{lv[best:best+BEATS+1].std():.1f} dB')
    # cut at the quietest point in the 0.3 s before a lub
    def quietBefore(tl):
        a, b = int((tl - 0.30) * SR / hop), int((tl - 0.04) * SR / hop)
        return (a + int(np.argmin(e[a:b]))) * hop
    s0, s1 = quietBefore(lt[best]), quietBefore(lt[best + BEATS])
    fade = int(0.060 * SR)
    seg = x[s0:s1 + fade].copy()
    # 2. the expander: under (beat level - 22 dB) the gain falls 1:2, at most -10 dB; attack 3 ms, release 120 ms
    se = env[s0:s1 + fade]
    sdb = 20 * np.log10(se + 1e-12)
    thr = np.percentile(sdb, 97) - 22.0
    gdb = np.clip((sdb - thr), -20.0, 0.0) * 0.5
    g = 10 ** (gdb / 20)
    sm = np.empty_like(g)
    ka, kr = np.exp(-1 / (0.003 * SR)), np.exp(-1 / (0.120 * SR))
    y = g[0]
    for i, v in enumerate(g):
        k = ka if v < y else kr
        y = k * y + (1 - k) * v
        sm[i] = y
    seg *= sm[:, None]
    # the loop: its tail (the 60 ms past the cut) crossfaded into its head
    L = s1 - s0
    loop = seg[:L].copy()
    w = np.linspace(0.0, 1.0, fade)[:, None]
    loop[:fade] = loop[:fade] * np.sqrt(w) + seg[L:L + fade] * np.sqrt(1 - w)
    # 5. the fast one: each beat from 80 ms before its lub, FAST_S long, 4 ms in and 40 ms out
    n = int(FAST_S * SR)
    fi, fo = int(0.004 * SR), int(0.040 * SR)
    win = np.ones(n)
    win[:fi] = np.linspace(0.0, 1.0, fi)
    win[n - fo:] = np.linspace(1.0, 0.0, fo)
    pieces = []
    for k in range(BEATS):
        a = int((lt[best + k] - 0.08) * SR) - s0
        pieces.append(seg[a:a + n] * win[:, None])
    fast = np.concatenate(pieces)

    # 4. level
    def level(lp, path):
        pre = os.path.join(tmp, 'pre.wav')
        wavfile.write(pre, SR, (lp / max(1e-9, np.abs(lp).max()) * 0.5).astype(np.float32))
        gain = 10 ** ((-21.0 - lufs(pre)) / 20) * 0.5 / max(1e-9, np.abs(lp).max())
        out = lp * gain
        pkv = np.abs(out).max()
        if pkv > 0.89:   # (-1 dBFS)
            out *= 0.89 / pkv
            print(f'peak-limited: {20*np.log10(0.89/pkv):.1f} dB')
        wavfile.write(path, SR, np.round(np.clip(out, -1, 1) * 32767).astype(np.int16))
        print(f'{path}: {len(lp)/SR:.2f} s, {lufs(path):.1f} LUFS, peak {20*np.log10(np.abs(out).max()):.1f} dBFS')
    level(loop, OUT)
    level(fast, OUT_FAST)


if __name__ == '__main__':
    main()
