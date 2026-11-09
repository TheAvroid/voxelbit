"""vr_loop.py -- a SEAMLESS LOOP of vr.bat's showcase (user 2026-11-07: "record a video of vr.bat. I need you to make it
go a full rotation then I need you to loop repeatedly smoothly").

One hidden launch of the plain build (engine/build, as vr.bat) with V2_VR_LOOP=<loop seconds>: the showcase then runs on a
fixed step, every motion snapped to whole cycles a loop and the camera one full turn a loop (ui/app_room.cpp
publishDeckVr, vrLoopSec), and the recorder takes every rendered frame once -- so the take is smooth at --fps whatever the
GPU's pace, and frame n of it is frame n + loop. The take runs loop + fade seconds; the songbirds are the one thing that
wanders, so the last `fade` seconds are crossfaded into the first (a dissolve only they can show) and the result is
exactly one loop long: played on repeat it never jumps.

    python tools/vr_loop.py [--loop 48] [--fade 2] [--width 1920] [--height 1080] [--dlss quality] [--fps 60]

Writes C:/voxelbit/recordings/<n>_vr_showcase_loop.mp4 (numbered after the folder's highest); the raw take moves to
engine/build/vr-loop-take.mp4.
"""
import argparse, os, re, subprocess, sys, time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXE = os.path.join(ROOT, 'engine', 'build', 'bin', 'Release', 'v1.exe')
REC = os.path.join(ROOT, 'recordings')
FFMPEG = os.path.expandvars(r'%LOCALAPPDATA%\Microsoft\WinGet\Packages\Gyan.FFmpeg_Microsoft.Winget.Source_8wekyb3d8bbwe'
                            r'\ffmpeg-8.1.2-full_build\bin\ffmpeg.exe')


def main():
    ap = argparse.ArgumentParser()
    # (default: TWO of the headset's own turns at its game speed, kVrSpinW 0.3 rad/s = 4 pi / 0.3 -- the camera HOLDS still,
    #  user 2026-11-07 "dont spin the environment"; --orbit circles the camera once a loop as the first take did)
    ap.add_argument('--loop', type=float, default=4.0 * 3.14159265358979 / 0.3)
    ap.add_argument('--orbit', action='store_true', help='the camera circles the headset once a loop')
    ap.add_argument('--fade', type=float, default=2.0)
    # (4K by default since 2026-11-07 -- user: "the vr video seems like its lower quality?": 1080p with DLSS Quality traced
    #  1280x720, and the site's frame is ~3500 px wide on a big screen)
    ap.add_argument('--width', type=int, default=3840)
    ap.add_argument('--height', type=int, default=2160)
    ap.add_argument('--web', action='store_true', help='also write website/bitlense.mp4/.webm/.jpg straight from the raw take')
    ap.add_argument('--web-width', type=int, default=2560)
    ap.add_argument('--dlss', default='quality')
    ap.add_argument('--fps', type=int, default=60)
    ap.add_argument('--warm', type=float, default=15.0, help='wall seconds before the take starts (scene + camera settle)')
    ap.add_argument('--log', default=os.path.join(ROOT, 'engine', 'build', 'vr-loop.log'))
    ap.add_argument('--recut', action='store_true', help='no launch: cut the kept take (engine/build/vr-loop-take.mp4) again')
    ap.add_argument('--out', help='write here instead of the next numbered recordings/ name')
    a = ap.parse_args()
    keep = os.path.join(ROOT, 'engine', 'build', 'vr-loop-take.mp4')
    if not os.path.exists(FFMPEG):
        sys.exit('no ffmpeg at ' + FFMPEG)

    if a.recut:
        take = keep
    else:
        take = record(a)
    cut(a, take, keep)


