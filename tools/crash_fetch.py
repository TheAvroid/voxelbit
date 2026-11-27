"""Copy the players' crash reports home from the VPS (user 2026-11-25: "send players crash reports to me ... through my
vps"). The game posts them (engine/src/platform/crashsend.cpp) to update.voxelbit.net/crash; cloud/crash/crashd.py keeps
each in /srv/crashes. This copies every report not already here into C:/voxelbit/crashes and lists the new ones.

    python tools/crash_fetch.py          fetch the new ones, print their first lines
    python tools/crash_fetch.py --list   only say what is on the server

Nothing is deleted on the server (it stops taking reports at 200 MB -- see crashd.py).
"""
import os
import subprocess
import sys

HOST = 'root@23.148.201.93'
KEY = os.path.expanduser('~/.ssh/voxelbit_relay')
SRC = '/srv/crashes'
DST = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), 'crashes')
SSH = ['ssh', '-i', KEY, '-o', 'BatchMode=yes', HOST]


def main():
    r = subprocess.run(SSH + ['ls -1 %s' % SRC], capture_output=True, text=True)
    if r.returncode:
        sys.exit('ssh failed: ' + r.stderr.strip())
    remote = sorted(n for n in r.stdout.split() if n.endswith('.txt'))
    os.makedirs(DST, exist_ok=True)
    new = [n for n in remote if not os.path.exists(os.path.join(DST, n))]
    print('%d report(s) on the server, %d new' % (len(remote), len(new)))
    if '--list' in sys.argv or not new:
        return
    for n in new:
        r = subprocess.run(SSH + ['cat %s/%s' % (SRC, n)], capture_output=True)
        if r.returncode:
            print('  %s: could not read it' % n)
            continue
        with open(os.path.join(DST, n), 'wb') as f:
            f.write(r.stdout)
        text = r.stdout.decode('utf-8', 'replace')
        what = next((ln.strip() for ln in text.splitlines() if ln.strip().startswith(('code', '=== v2'))), '')
        print('  %s  %s' % (n, what))
    print('in %s' % DST)


if __name__ == '__main__':
    main()
