"""Cut an animal's best calls out of field recordings (user 2026-11-20: "download all the sounds from sonnis for the
animals and apply it to animals in the game").

For each recording: a 20 ms loudness envelope; events are its loudest peaks standing at least `snr` x the recording's
median (the floor), at least `gap` s apart; each runs back from its peak while it stays over 15% of it (at most 0.8 s)
and on while over 10% (at most `maxlen` s). The cleanest `n` across all the files (peak over the floor) are written
<out>_1..n.mp3 -- high-passed, faded at both ends, levelled to `lufs`.

    py -3 tools/cut_calls.py OUT_PREFIX N MAXLEN LUFS FILE [FILE ...] [--snr 8] [--gap 1.5] [--hp 80] [--min 0]
"""
import subprocess
import sys

import numpy as np

SR = 48000
HOP = 960   # 20 ms


def arg(name, default):
    return float(sys.argv[sys.argv.index(name) + 1]) if name in sys.argv else default


def load(path):
    r = subprocess.run(['ffmpeg', '-v', 'error', '-i', path, '-ac', '1', '-ar', str(SR), '-f', 'f32le', '-'],
                       capture_output=True)
    return np.frombuffer(r.stdout, np.float32)


def events(path, maxlen, snr, gap):
    x = load(path)
    n = len(x) // HOP
    env = np.sqrt((x[:n * HOP].reshape(n, HOP) ** 2).mean(1) + 1e-12)
    floor = np.percentile(env, 20) + 1e-9
    taken, out = np.zeros(n, bool), []
    for i in np.argsort(env)[::-1]:
        if env[i] < floor * snr or len(out) >= 12:
            break
        if taken[max(0, i - int(gap * 50)):i + int(gap * 50)].any():
            continue
        pk = env[i]
        a = i
        while a > 0 and env[a - 1] > pk * 0.15 and i - a < 40:
            a -= 1
        b = i
        while b < n - 1 and env[b + 1] > pk * 0.10 and (b - a) < maxlen * 50:
            b += 1
        taken[a:b + 1] = True
        out.append((float(pk / floor), path, max(0.0, a * HOP / SR - 0.05), (b - a + 1) * HOP / SR + 0.15))
    return out


def main():
    a = [s for s in sys.argv[1:]]
    flags = {'--snr', '--gap', '--hp', '--min'}
    pos = []
    k = 0
    while k < len(a):
        if a[k] in flags:
            k += 2
            continue
        pos.append(a[k])
        k += 1
    prefix, n, maxlen, lufs, files = pos[0], int(pos[1]), float(pos[2]), float(pos[3]), pos[4:]
    snr, gap, hp = arg('--snr', 8.0), arg('--gap', 1.5), arg('--hp', 80.0)
    mindur = arg('--min', 0.0)   # (a chattering call -- the eagle's, a robin's phrase -- kept whole: at least this long)
    evs = []
    for f in files:
        evs += events(f, maxlen, snr, gap)
    evs.sort(reverse=True)
    if not evs:
        sys.exit('cut_calls: no event over the floor in %s' % files)
    for j, (q, f, t0, dur) in enumerate(evs[:n], start=1):
        dur = max(dur, mindur)
        out = '%s_%d.mp3' % (prefix, j)
        fo = max(0.05, min(0.25, dur * 0.25))
        subprocess.run(['ffmpeg', '-v', 'error', '-y', '-ss', '%.3f' % t0, '-t', '%.3f' % dur, '-i', f, '-af',
                        'highpass=f=%d,afade=t=in:d=0.02,afade=t=out:st=%.3f:d=%.3f,loudnorm=I=%g:TP=-1.5:LRA=9,aresample=48000'
                        % (hp, max(0.0, dur - fo), fo, lufs), '-ac', '2', '-b:a', '192k', out], check=True)
        print('%s  %.1fx the floor  %.2f s  <- %s @ %.2f s' % (out.split('/')[-1], q, dur, f.split('/')[-1][:60], t0))


if __name__ == '__main__':
    main()
