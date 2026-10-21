"""Render docs/end-alpha.mov -- the release card with a TRANSPARENT background, for laying over footage.

The same card as tools/endcard.py (its page, its 60 Hz clock and its frame stepping are reused as they are),
with three differences:

  * the wordmark's CSS and the version drum come out of GIT: src/core/boot.js and src/ui/style-base.css left
    the tree with the old web game (deleted in e4c46a50), so they are read from the commit before that one,
    and the drum's VER_TO is set to --ver (user 2026-10-21: "can you also edit end-alpha to have v1.7 instead
    of v1.6");
  * the page and the screenshots are transparent, and the card fades in over its first FADE_S (measured off
    the v1.6 end-alpha.mov: alpha 0 -> full, linear, ~0.75 s; no fade out);
  * it is written as ProRes 4444 with alpha, 3840 x 2160 at 24 fps, 8 s -- as the v1.6 file was.

  py -3 tools/endcard_alpha.py              # v1.7 -> docs/end-alpha.mov (the old one kept as end-alpha-v<old>.mov)
  py -3 tools/endcard_alpha.py --ver 1.8
"""
import io, os, re, shutil, subprocess, sys, tempfile, time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import cdp

GIT_REV = 'e4c46a50^'   # the last tree with the old web game's boot.js and style-base.css
FADE_S = 0.75
VER = sys.argv[sys.argv.index('--ver') + 1] if '--ver' in sys.argv else '1.7'

# tools/endcard.py, less its last line (main()), as a namespace to borrow from
ns = {'__file__': os.path.join(HERE, 'endcard.py'), '__name__': 'endcard'}
src = io.open(os.path.join(HERE, 'endcard.py'), encoding='utf-8').read()
src = src[:src.rstrip().rfind('main()')]
exec(compile(src, 'endcard.py', 'exec'), ns)
W, H, FPS, FRAMES, PORT = ns['W'], ns['H'], ns['FPS'], ns['FRAMES'], ns['PORT']


def git_file(path):
    return subprocess.run(['git', 'show', '%s:%s' % (GIT_REV, path)], cwd=ROOT, check=True,
                          stdout=subprocess.PIPE).stdout.decode('utf-8')


def build_page():
    boot = git_file('src/core/boot.js')
    boot = re.sub(r'const VER_TO = [\d.]+;', 'const VER_TO = %s;' % VER, boot, count=1)
    i = boot.index('  const verRoll = (cell, ch) => {')
    ver_roll = boot[i:boot.index('  };   // the version tag counts', i) + 4]
    j = boot.index('  const verSet = (vs) => {')
    ver_set = boot[j:boot.index('  };', boot.index('verRoll(verCells[0], vs[0])', j)) + 4]
    load_ms = re.search(r'LOAD_VER_MS = (\d+)', boot).group(1)
    css = git_file('src/ui/style-base.css').split('\n')
    rules = '\n'.join(ln for ln in css if re.search(r'#lock h1|#loadTitle', ln))
    if 'text-shadow: 0px -4px 0' not in rules:
        raise SystemExit('the gold bevel rule did not come across -- check the style-base selectors')
    page = (ns['PAGE'].replace('background: #000', 'background: transparent')
            .replace('__RULES__', rules).replace('__VERROLL__', ver_roll)
            .replace('__VERSET__', ver_set).replace('__VER_TO__', VER)
            .replace('__LOAD_MS__', load_ms).replace('__ZOOM_TO__', str(ns['ZOOM_TO']))
            .replace('__DUR__', '%.4f' % ((FRAMES - 1) * 1000.0 / FPS)))
    io.open(os.path.join(ROOT, 'game/_endcard.html'), 'w', encoding='utf-8').write(page)


