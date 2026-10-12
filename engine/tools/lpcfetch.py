"""Fetch USGS 3DEP lidar point-cloud (LPC) tiles for a box, ONE project only.

    python tools/lpcfetch.py OUTDIR WEST SOUTH EAST NORTH PROJECT [--list] [--jobs N] [--split K]

  python tools/lpcfetch.py C:/voxelbit/source/tahoe/lpc -120.1628 38.9201 -120.0912 38.9759 CA_SierraNevada_B22

Queries The National Map's product API (dataset "Lidar Point Cloud (LPC)"), keeps
the tiles whose download URL names PROJECT and whose bounding box meets the box,
and downloads the .laz files into OUTDIR/laz/. ONE PROJECT, never a mix: two
campaigns flown years apart differ in density, date and classification, and a
canopy model stitched from both has seams (trees grow; fires and logging happen).
Pick the project that made the 1 m DEM under the world, so ground and trees agree.

rockyweb.usgs.gov THROTTLES EACH CONNECTION to ~155 KB/s (2026-09-27: 6.85 GB would
have taken 12 hours on one), and the throttle is per connection, not per client:
six at once each got the same 154 KB/s. So --jobs (default 24) downloads that many
tiles in parallel. The LAZ are not on the prd-tnm S3 bucket for every project
(CA_SierraNevada_B22 has only its .vpc and browse images there).

Resume-safe: a file already present at the size TNM reports is skipped; a .part
is continued with an HTTP Range request. --list only prints what it would fetch.
Writes OUTDIR/tnm_lpc.json (the raw API answer) and OUTDIR/fetched.txt.
"""
import concurrent.futures, json, os, sys, urllib.parse, urllib.request

TNM = ("https://tnmaccess.nationalmap.gov/api/v1/products?datasets="
       + urllib.parse.quote("Lidar Point Cloud (LPC)") + "&bbox={bbox}&outputFormat=JSON&max=500&offset={off}")


def get(url, headers=None):
    return urllib.request.urlopen(urllib.request.Request(url, headers=headers or {}), timeout=300)


def fetch(url, dst, want):
    if os.path.exists(dst) and (not want or os.path.getsize(dst) == want):
        return False
    tmp = dst + ".part"
    have = os.path.getsize(tmp) if os.path.exists(tmp) else 0
    hdr = {"Range": "bytes=%d-" % have} if have else {}
    with get(url, hdr) as r:
        mode = "ab" if have and r.status == 206 else "wb"
        with open(tmp, mode) as f:
            while True:
                b = r.read(1 << 20)
                if not b:
                    break
                f.write(b)
    if want and os.path.getsize(tmp) != want:
        raise IOError("%s: %d bytes, TNM says %d" % (dst, os.path.getsize(tmp), want))
    os.replace(tmp, dst)
    return True


def true_length(url, want):
    """TNM'S sizeInBytes GOES STALE (Cochise 2026-10-01: 7 tiles; Olympic
    Peninsula the same day: every tile) -- the server's file is shorter, the
    last segments ask past its end and get HTTP 416 forever. Ask the server."""
    try:
        with urllib.request.urlopen(urllib.request.Request(url, method="HEAD"), timeout=120) as r:
            n = int(r.headers.get("Content-Length") or 0)
    except Exception:
        return want
    if n and want and n != want:
        print("  %s: TNM says %d bytes, the server %d -- using the server's" % (os.path.basename(url), want, n), flush=True)
    return n or want


