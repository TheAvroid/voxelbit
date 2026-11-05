"""THE MAP SERVER (user 2026-10-28: "make sure this is being streamed"): a published map's files over HTTP, byte ranges
and all -- what the game's --map-url reads (engine world/mapstream.h). The local stand-in for voxelbit.net / a CDN.

    python tools/mapserve.py publish island20 --from C:/voxelbit/source/places/tahoe100/bake/island20b
        maps/island20/: the map's files (hard links to the bake's, renamed island20.*), its .vbplace, manifest.txt
    python tools/mapserve.py serve [--port 8765] [--latency 0]
        serves C:/voxelbit/maps at http://127.0.0.1:8765/maps/<name>/ (--latency ms: each request held that long --
        a far server's wait, to judge the streaming by)

manifest.txt: a line a file -- name, bytes, its content hash (sha1 of the whole file): the game fetches a file again
only when its hash changes, so an update re-downloads what changed and nothing else.
"""
import hashlib, http.server, os, socketserver, struct, sys, time

# VOXELBIT_MAPS: the maps folder elsewhere (Linux / a vast.ai box -- tools/vast/; 2026-11-04)
ROOT = os.environ.get('VOXELBIT_MAPS') or 'C:/voxelbit/maps'
SHIPS = ('.vbtile', '.vbtrees', '.vbshrubs', '.vbboulders', '.vbbshapes', '.vboutcrops', '.vbevt', '.vbcavesites', '.vbbed', '.vbbed.coarse', '.vbmoss',
         '.vbplace')   # (the bake's own place file -- tahoe_finish's; the default below only when it has none)
arg = lambda k, d=None: sys.argv[sys.argv.index(k) + 1] if k in sys.argv else d


def sha1(p):
    h = hashlib.sha1()
    with open(p, 'rb') as f:
        for b in iter(lambda: f.read(1 << 22), b''):
            h.update(b)
    return h.hexdigest()


SECTIONED = ('.vbtrees', '.vbshrubs')
SECT_M, REGION_M = 5000, 256


