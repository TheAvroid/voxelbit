"""vbtrees_join.py -- join lidar crown files (.vbtrees) to match a vbjoin.

When tools/vbjoin.exe grows the world with a block on the WEST, every existing
crown moves east by that block's width (a .vbtrees x is metres east of the
grid's north-west corner). This shifts one file and appends others:

    python tools/vbtrees_join.py OUT.vbtrees --shift forest.vbtrees 5000 --add desert.vbtrees 0

Each input is `path dx`: its crowns are appended with x += dx (z unchanged --
the joined blocks share the north edge). Format: b"VBTREE1\\0", int32 n, then
n x {float x, z, h, r}.
"""
import struct
import sys


def read(path):
    with open(path, "rb") as f:
        magic = f.read(8)
        if magic[:7] != b"VBTREE1":
            raise SystemExit("%s: not a VBTREE1 file" % path)
        (n,) = struct.unpack("<i", f.read(4))
        data = f.read(16 * n)
        if len(data) != 16 * n:
            raise SystemExit("%s: truncated (%d of %d crowns)" % (path, len(data) // 16, n))
        return [struct.unpack_from("<4f", data, 16 * i) for i in range(n)]


def main():
    a = sys.argv[1:]
    if len(a) < 4:
        raise SystemExit(__doc__)
    out, rest = a[0], a[1:]
    trees = []
    i = 0
    while i < len(rest):
        if rest[i] not in ("--shift", "--add") or i + 2 >= len(rest):
            raise SystemExit(__doc__)
        path, dx = rest[i + 1], float(rest[i + 2])
        got = read(path)
        trees += [(x + dx, z, h, r) for (x, z, h, r) in got]
        print("  %-60s %8d crowns  x %+.0f" % (path, len(got), dx))
        i += 3
    with open(out, "wb") as f:
        f.write(b"VBTREE1\0")
        f.write(struct.pack("<i", len(trees)))
        for t in trees:
            f.write(struct.pack("<4f", *t))
    print("%s: %d crowns" % (out, len(trees)))


if __name__ == "__main__":
    main()
