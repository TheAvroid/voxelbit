"""Decode SWISSIMAGE 10 cm GeoTIFFs into raw RGB tiles at a coarser posting.

    python tools/swissimg.py IMAGE_DIR OUT_DIR [--px 2000]

Each input is a 1 km tile, 10000 x 10000 px, JPEG-in-TIFF (compression 7,
YCbCr, 256 x 256 internal tiles). Nothing here can decode JPEG, so the tiles are
spliced into complete JPEG streams (the shared JPEGTables + each tile's scan)
and handed to ONE ffmpeg per image as an mjpeg stream; the frames come back in
order as raw RGB and are laid into the 10000^2 mosaic. A second ffmpeg then
area-averages it to --px (2000 = 0.5 m, the DTM's posting).

Writes OUT_DIR/E-N.rgb (px*px*3 bytes, north up), named by the kilometre tile.
"""
import os, struct, subprocess, sys, threading


def tiff_tags(path):
    f = open(path, "rb")
    hd = f.read(16)
    bo = "<" if hd[:2] == b"II" else ">"
    if struct.unpack(bo + "H", hd[2:4])[0] != 42:
        raise SystemExit("BigTIFF not handled: " + path)
    off = struct.unpack(bo + "I", hd[4:8])[0]
    f.seek(off)
    n = struct.unpack(bo + "H", f.read(2))[0]
    tags = {}
    sizes = {1: 1, 2: 1, 3: 2, 4: 4, 7: 1, 16: 8}
    for _ in range(n):
        tag, typ, cnt = struct.unpack(bo + "HHI", f.read(8))
        raw = f.read(4)
        size = sizes.get(typ, 1) * cnt
        if size > 4:
            here = f.tell()
            f.seek(struct.unpack(bo + "I", raw)[0])
            raw = f.read(size)
            f.seek(here)
        if typ == 3:
            val = list(struct.unpack(bo + "%dH" % cnt, raw[:2 * cnt]))
        elif typ == 4:
            val = list(struct.unpack(bo + "%dI" % cnt, raw[:4 * cnt]))
        else:
            val = raw[:size]
        tags[tag] = val
    return f, tags


def decode(path, px):
    f, t = tiff_tags(path)
    W, H = t[256][0], t[257][0]
    tw, th = t[322][0], t[323][0]
    assert t[259][0] == 7, "not JPEG-in-TIFF"
    offs, cnts = t[324], t[325]
    tables = bytes(t[347]) if 347 in t else b""
    across, down = (W + tw - 1) // tw, (H + th - 1) // th
    assert len(offs) == across * down, (len(offs), across, down)

    dec = subprocess.Popen(["ffmpeg", "-v", "error", "-f", "mjpeg", "-i", "-",
                            "-f", "rawvideo", "-pix_fmt", "rgb24", "-"],
                           stdin=subprocess.PIPE, stdout=subprocess.PIPE)

    def feed():
        for o, c in zip(offs, cnts):
            f.seek(o)
            scan = f.read(c)
            # tables = SOI ... EOI; scan = SOI ... EOI. One stream: drop the
            # tables' EOI and the scan's SOI.
            dec.stdin.write(tables[:-2] + scan[2:] if tables else scan)
        dec.stdin.close()

    th_feed = threading.Thread(target=feed)
    th_feed.start()
    mosaic = bytearray(W * H * 3)
    fb = tw * th * 3
    for k in range(len(offs)):
        frame = dec.stdout.read(fb)
        if len(frame) != fb:
            raise SystemExit("short frame %d of %s" % (k, path))
        tx, ty = (k % across) * tw, (k // across) * th
        cw = min(tw, W - tx)
        for r in range(min(th, H - ty)):
            d = ((ty + r) * W + tx) * 3
            s = r * tw * 3
            mosaic[d:d + cw * 3] = frame[s:s + cw * 3]
    th_feed.join()
    dec.wait()

    down = subprocess.run(["ffmpeg", "-v", "error", "-f", "rawvideo", "-pix_fmt", "rgb24",
                           "-s", "%dx%d" % (W, H), "-i", "-", "-vf",
                           "scale=%d:%d:flags=area" % (px, px),
                           "-f", "rawvideo", "-pix_fmt", "rgb24", "-"],
                          input=bytes(mosaic), capture_output=True)
    if len(down.stdout) != px * px * 3:
        raise SystemExit("downscale failed: " + down.stderr.decode()[-300:])
    return down.stdout


def main():
    src, out = sys.argv[1], sys.argv[2]
    px = int(sys.argv[sys.argv.index("--px") + 1]) if "--px" in sys.argv else 2000
    os.makedirs(out, exist_ok=True)
    for name in sorted(os.listdir(src)):
        if not name.endswith("_0.1_2056.tif"):
            continue
        tile = name.split("_")[-3]            # swissimage-dop10_2024_2633-1156_0.1_2056.tif
        dst = os.path.join(out, tile + ".rgb")
        if os.path.exists(dst) and os.path.getsize(dst) == px * px * 3:
            continue
        rgb = decode(os.path.join(src, name), px)
        open(dst, "wb").write(rgb)
        print("  %s -> %s" % (tile, dst), flush=True)
    print("done")


if __name__ == "__main__":
    main()