def sections(src, dst):
    """THE TREES (AND SHRUBS) BY 5 km SQUARE (user 2026-10-28: "trees, shrubs and rocks streamed per square"): the block's
    VBTREE1 records (x, z in the block's metres, height, radius) cut into dst.sec/<i>_<j>.vbtrees, a square each, and
    dst.idx -- the squares, their counts, and the densest 256 m region of all (the game sizes its slots by it before
    most squares are in). The whole file is not published: the game fetches the squares round you, then the rest."""
    import numpy as np
    b = open(src, 'rb').read()
    n = struct.unpack('<i', b[8:12])[0]
    a = np.frombuffer(b[12:12 + 16 * n], np.float32).reshape(n, 4)
    si = np.floor(a[:, 0] / SECT_M).astype(np.int64)
    sj = np.floor(a[:, 1] / SECT_M).astype(np.int64)
    ri = np.floor(a[:, 0] / REGION_M).astype(np.int64)
    rj = np.floor(a[:, 1] / REGION_M).astype(np.int64)
    _, rc = np.unique(ri * 100000 + rj, return_counts=True)
    densest = int(rc.max()) if len(rc) else 0
    sd = dst + '.sec'
    os.makedirs(sd, exist_ok=True)
    for f in os.listdir(sd):
        os.remove(os.path.join(sd, f))
    keys = si * 100000 + sj
    order = np.argsort(keys, kind='stable')
    ks, starts = np.unique(keys[order], return_index=True)
    rows = []
    for k, s0, s1 in zip(ks, starts, list(starts[1:]) + [len(order)]):
        part = a[order[s0:s1]]
        i, j = int(k // 100000), int(k % 100000)
        with open(os.path.join(sd, '%d_%d.vbtrees' % (i, j)), 'wb') as f:
            f.write(b'VBTREE1\0' + struct.pack('<i', len(part)) + part.tobytes())
        rows.append('%d %d %d\n' % (i, j, len(part)))
    with open(dst + '.idx', 'w') as f:
        f.write('VBSECT1\nsection %d\ndensest %d\n' % (SECT_M, densest))
        f.writelines(rows)
    print('  %s: %d records in %d squares of %d m (densest region %d)' % (os.path.basename(dst), n, len(rows), SECT_M, densest),
          flush=True)


def publish(name, src):
    d = os.path.join(ROOT, name)
    os.makedirs(d, exist_ok=True)
    for ext in SHIPS:
        s, t = src + ext, os.path.join(d, name + ext)
        if not os.path.exists(s):
            continue
        if os.path.exists(t):
            os.remove(t)
        if ext in SECTIONED:
            sections(s, t)
            continue
        try:
            os.link(s, t)
        except OSError:   # (another drive -- the Linux disk from the Windows one, 2026-11-04: a copy instead)
            import shutil
            shutil.copy2(s, t)
    place = os.path.join(d, name + '.vbplace')
    if not os.path.exists(place):
        with open(place, 'w') as f:
            f.write('# the island (tools/island.py): the west shore\'s pine forest in a sea\n'
                    'name      %s\nsnowline  2706\ndesert    0\nlake      0\nhome      0 0 0\nsea       %s\n' % (name, arg('--sea', '1380')))
    lines = []
    for fn in sorted(os.listdir(d)):
        p = os.path.join(d, fn)
        if fn.endswith('.sec') and os.path.isdir(p):   # (the squares: fetched on demand, listed for their hashes)
            for sf in sorted(os.listdir(p)):
                sp = os.path.join(p, sf)
                lines.append('%s/%s %d %s\n' % (fn, sf, os.path.getsize(sp), sha1(sp)))
            continue
        if fn == 'manifest.txt' or not os.path.isfile(p):
            continue
        lines.append('%s %d %s\n' % (fn, os.path.getsize(p), sha1(p)))
        print('  %-28s %12d' % (fn, os.path.getsize(p)), flush=True)
    with open(os.path.join(d, 'manifest.txt'), 'w') as f:
        f.writelines(lines)
    print('published %s: %d files -> %s' % (name, len(lines), d))


class Handler(http.server.SimpleHTTPRequestHandler):
    latency = 0.0

    def translate_path(self, path):   # /maps/<name>/<file> -> ROOT/<name>/<file>
        p = path.split('?', 1)[0]
        if p.startswith('/maps/'):
            p = p[len('/maps/'):]
        return os.path.join(ROOT, *[s for s in p.split('/') if s and s != '..'])

    def log_message(self, *a):
        pass

    def do_GET(self):
        if self.latency:
            time.sleep(self.latency)
        p = self.translate_path(self.path)
        if not os.path.isfile(p):
            self.send_error(404)
            return
        size = os.path.getsize(p)
        rng = self.headers.get('Range')
        a, b = 0, size - 1
        if rng and rng.startswith('bytes='):
            s, e = rng[6:].split('-', 1)
            a = int(s) if s else 0
            b = min(size - 1, int(e)) if e else size - 1
            self.send_response(206)
            self.send_header('Content-Range', 'bytes %d-%d/%d' % (a, b, size))
        else:
            self.send_response(200)
        self.send_header('Content-Length', str(b - a + 1))
        self.send_header('Accept-Ranges', 'bytes')
        self.end_headers()
        with open(p, 'rb') as f:
            f.seek(a)
            left = b - a + 1
            while left > 0:
                chunk = f.read(min(left, 1 << 20))
                if not chunk:
                    break
                self.wfile.write(chunk)
                left -= len(chunk)


class Server(socketserver.ThreadingMixIn, http.server.HTTPServer):
    daemon_threads = True
    allow_reuse_address = True


if __name__ == '__main__':
    cmd = sys.argv[1] if len(sys.argv) > 1 else 'serve'
    if cmd == 'publish':
        publish(sys.argv[2], arg('--from'))
    else:
        Handler.latency = float(arg('--latency', '0')) / 1000.0
        port = int(arg('--port', '8765'))
        print('serving %s at http://127.0.0.1:%d/maps/ (latency %.0f ms)' % (ROOT, port, Handler.latency * 1000), flush=True)
        Server(('127.0.0.1', port), Handler).serve_forever()
