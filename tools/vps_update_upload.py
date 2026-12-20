"""Upload a published update (release-update/outbox/<ver>) to the VPS that serves update.voxelbit.net (2026-11-01: the
website's FTP couldn't take 11 GB -- 451 I/O errors + ASCII mode; voxelbit.net/update/ now redirects here).

  python tools/vps_update_upload.py 2026.11.01.1422 2026.11.01.1530      (pieces of every version, then the LAST one's manifest)

Restartable: asks the VPS which pieces it already has (name + size), sends the rest in ~400 MB tar batches over ssh into
/srv/update/.incoming, and the VPS checks each piece against the SHA-256 of its stored bytes sent alongside (a piece's NAME
is the hash of its uncompressed bytes) before moving it into chunks/xx/. The
manifest goes up last, only once every piece it names is there -- a launcher never sees a manifest whose pieces are missing.
"""
import hashlib, io, os, subprocess, sys, tarfile, time

HOST = 'root@23.148.201.93'
KEY = os.path.expanduser('~/.ssh/voxelbit_relay')
OUT = 'C:/voxelbit/release-update/outbox'
ROOT = '/srv/update'
BATCH = 400 << 20
SSH = ['ssh', '-i', KEY, '-o', 'BatchMode=yes', '-o', 'ServerAliveInterval=15', '-o', 'ServerAliveCountMax=4', HOST]

# moves verified pieces from .incoming into chunks/xx/, deletes bad ones; prints "ok N bad M". A piece is NAMED by the SHA-256
# of its uncompressed bytes (publish_update.py), so each batch carries SUMS: the SHA-256 of the bytes as stored, per piece
SETTLE = r'''cd %s/.incoming && ok=0 bad=0; touch SUMS; for f in $(find . -type f -name "????????????????????????????????????????????????????????????????"); do
  h=$(basename $f); s=$(sha256sum $f | cut -c1-64); want=$(grep " $h$" SUMS | cut -c1-64)
  if [ -n "$want" ] && [ "$s" = "$want" ]; then mkdir -p ../chunks/${h:0:2}; mv -f $f ../chunks/${h:0:2}/$h; ok=$((ok+1)); else rm -f $f; bad=$((bad+1)); fi
done; rm -f SUMS; find . -mindepth 1 -type d -empty -delete; chown -R voxelbit:voxelbit ../chunks; echo ok $ok bad $bad''' % ROOT


def ssh(cmd, data=None):
    return subprocess.run(SSH + [cmd], input=data, capture_output=True, timeout=None)


def have():
    r = ssh('mkdir -p %s/chunks %s/.incoming; cd %s/chunks && find . -type f -printf "%%f %%s\\n"' % (ROOT, ROOT, ROOT))
    if r.returncode: raise SystemExit('ssh failed: ' + r.stderr.decode(errors='replace'))
    return {ln.split()[0]: int(ln.split()[1]) for ln in r.stdout.decode().splitlines() if ln.strip()}


def pieces(vers):
    out = {}
    for v in vers:
        d = os.path.join(OUT, v, '1-chunks', 'chunks')
        if not os.path.isdir(d):   # (a publish with no new pieces -- only a .bat changed -- has no chunks folder: nothing of its own)
            continue
        for sub in os.listdir(d):
            for h in os.listdir(os.path.join(d, sub)):
                p = os.path.join(d, sub, h)
                out[h] = (p, os.path.getsize(p))
    return out


def send(batch):
    """One tar stream -> the VPS's .incoming; True when ssh came back clean."""
    p = subprocess.Popen(SSH + ['tar -x -C %s/.incoming' % ROOT], stdin=subprocess.PIPE, stdout=subprocess.DEVNULL,
                         stderr=subprocess.PIPE)
    try:
        with tarfile.open(fileobj=p.stdin, mode='w|') as t:
            sums = []
            for h, (path, size) in batch:
                data = open(path, 'rb').read()
                sums.append('%s  %s\n' % (hashlib.sha256(data).hexdigest(), h))
                ti = tarfile.TarInfo(h[:2] + '/' + h)
                ti.size = len(data)
                t.addfile(ti, io.BytesIO(data))
            s = ''.join(sums).encode()
            ti = tarfile.TarInfo('SUMS')
            ti.size = len(s)
            t.addfile(ti, io.BytesIO(s))
        p.stdin.close()
    except (BrokenPipeError, OSError):
        pass
    return p.wait() == 0


def main():
    # --github-only (2026-11-05): players' pieces come from GitHub (website/update/.htaccess), so a big publish can skip
    # the VPS copy -- half the home upload. The VPS then lacks those pieces: no fallback for them until a run without it.
    gh_only = '--github-only' in sys.argv
    vers = [a for a in sys.argv[1:] if not a.startswith('--')]
    if not vers: raise SystemExit(__doc__)
    want = pieces(vers)
    total = sum(s for _, s in want.values())
    for attempt in range(0 if gh_only else 1000):
        got = have()
        todo = sorted((h, ps) for h, ps in want.items() if got.get(h) != ps[1])
        left = sum(ps[1] for _, ps in todo)
        print('[%s] %d/%d pieces on the VPS, %.2f GB of %.2f GB to go' %
              (time.strftime('%H:%M:%S'), len(want) - len(todo), len(want), left / 1e9, total / 1e9), flush=True)
        if not todo: break
        batch, size, t0, sent = [], 0, time.time(), 0
        for h, ps in todo:
            batch.append((h, ps))
            size += ps[1]
            if size >= BATCH or h == todo[-1][0]:
                ok = send(batch)
                r = ssh(SETTLE).stdout.decode().strip()
                sent += size
                print('  batch %d pieces %.0f MB %s -> %s  (%.1f MB/s)' % (len(batch), size / 1e6, 'sent' if ok else 'CUT OFF', r,
                                                                         sent / 1e6 / max(1, time.time() - t0)), flush=True)
                batch, size = [], 0
                if not ok:
                    time.sleep(10)
                    break
    # THE PIECES ON GITHUB TOO (2026-11-05): players download pieces from GitHub Releases (website/update/.htaccess), so
    # the manifest may only go live once GitHub has every piece it names -- tools/gh_update_upload.py (restartable)
    gh = subprocess.run([sys.executable, '-u', os.path.join(os.path.dirname(os.path.abspath(__file__)), 'gh_update_upload.py')])
    if gh.returncode != 0:
        raise SystemExit('GitHub upload incomplete -- manifest NOT sent; run this again')
    # the manifest of the newest version, last
    md = os.path.join(OUT, vers[-1], '2-manifest')
    for f in sorted(os.listdir(md)):
        data = open(os.path.join(md, f), 'rb').read()
        r = ssh('cat > %s/.incoming/%s && mv -f %s/.incoming/%s %s/%s && chown voxelbit:voxelbit %s/%s' %
                (ROOT, f, ROOT, f, ROOT, f, ROOT, f), data)
        print('  manifest file %s (%d bytes): %s' % (f, len(data), 'ok' if r.returncode == 0 else r.stderr.decode()), flush=True)
    print('[%s] done' % time.strftime('%H:%M:%S'), flush=True)


if __name__ == '__main__':
    main()
