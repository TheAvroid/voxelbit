"""THE GRAND CANYON'S SOUND -> game/sound/nature/canyon_day.mp3, canyon_wind.mp3, raven_1.mp3, raven_2.mp3 -- the
Soundscape's canyon beds and its ravens (platform/soundscape.h, a .vbplace with 'life songbirds').

    py -3.13 tools/canyon_sound.py

User 2026-10-30: "can you also replace the ambient sound files in the grand canyon and play high quality grand canyon
type ambient sounds instead". Real recordings, from the Sonniss GDC bundles (ftpmirror.your.org, tools/rzip.py), picked
by measurement (scratchpad canyon_ana.py -- loudness a 10 s, hum peaks, bands):
  * THE CANYON BY DAY -- Charlie Atanasyan, "Jordan sound library by Faunethic": "Desert canyon quiet, light birds and
    wind, large reverb" (GDC 2017, 48 kHz, 167 s): a real desert canyon's air, its wind and its few birds ringing off
    the walls. Hum at 76.5 and 139 Hz (+14 dB): high-passed at 160 Hz (24 dB/oct) -- its birds and air are 250 Hz-4 kHz.
  * THE WIND -- Soundrangers, "Wind": wind_desert_01_60_loop (GDC 2018, 96 kHz, 61 s): a steady open desert wind, made
    a loop by its maker. A DC offset (+69 dB at 0 Hz) and a 31 Hz rumble: high-passed at 40 Hz.
  * THE RAVENS -- Discover Oregon, "Ravens and Robins": "Ravens 2015 Medlock Raven Close" (three croaks, 0-8 s) and
    "Ravens 2015 Medlock Ravens 3" (a pair, 0-6 s) (GDC 2018, 44.1 kHz): wild common ravens in Oregon's high desert,
    38 dB over their floor; an 87 Hz hum in the second -> both high-passed at 300 Hz (a raven's croak is 0.5-4 kHz).
  * THE FLIES (user 2026-10-30: "add a single fly to the canyons map that flies around" -> "multple flys of course, but
    one that flys alone") -> fly_buzz_1..4.mp3, the flies' own buzz from where they fly (LifeVoices "fly"): Audionym,
    "The Fly" (GDC 2016, 96 kHz mono, a real house fly close up): take 02 0-4 s (taking off and away), take 12 0.3-2.7 s
    (a short burst), take 31 8.0-11.9 s (a loud close pass) and 2.3-5.2 s (buzzing round). Its floor is clean (-52 to
    -58 dB, two takes edited to silence); high-passed at 120 Hz (the buzz is ~200 Hz and up), faded 30 ms in, 150 ms out.
Rejected: Discover Oregon "Crickets 2015 Kiger Lookout Night Crickets Gusts" (its crickets 25 dB under its gusts' rumble
-- the canyon's night keeps the game's own cricket bed), Olivier Girardot's "Desert Soundscape - Wind" (a designed
loop), SmartSoundFX "Desert Soft Day" (South African birds), Faunethic's "Village ... in a canyon" (voices, horses).
The Sonniss sources live in source/audio/sonniss/ (no redistribution as standalone files -- game/sound/nature/ is
gitignored and ships in the installer only).

Each bed is a SEAMLESS loop the way every bed is -- its last 3 s faded into its first -- at -20 LUFS integrated through
a look-ahead limiter at -1 dBFS, 48 kHz stereo, 192 kb/s mp3. The ravens are one-shots at -20 LUFS, faded 20 ms in and
300 ms out.
"""
import os, subprocess
import numpy as np

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SON = os.path.join(ROOT, 'source', 'audio', 'sonniss')
OUT = os.path.join(ROOT, 'game', 'sound', 'nature')
SR = 48000
XFADE = 3.0


def load(path, chain, t0=None, t1=None):
    cut = (['-ss', str(t0)] if t0 is not None else []) + (['-to', str(t1)] if t1 is not None else [])
    raw = subprocess.run(['ffmpeg', '-v', 'error', *cut, '-i', path, '-af', chain, '-ac', '2', '-ar', str(SR), '-f', 'f32le', '-'],
                         capture_output=True, check=True).stdout
    return np.frombuffer(raw, np.float32).reshape(-1, 2).astype(np.float64)


def lufs(x):
    p = subprocess.run(['ffmpeg', '-hide_banner', '-f', 'f32le', '-ar', str(SR), '-ac', '2', '-i', '-', '-af', 'ebur128', '-f', 'null', '-'],
                       input=x.astype(np.float32).tobytes(), capture_output=True)
    lines = [l for l in p.stderr.decode().splitlines() if l.strip().startswith('I:')]
    return float(lines[-1].split()[1])


def to_lufs(x, target):
    return x * 10 ** ((target - lufs(x)) / 20.0)


def loop(x):
    """x made seamless: its last XFADE seconds faded (equal power) into its first, and that much shorter"""
    m = int(XFADE * SR)
    t = np.linspace(0.0, 1.0, m)[:, None]
    y = x[:len(x) - m].copy()
    y[:m] = x[:m] * np.sin(0.5 * np.pi * t) + x[len(x) - m:] * np.cos(0.5 * np.pi * t)
    return y


def fade(x, a, b):
    x = x.copy()
    ma, mb = int(a * SR), int(b * SR)
    x[:ma] *= np.linspace(0.0, 1.0, ma)[:, None]
    x[-mb:] *= np.linspace(1.0, 0.0, mb)[:, None]
    return x


def write(x, name):
    path = os.path.join(OUT, name + '.mp3')
    subprocess.run(['ffmpeg', '-v', 'error', '-y', '-f', 'f32le', '-ar', str(SR), '-ac', '2', '-i', '-',
                    '-af', 'alimiter=limit=0.89:attack=5:release=50:level=disabled', '-c:a', 'libmp3lame', '-b:a', '192k', path],
                   input=x.astype(np.float32).tobytes(), check=True)
    print('%-12s %6.1f s  %.1f LUFS  -> %s' % (name, len(x) / SR, lufs(x), path))


def main():
    day = load(os.path.join(SON, 'canyon_jordan.wav'), 'highpass=f=160:poles=2,highpass=f=160:poles=2')
    write(loop(to_lufs(day, -20.0)), 'canyon_day')
    wind = load(os.path.join(SON, 'wind_desert_01_60_loop.wav'), 'highpass=f=40:poles=2,highpass=f=40:poles=2')
    write(loop(to_lufs(wind, -20.0)), 'canyon_wind')
    for src, t1, name in (('raven_close.wav', 8.0, 'raven_1'), ('ravens_3.wav', 6.0, 'raven_2')):
        r = load(os.path.join(SON, src), 'highpass=f=300:poles=2,highpass=f=300:poles=2', 0.0, t1)
        write(fade(to_lufs(r, -20.0), 0.02, 0.3), name)
    for src, t0, t1, name in (('fly_02.wav', 0.0, 4.0, 'fly_buzz_1'), ('fly_12.wav', 0.3, 2.7, 'fly_buzz_2'),
                              ('fly_31.wav', 8.0, 11.9, 'fly_buzz_3'), ('fly_31.wav', 2.3, 5.2, 'fly_buzz_4')):
        b = load(os.path.join(SON, src), 'highpass=f=120:poles=2,highpass=f=120:poles=2', t0, t1)
        write(fade(to_lufs(b, -20.0), 0.03, 0.15), name)


if __name__ == '__main__':
    main()
