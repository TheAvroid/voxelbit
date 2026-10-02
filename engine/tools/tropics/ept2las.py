# The USGS Entwine nodes (LAS 1.2, point format 1 + one extra byte "ClassFlags",
# laszip) -> 64 plain LAS files lpc2trees can read: laz2las.exe dies on the
# extra byte (0xC0000374). The records are copied as they are (29 bytes, the
# format-1 layout first), so the header says format 1, record length 29.
import concurrent.futures, glob, os, struct, sys
import numpy as np
import laspy

SRC = "C:/voxelbit/source/kualoa/lpc/laz/"
DST = "C:/voxelbit/source/kualoa/lpc/las/"
G = 64


def group(gi, files):
    out = DST + "ept_%02d.las" % gi
    if os.path.exists(out):
        return gi, 0
    n = 0
    mins = np.array([1e30] * 3); maxs = np.array([-1e30] * 3)
    scales = offsets = None
    body = open(out + ".part", "wb")
    body.write(b"\0" * 227)
    for f in files:
        try:
            with laspy.open(f, laz_backend=laspy.LazBackend.Lazrs) as r:
                h = r.header
                if h.point_format.id != 1:
                    continue
                if scales is None:
                    scales, offsets = h.scales.copy(), h.offsets.copy()
                for pts in r.chunk_iterator(2_000_000):
                    a = pts.array
                    if a.dtype.itemsize != 29:
                        raise SystemExit("record %d bytes in %s" % (a.dtype.itemsize, f))
                    body.write(a.tobytes())
                    n += len(a)
                mins = np.minimum(mins, h.mins); maxs = np.maximum(maxs, h.maxs)
        except Exception as ex:
            print("FAILED", f, ex, flush=True)
    hdr = bytearray(227)
    hdr[0:4] = b"LASF"
    hdr[24], hdr[25] = 1, 2
    hdr[26:58] = b"voxelbit ept2las".ljust(32, b"\0")
    hdr[58:90] = b"voxelbit".ljust(32, b"\0")
    struct.pack_into("<HHHII", hdr, 90, 1, 2026, 227, 227, 0)
    struct.pack_into("<BHI", hdr, 104, 1, 29, n)
    struct.pack_into("<5I", hdr, 111, n, 0, 0, 0, 0)
    struct.pack_into("<3d3d", hdr, 131, *(scales if scales is not None else [0.01] * 3), *(offsets if offsets is not None else [0] * 3))
    struct.pack_into("<6d", hdr, 179, maxs[0], mins[0], maxs[1], mins[1], maxs[2], mins[2])
    body.seek(0)
    body.write(bytes(hdr))
    body.close()
    os.replace(out + ".part", out)
    return gi, n


if __name__ == "__main__":
    os.makedirs(DST, exist_ok=True)
    files = sorted(glob.glob(SRC + "*.laz"))
    groups = [files[i::G] for i in range(G)]
    tot = 0
    with concurrent.futures.ProcessPoolExecutor(16) as ex:
        for gi, n in ex.map(group, range(G), groups):
            tot += n
            print("group %d: %d points (%.1f M so far)" % (gi, n, tot / 1e6), flush=True)
    print("done", tot)
