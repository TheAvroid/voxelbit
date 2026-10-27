"""THE CAVE'S BED -> game/sound/nature/cave.mp3, the Soundscape's kCave bed (platform/soundscape.h).

    py -3.13 tools/cave_bed.py

Take 2 (user 2026-10-26: "get a new cave ambience sound" + "make sure to add the mice sounds along with bat sounds to the
cave ambience" / "I meant high quality mouse and bat sounds"). Real recordings only, picked by measurement (band levels,
hum, events a minute, floor -- scratchpad caveana2.py):
  * THE AIR -- Robin Barstow, "The Zinc Mines" (Sonniss GDC 2017): "Ambience, Zinc Mine, Running Water Distant Cave
    Underground" (96 kHz / 24-bit, 85 s): a real underground space, its floor at -56 dB, water far off down the dark.
    A 34 Hz rumble under it: high-passed at 70 Hz (24 dB/oct).
  * THE COLONY -- marc.om, "Bat Sounds, Lod Cave, Thailand (March 10, 2019)" (Freesound 806574, CC0): a colony's
    chatter and wing flutter in a cave, steady, most of it 6-12 kHz. Its 39 Hz hum high-passed at 120 Hz. Tiled to the
    air's length with equal-power seams (38 s against 85: the two never line up the same way twice in a loop).
  * THE CHIRPS -- craigsmith, "G12-35-Bats Chirping" (Freesound 437967, CC0): distinct calls in a cave, ~42 a minute;
    a 60 Hz mains hum -> high-passed at 180 Hz; its first 2 s cut (the recordist's spoken slate). Laid in twice, a
    flurry each, faded in and out.
  * THE MICE -- shyguy014, "Mouse Squeaks" (Freesound 463789, CC0): a live mouse, noise-cleaned (floor -74 dB). Cut into
    its single squeaks (each burst 20 dB over the floor, gaps under 90 ms joined, 0.12-1.0 s kept) and scattered: a
    dozen through the loop, each levelled by its own loudness, its own place left to right, never two within 3 s.
  * THE DRIPS -- Soundrangers, "Hydrology Bubbles and Splashes" cave_drips_05_30_loop (Sonniss GDC 2018), as take 1.
Freesound's are the sounds' HQ previews (the originals need a log-in), in source/audio/cave/ with CREDITS.txt; the
Sonniss ones in source/audio/sonniss/ (no redistribution as standalone files -- game/sound/nature/ is gitignored).
Rejected: Shutter Sound's Niah cave (bats, but mostly its waterfall), Articulated Sounds' "EERIE Cave" (a designed
drone, 41 Hz), Bellingen's flying foxes (a fruit-bat roost's screaming in town, not a cave), the San Pedro take 1 air.

The mix is made a SEAMLESS loop the way every bed is -- its last 3 s faded into its first -- and brought to -20 LUFS
integrated through a look-ahead limiter at -1 dBFS, 48 kHz stereo, 192 kb/s mp3.
"""
import os, subprocess, sys
import numpy as np

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SON = os.path.join(ROOT, 'source', 'audio', 'sonniss')
FS = os.path.join(ROOT, 'source', 'audio', 'cave')
AIR = os.path.join(SON, 'zinc.wav')
DRIPS = os.path.join(SON, 'Soundrangers - cave_drips_05_30_loop.wav')
COLONY = os.path.join(FS, '806574_5417386-hq.mp3')
CHIRPS = os.path.join(FS, '437967_2524442-hq.mp3')
MICE = os.path.join(FS, '463789_7805928-hq.mp3')
OUT = os.path.join(ROOT, 'game', 'sound', 'nature', 'cave.mp3')
SR = 48000
XFADE = 3.0
rng = np.random.default_rng(0xCA7E)


def load(path, chain):
    raw = subprocess.run(['ffmpeg', '-v', 'error', '-i', path, '-af', chain, '-ac', '2', '-ar', str(SR), '-f', 'f32le', '-'],
                         capture_output=True, check=True).stdout
    return np.frombuffer(raw, np.float32).reshape(-1, 2).astype(np.float64)


def lufs(x):
    p = subprocess.run(['ffmpeg', '-hide_banner', '-f', 'f32le', '-ar', str(SR), '-ac', '2', '-i', '-', '-af', 'ebur128', '-f', 'null', '-'],
                       input=x.astype(np.float32).tobytes(), capture_output=True)
    lines = [l for l in p.stderr.decode().splitlines() if l.strip().startswith('I:')]
    return float(lines[-1].split()[1])


def to_lufs(x, target):
    return x * 10 ** ((target - lufs(x)) / 20.0)


def tile(x, n, seam=1.0):
    """x repeated to n samples, each joint an equal-power crossfade of `seam` seconds"""
    m = int(seam * SR)
    t = np.linspace(0.0, 1.0, m)[:, None]
    out = x.copy()
    while len(out) < n + m:
        head = out[-m:] * np.cos(0.5 * np.pi * t) + x[:m] * np.sin(0.5 * np.pi * t)
        out = np.concatenate([out[:-m], head, x[m:]])
    return out[:n]