def main():
    build_page()
    srv = subprocess.Popen([sys.executable, '-m', 'http.server', str(PORT), '--bind', '127.0.0.1',
                            '--directory', os.path.join(ROOT, 'game')],
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(1.5)
    out = tempfile.mkdtemp(prefix='endcard-alpha-')
    # HEADLESS (cdp.launch opens a real window off-screen -- it can still take the focus): its arguments, plus --headless
    url = 'http://127.0.0.1:%d/_endcard.html?nocache=%d' % (PORT, int(time.time()))
    os.makedirs(cdp.PROF, exist_ok=True)
    proc = subprocess.Popen([cdp.CHROME, '--headless=new', '--remote-debugging-port=%d' % cdp.PORT, '--user-data-dir=' + cdp.PROF,
                             '--mute-audio', '--no-first-run', '--no-default-browser-check', '--hide-scrollbars',
                             '--window-size=%d,%d' % (W, H), '--disable-background-timer-throttling', '--no-sandbox', url],
                            creationflags=subprocess.CREATE_NEW_PROCESS_GROUP)
    cdp.k32.AssignProcessToJobObject(cdp.JOB, int(cdp.ctypes.windll.kernel32.OpenProcess(0x1F0FFF, False, proc.pid)))
    time.sleep(3.0)
    frame, ink = ns['frame'], ns['ink']
    try:
        ws = cdp.WS(cdp.wait_target()); ws.s.settimeout(180)
        ws.call('Page.enable'); ws.call('Runtime.enable')
        ws.call('Emulation.setDeviceMetricsOverride', {'width': W, 'height': H, 'deviceScaleFactor': 1, 'mobile': False})
        ws.call('Emulation.setDefaultBackgroundColorOverride', {'color': {'r': 0, 'g': 0, 'b': 0, 'a': 0}})
        if cdp.ev(ws, 'window.__ready()') != 1:
            raise SystemExit('page never became ready')
        # PASS 1: endcard.py's -- measure the wordmark at 60px, solve the scale and the offset
        cdp.ev(ws, '__setK(1)')
        b = ink(frame(ws, 0))
        if not b: raise SystemExit('no ink at scale 1 -- did the font load?')
        s0 = ns['INK_W0'] / (b[1] - b[0])
        cx, cy = (b[0] + b[1]) / 2.0, (b[2] + b[3]) / 2.0
        cdp.ev(ws, '__origin(%f,%f)' % (cx, cy))
        cdp.ev(ws, '__setD(%f,%f)' % (ns['TARGET_CX'] - cx, ns['TARGET_CY'] - cy))
        cdp.ev(ws, '__setK(%f)' % s0)
        # PASS 2: the animation, faded in over FADE_S
        cdp.ev(ws, '__go(%f)' % s0)
        for i in range(FRAMES):
            t = i / float(FPS)
            cdp.ev(ws, "document.getElementById('zoom').style.opacity = '%.4f'" % min(1.0, t / FADE_S))
            png = frame(ws, i * 1000.0 / FPS)
            io.open(os.path.join(out, 'f%04d.png' % i), 'wb').write(png)
            if i % 48 == 0: print('  frame %d/%d' % (i, FRAMES))
    finally:
        for k in (proc, srv):
            try: k.kill()
            except Exception: pass
        try: os.remove(os.path.join(ROOT, 'game/_endcard.html'))
        except OSError: pass

    dst = os.path.join(ROOT, 'docs/end-alpha.mov')
    tmp = dst + '.new.mov'
    subprocess.run(['ffmpeg', '-y', '-v', 'error', '-framerate', str(FPS), '-i', os.path.join(out, 'f%04d.png'),
                    '-c:v', 'prores_ks', '-profile:v', '4444', '-pix_fmt', 'yuva444p10le', '-alpha_bits', '16',
                    '-vendor', 'apl0', tmp], check=True)
    shutil.rmtree(out, ignore_errors=True)
    print('wrote %s  %d bytes  (counts up to v%s)' % (tmp, os.path.getsize(tmp), VER))


main()