def record(a):
    env = dict(os.environ, V2_VR_LOOP=str(a.loop), VOXELBIT_DATA=ROOT, VOXELBIT_HOME=ROOT)
    if a.orbit:
        env['V2_VR_LOOP_ORBIT'] = '1'
    args = [EXE, '--background', '--windowed', '--loading-window',
            '--no-clip', '--no-dome', '--deck-vr', '--time', '11', '--fov', '30', '--no-sound', '--exposure', '0.5',
            '--dlss', a.dlss, '--fg', 'off', '--width', str(a.width), '--height', str(a.height),
            '--rec', str(a.loop + a.fade), '--rec-after', str(a.warm), '--rec-fps', str(a.fps)]
    print('vr_loop: launching (hidden) --', ' '.join(args[1:]), flush=True)
    t0 = time.time()
    with open(a.log, 'w', encoding='utf-8', errors='replace') as log:
        p = subprocess.Popen(args, cwd=os.path.dirname(EXE), env=env, stdout=log, stderr=subprocess.STDOUT,
                             creationflags=0x08000000)   # CREATE_NO_WINDOW: no console on the screen
        print('vr_loop: pid', p.pid, flush=True)
        code = p.wait(timeout=1800)
    print('vr_loop: game exited %d after %.0f s' % (code, time.time() - t0), flush=True)
    text = open(a.log, encoding='utf-8', errors='replace').read()
    m = re.findall(r'recording to (.+?\.mp4)', text)
    if not m:
        sys.exit('vr_loop: no take in the log (%s)' % a.log)
    take = m[-1].strip()
    for line in text.splitlines():
        if 'dropped' in line.lower() or 'held' in line.lower():
            print('vr_loop: game says --', line.strip())
    print('vr_loop: take', take, flush=True)
    return take


def cut(a, take, keep):

    # the crossfade: out = take[fade, loop + fade), its last `fade` s dissolving into take[0, fade)
    L, F, fps = a.loop, a.fade, a.fps
    # (frame-exact, three reads of the take -- split + time trims froze the tail on 2026-11-07's first try)
    nL, nF = int(round(L * fps)), int(round(F * fps))
    fc = (f'[0:v]trim=start_frame={nF}:end_frame={nL},setpts=PTS-STARTPTS[main];'
          f'[1:v]trim=start_frame={nL}:end_frame={nL + nF},setpts=PTS-STARTPTS[tail];'
          f'[2:v]trim=start_frame=0:end_frame={nF},setpts=PTS-STARTPTS[head];'
          f"[tail][head]blend=all_expr='A*(1-N/{nF})+B*(N/{nF})':shortest=1[mix];"
          f'[main][mix]concat=n=2:v=1:a=0[out]')
    def enc(out, scale, codec):
        f = fc if not scale else fc.replace('[out]', '[o0]') + f';[o0]scale={scale}:-2:flags=lanczos[out]'
        r = subprocess.run([FFMPEG, '-y', '-v', 'error', '-i', take, '-i', take, '-i', take, '-filter_complex', f,
                            '-map', '[out]', '-an'] + codec + [out], capture_output=True, text=True)
        if r.returncode != 0:
            sys.exit('vr_loop: ffmpeg failed on %s: %s' % (out, r.stderr[-2000:]))
        print('vr_loop: wrote %s (%.1f MB)' % (out, os.path.getsize(out) / 1e6), flush=True)
    nums = [int(x.split('_', 1)[0]) for x in os.listdir(REC) if re.match(r'^\d+_', x)]
    out = a.out or os.path.join(REC, '%d_vr_showcase_loop.mp4' % (max(nums, default=-1) + 1))
    enc(out, 0, ['-c:v', 'libx264', '-preset', 'slow', '-crf', '14', '-pix_fmt', 'yuv420p', '-movflags', '+faststart'])
    # THE WEBSITE'S COPIES, ONE GENERATION FROM THE RAW TAKE (2026-11-07: the first ones were raw -> crf 15 -> crf 23, 0.9 Mbps
    # against the landing footage's 7.8): scaled down with lanczos, bitrates in the landing video's range
    if a.web:
        site = os.path.join(ROOT, 'website')
        enc(os.path.join(site, 'bitlense.mp4'), a.web_width,
            ['-c:v', 'libx264', '-preset', 'slow', '-crf', '17', '-maxrate', '16M', '-bufsize', '32M', '-profile:v', 'high',
             '-level', '5.1', '-pix_fmt', 'yuv420p', '-movflags', '+faststart'])
        enc(os.path.join(site, 'bitlense.webm'), a.web_width,
            ['-c:v', 'libvpx-vp9', '-crf', '24', '-b:v', '14M', '-row-mt', '1', '-pix_fmt', 'yuv420p'])
        enc(os.path.join(site, 'bitlense.jpg'), a.web_width, ['-frames:v', '1', '-q:v', '2'])
    if take != keep:
        os.replace(take, keep)   # (the raw take, kept for a re-cut: --recut)
    print('vr_loop: wrote', out)


if __name__ == '__main__':
    main()