def fade(x, s):
    m = min(int(s * SR), len(x) // 2)
    r = np.linspace(0.0, 1.0, m)[:, None]
    x = x.copy()
    x[:m] *= r
    x[-m:] *= r[::-1]
    return x


def pan(x, p):
    """mono-sum x placed at p (-1 left .. 1 right), equal power"""
    mono = x.mean(axis=1)
    a = 0.25 * np.pi * (p + 1.0)
    return np.stack([mono * np.cos(a), mono * np.sin(a)], axis=1) * np.sqrt(2.0)


def squeaks(x):
    """the single squeaks of a cleaned take: bursts 20 dB over its floor, gaps under 90 ms joined, 0.12-1.0 s kept"""
    mono = np.abs(x).mean(axis=1)
    w = int(0.01 * SR)
    env = 20 * np.log10(np.sqrt(np.convolve(mono ** 2, np.ones(w) / w, 'same')) + 1e-9)
    on = env > np.percentile(env, 10) + 20.0
    segs, i = [], 0
    while i < len(on):
        if not on[i]:
            i += 1
            continue
        j = i
        while j < len(on):
            k = j
            while k < len(on) and on[k]:
                k += 1
            g = k
            while g < len(on) and not on[g] and g - k < int(0.09 * SR):
                g += 1
            if g < len(on) and on[g]:
                j = g
                continue
            j = k
            break
        a, b = max(0, i - int(0.02 * SR)), min(len(x), j + int(0.06 * SR))
        if 0.12 * SR <= b - a <= 1.0 * SR:
            segs.append(fade(x[a:b], 0.01))
        i = j + 1
    return segs


def main():
    for p in (AIR, DRIPS, COLONY, CHIRPS, MICE):
        if not os.path.exists(p):
            sys.exit('cave_bed: %s is missing' % p)
    air = load(AIR, 'highpass=f=70:poles=2,highpass=f=70:poles=2,lowpass=f=14000:poles=2')
    n = len(air)
    air = to_lufs(air, -23.0)
    colony = to_lufs(tile(load(COLONY, 'highpass=f=120:poles=2,highpass=f=120:poles=2'), n), -30.0)
    drips = to_lufs(tile(load(DRIPS, 'highpass=f=160:poles=2,highpass=f=160:poles=2'), n, 0.05), -29.0)
    mix = air + colony + drips
    # THE CHIRPS: two flurries, a third and two thirds of the way through, each its own place left to right
    # (its first 2 s off: the recordist's SLATE -- a man's voice reading the take's number, 0.3-1.1 s, then the edit's
    #  silence -- user 2026-10-26: "in one of the cave sounds, theres a mans voice ... hes saying 55"; found by Whisper)
    chirps = fade(load(CHIRPS, 'atrim=start=2.0,asetpts=PTS-STARTPTS,highpass=f=180:poles=2,highpass=f=180:poles=2'), 2.0)
    chirps = to_lufs(chirps, -27.0)
    for at, p in ((0.18, -0.45), (0.62, 0.5)):
        a = int(at * n)
        seg = pan(chirps, p)[: n - a]
        mix[a:a + len(seg)] += seg
    # THE MICE: a dozen squeaks scattered, never two within 3 s, each its own level and place
    sq = squeaks(load(MICE, 'highpass=f=400:poles=2'))
    if not sq:
        sys.exit('cave_bed: no squeaks found in the mouse take')
    times = []
    while len(times) < 12:
        t = rng.uniform(XFADE + 1.0, n / SR - XFADE - 2.0)
        if all(abs(t - u) > 3.0 for u in times):
            times.append(t)
    for t in sorted(times):
        s = sq[int(rng.integers(len(sq)))]
        # (each squeak by its OWN loudness, 26-19 dB under full scale -- the air's is -28: the take's squeaks span 20 dB,
        #  and levelled by the loudest one's peak most of them sank under the water)
        g = 10 ** (rng.uniform(-26.0, -19.0) / 20.0) / (np.sqrt(np.mean(s ** 2)) + 1e-9)
        seg = pan(s, rng.uniform(-0.8, 0.8)) * g
        a = int(t * SR)
        mix[a:a + len(seg)] += seg[: n - a]
    # SEAMLESS: the last XFADE seconds faded (equal power) into the first, and dropped from the end
    m = int(XFADE * SR)
    t = np.linspace(0.0, 1.0, m)[:, None]
    head = mix[:m] * np.sin(0.5 * np.pi * t) + mix[-m:] * np.cos(0.5 * np.pi * t)
    loop = to_lufs(np.concatenate([head, mix[m:-m]]), -20.0)
    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    subprocess.run(['ffmpeg', '-v', 'error', '-y', '-f', 'f32le', '-ar', str(SR), '-ac', '2', '-i', '-',
                    '-af', 'alimiter=limit=0.891:attack=2:release=40:level=disabled', '-c:a', 'libmp3lame', '-b:a', '192k', OUT],
                   input=loop.astype(np.float32).tobytes(), check=True)
    raw = subprocess.run(['ffmpeg', '-v', 'error', '-i', OUT, '-ac', '2', '-ar', str(SR), '-f', 'f32le', '-'], capture_output=True).stdout
    out = np.frombuffer(raw, np.float32).reshape(-1, 2).astype(np.float64)
    print('cave_bed: %s -- %.1f s, %.1f LUFS, peak %.1f dBFS; %d squeaks cut from the mouse take, 12 laid in' % (
        OUT, len(out) / SR, lufs(out), 20 * np.log10(np.max(np.abs(out))), len(sq)))


if __name__ == '__main__':
    main()
