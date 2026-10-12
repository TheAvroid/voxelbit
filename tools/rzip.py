# rzip.py -- list / extract members of a REMOTE zip by HTTP Range, without downloading it.
#   python rzip.py list <url> [filter]          -> "size<TAB>name" lines
#   python rzip.py get  <url> <member> <outfile>
import struct, sys, urllib.request, zlib

def rng(url, a, b):
    req = urllib.request.Request(url, headers={'Range': 'bytes=%d-%d' % (a, b)})
    with urllib.request.urlopen(req, timeout=120) as r:
        return r.read()

def size_of(url):
    req = urllib.request.Request(url, method='HEAD')
    with urllib.request.urlopen(req, timeout=60) as r:
        return int(r.headers['Content-Length'])

def central(url):
    n = size_of(url)
    tail = rng(url, max(0, n - 131072), n - 1)
    base = max(0, n - 131072)
    e = tail.rfind(b'PK\x05\x06')
    cd_size, cd_off = struct.unpack_from('<II', tail, e + 12)
    count = struct.unpack_from('<H', tail, e + 10)[0]
    z = tail.rfind(b'PK\x06\x06')   # ZIP64 end record
    if z >= 0:
        count, cd_size, cd_off = struct.unpack_from('<QQQ', tail, z + 32)
    cd = rng(url, cd_off, cd_off + cd_size - 1)
    out, p = [], 0
    while p + 46 <= len(cd) and cd[p:p + 4] == b'PK\x01\x02':
        meth, = struct.unpack_from('<H', cd, p + 10)
        csize, usize = struct.unpack_from('<II', cd, p + 20)
        nl, xl, cl = struct.unpack_from('<HHH', cd, p + 28)
        lho, = struct.unpack_from('<I', cd, p + 42)
        name = cd[p + 46:p + 46 + nl].decode('utf-8', 'replace')
        x = cd[p + 46 + nl:p + 46 + nl + xl]
        q = 0
        while q + 4 <= len(x):
            hid, hl = struct.unpack_from('<HH', x, q)
            if hid == 1:
                vals, r = [], q + 4
                for want in (usize == 0xFFFFFFFF, csize == 0xFFFFFFFF, lho == 0xFFFFFFFF):
                    if want:
                        vals.append(struct.unpack_from('<Q', x, r)[0]); r += 8
                    else:
                        vals.append(None)
                if vals[0] is not None: usize = vals[0]
                if vals[1] is not None: csize = vals[1]
                if vals[2] is not None: lho = vals[2]
            q += 4 + hl
        out.append((name, meth, csize, usize, lho))
        p += 46 + nl + xl + cl
    return out

def get(url, member, outfile):
    for name, meth, csize, usize, lho in central(url):
        if name == member or (member.startswith("~") and member[1:] in name):
            h = rng(url, lho, lho + 29)
            nl, xl = struct.unpack_from('<HH', h, 26)
            data = rng(url, lho + 30 + nl + xl, lho + 30 + nl + xl + csize - 1)
            if meth == 8: data = zlib.decompress(data, -15)
            open(outfile, 'wb').write(data)
            print('wrote', outfile, len(data))
            return
    print('no such member'); sys.exit(2)

if __name__ == '__main__':
    if sys.argv[1] == 'list':
        f = sys.argv[3].lower() if len(sys.argv) > 3 else ''
        for name, meth, csize, usize, lho in central(sys.argv[2]):
            if f in name.lower(): print('%d\t%s' % (usize, name))
    else:
        get(sys.argv[2], sys.argv[3], sys.argv[4])
