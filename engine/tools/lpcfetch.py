"""Fetch USGS 3DEP lidar point-cloud (LPC) tiles for a box, ONE project only.

    python tools/lpcfetch.py OUTDIR WEST SOUTH EAST NORTH PROJECT [--list] [--jobs N]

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
    for it in items:
        url = it["downloadURL"]
        if "/" + project + "/" not in url and "_" + project + "_" not in url:
            continue
        b = it["boundingBox"]
        if b["maxX"] < w or b["minX"] > e or b["maxY"] < s or b["minY"] > n:
            continue
        keep.append(it)
    total = sum(it.get("sizeInBytes") or 0 for it in keep)
    print("%s: %d tiles, %.2f GB (of %d LPC items in the box)" % (project, len(keep), total / 1e9, len(items)), flush=True)
    if "--list" in sys.argv:
        for it in keep:
            print("  ", os.path.basename(it["downloadURL"]), it.get("publicationDate"), it.get("sizeInBytes"))
        return
    jobs = int(sys.argv[sys.argv.index("--jobs") + 1]) if "--jobs" in sys.argv else 24

    def one(it):
        url = it["downloadURL"]
        dst = os.path.join(out, "laz", os.path.basename(url))
        for attempt in range(5):
            try:
                if fetch(url, dst, it.get("sizeInBytes") or 0):
                    print("  %s %.0f MB" % (os.path.basename(url), os.path.getsize(dst) / 1e6), flush=True)
                return 1
            except Exception as ex:   # a dropped connection resumes from the .part
                print("  %s: %s (attempt %d)" % (os.path.basename(url), ex, attempt + 1), flush=True)
        return 0

    with concurrent.futures.ThreadPoolExecutor(jobs) as pool:
        done = sum(pool.map(one, sorted(keep, key=lambda it: it["downloadURL"])))
    if done != len(keep):
        print("INCOMPLETE: %d of %d tiles -- run again to resume" % (done, len(keep)), flush=True)
        sys.exit(1)
    with open(os.path.join(out, "fetched.txt"), "w") as f:
        f.write("%s %d tiles %d bytes\n" % (project, done, total))
    print("done", flush=True)


if __name__ == "__main__":
    main()