def fetch_split(url, dst, want, k):
    """--split K (2026-09-28, the swamp's 17 GB): the throttle is per
    CONNECTION, so one tile is fetched as K byte ranges at once -- 20 jobs x
    ~145 KB/s was 2.5 MB/s, an hour and a half for Catahoula. The .part so far
    is kept as the head; the rest is cut into K segments, each its own
    resumable file (dst.segI), joined when all are whole. The cut is recorded
    in dst.segs so a resume cuts the same way."""
    if os.path.exists(dst) and os.path.getsize(dst) == want:
        return False
    want = true_length(url, want)
    if os.path.exists(dst) and os.path.getsize(dst) == want:
        return False
    tmp, plan = dst + ".part", dst + ".segs"
    if os.path.exists(plan):
        pl = json.load(open(plan))
        if len(pl) < 3 or pl[2] != want:   # a plan cut for a stale length: start the cut again
            for i in range(pl[1]):
                if os.path.exists("%s.seg%d" % (dst, i)):
                    os.remove("%s.seg%d" % (dst, i))
            os.remove(plan)
    if os.path.exists(plan):
        have, k, _ = json.load(open(plan))
    else:
        have = os.path.getsize(tmp) if os.path.exists(tmp) else 0
        json.dump([have, k, want], open(plan, "w"))
    cuts = [have + (want - have) * i // k for i in range(k + 1)]

    def seg(i):
        p = "%s.seg%d" % (dst, i)
        a, b = cuts[i], cuts[i + 1]
        for attempt in range(8):
            got = os.path.getsize(p) if os.path.exists(p) else 0
            if a + got >= b:
                return
            try:
                with get(url, {"Range": "bytes=%d-%d" % (a + got, b - 1)}) as r:
                    if r.status != 206:
                        raise IOError("no range support (%d)" % r.status)
                    with open(p, "ab") as f:
                        while True:
                            blk = r.read(1 << 20)
                            if not blk:
                                break
                            f.write(blk)
            except Exception as ex:
                print("  %s seg %d: %s (attempt %d)" % (os.path.basename(dst), i, ex, attempt + 1), flush=True)
        raise IOError("%s seg %d incomplete" % (dst, i))

    with concurrent.futures.ThreadPoolExecutor(k) as pool:
        list(pool.map(seg, range(k)))
    with open(tmp, "ab" if have else "wb") as f:
        f.truncate(have)
        for i in range(k):
            with open("%s.seg%d" % (dst, i), "rb") as g:
                while True:
                    blk = g.read(1 << 24)
                    if not blk:
                        break
                    f.write(blk)
    if os.path.getsize(tmp) != want:
        raise IOError("%s: %d bytes, the server says %d" % (dst, os.path.getsize(tmp), want))
    os.replace(tmp, dst)
    for i in range(k):
        os.remove("%s.seg%d" % (dst, i))
    os.remove(plan)
    return True


def main():
    out = sys.argv[1]
    w, s, e, n = map(float, sys.argv[2:6])
    project = sys.argv[6]
    os.makedirs(os.path.join(out, "laz"), exist_ok=True)
    bbox = "%f,%f,%f,%f" % (w, s, e, n)
    items = []
    while True:
        j = json.load(get(TNM.replace("{bbox}", bbox).replace("{off}", str(len(items)))))
        items += j["items"]
        if not j["items"] or len(items) >= j.get("total", 0):
            break
    json.dump(items, open(os.path.join(out, "tnm_lpc.json"), "w"), indent=1)
    keep = []
    seen = {}
    for it in items:
        url = it["downloadURL"]
        if "/" + project + "/" not in url and "_" + project + "_" not in url:
            continue
        # THE LIST REPEATS ITEMS (CT_Statewide_B2_2016, 2026-09-27: 161 items,
        # 116 distinct), and two workers on one file append to one .part -- the
        # tiles came out corrupt, 1.5x their size. One worker per URL.
        # ...by FILE NAME, not URL: the same tile is also listed under two URLs
        # (two paths, one basename), and both land on one .part all the same.
        # (and one of the two sizes is often a byte short: keep the larger)
        name = os.path.basename(url)
        if name in seen:
            prev = seen[name]
            if int(it.get("sizeInBytes") or 0) > int(prev.get("sizeInBytes") or 0):
                prev["sizeInBytes"] = it.get("sizeInBytes")
            continue
        b = it["boundingBox"]
        if b["maxX"] < w or b["minX"] > e or b["maxY"] < s or b["minY"] > n:
            continue
        keep.append(it)
        seen[os.path.basename(url)] = it
    # --keep FILE: only the tile names listed there, one a line (Lake Tahoe, 2026-10-10:
    # the tiles wholly over the lake carry nothing the trees or the ground want -- see
    # tools/lake_tiles.py, which writes the list from the block's cover)
    if "--keep" in sys.argv:
        allowed = set(l.strip() for l in open(sys.argv[sys.argv.index("--keep") + 1]) if l.strip())
        before = len(keep)
        keep = [it for it in keep if os.path.basename(it["downloadURL"]) in allowed]
        print("--keep: %d of %d tiles" % (len(keep), before), flush=True)
    total = sum(it.get("sizeInBytes") or 0 for it in keep)
    print("%s: %d tiles, %.2f GB (of %d LPC items in the box)" % (project, len(keep), total / 1e9, len(items)), flush=True)
    if "--list" in sys.argv:
        for it in keep:
            print("  ", os.path.basename(it["downloadURL"]), it.get("publicationDate"), it.get("sizeInBytes"))
        return
    jobs = int(sys.argv[sys.argv.index("--jobs") + 1]) if "--jobs" in sys.argv else 24
    split = int(sys.argv[sys.argv.index("--split") + 1]) if "--split" in sys.argv else 1

    def one(it):
        url = it["downloadURL"]
        dst = os.path.join(out, "laz", os.path.basename(url))
        want = int(it.get("sizeInBytes") or 0)
        for attempt in range(5):
            try:
                if (fetch_split(url, dst, want, split) if split > 1 and want else fetch(url, dst, want)):
                    print("  %s %.0f MB" % (os.path.basename(url), os.path.getsize(dst) / 1e6), flush=True)
                return 1
            except Exception as ex:   # a dropped connection resumes from the .part
                print("  %s: %s (attempt %d)" % (os.path.basename(url), ex, attempt + 1), flush=True)
        return 0

    # --near LON LAT: the nearest tiles first (Lake Tahoe, 2026-10-10: the trees round the
    # spawn are baked as soon as their tiles are in -- so those come first)
    order = sorted(keep, key=lambda it: it["downloadURL"])
    if "--near" in sys.argv:
        k = sys.argv.index("--near")
        lo, la = float(sys.argv[k + 1]), float(sys.argv[k + 2])
        def dist(it):
            b = it["boundingBox"]
            return ((b["minX"] + b["maxX"]) / 2 - lo) ** 2 * 0.6 + ((b["minY"] + b["maxY"]) / 2 - la) ** 2
        order = sorted(keep, key=dist)
    with concurrent.futures.ThreadPoolExecutor(jobs) as pool:
        done = sum(pool.map(one, order))
    if done != len(keep):
        print("INCOMPLETE: %d of %d tiles -- run again to resume" % (done, len(keep)), flush=True)
        sys.exit(1)
    with open(os.path.join(out, "fetched.txt"), "w") as f:
        f.write("%s %d tiles %d bytes\n" % (project, done, total))
    print("done", flush=True)


if __name__ == "__main__":
    main()
