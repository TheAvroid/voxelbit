"""Merge .vbtrees files (VBTREE1: 8-byte magic, int32 n, n x {float x, z, h, r}).

    python tools/vbtrees_merge.py OUT.vbtrees IN1.vbtrees IN2.vbtrees ...

The joined --tahoe world has two measured blocks: Tahoe's trees (lpc2trees
--join-dx 5000) and the Boundary Waters' (--join-dx 0). The engine loads ONE
file beside the .vbdem, so they are concatenated here. Coordinates are
already in the joined grid; nothing is moved. OUT may be one of the inputs
(all are read before it is written).
"""
import struct, sys


def read(path):
    with open(path, 'rb') as f:
        magic = f.read(8)
        if magic[:7] != b'VBTREE1':
            raise SystemExit('%s: not a VBTREE1 file' % path)
        n, = struct.unpack('<i', f.read(4))
        body = f.read(16 * n)
        if len(body) != 16 * n:
            raise SystemExit('%s: short (%d of %d trees)' % (path, len(body) // 16, n))
        return magic, n, body


def main():
    out, ins = sys.argv[1], sys.argv[2:]
    parts = [read(p) for p in ins]
    for p, (_, n, body) in zip(ins, parts):
        xs = [struct.unpack_from('<f', body, 16 * i)[0] for i in range(0, n, max(1, n // 2000))]
        print('%-50s %8d trees  x %.0f..%.0f' % (p, n, min(xs), max(xs)))
    total = sum(n for _, n, _ in parts)
    with open(out, 'wb') as f:
        f.write(parts[0][0])
        f.write(struct.pack('<i', total))
        for _, _, body in parts:
            f.write(body)
    print('wrote %s: %d trees' % (out, total))


if __name__ == '__main__':
    main()
