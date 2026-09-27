"""Fetch a block of swisstopo tiles (1 km, LV95) for the Swiss-Alps world.

    python tools/swissfetch.py OUTDIR E0 E1 N0 N1 [--no-las]

Downloads, for every tile E0 <= e < E1, N0 <= n < N1 (kilometre indices, e.g.
2633 1156), the NEWEST year swisstopo publishes of:

    swissALTI3D      0.5 m bare-ground DTM   (GeoTIFF float32)   ~19 MB/tile
    SWISSIMAGE DOP10 10 cm orthophoto        (GeoTIFF RGB)       ~34 MB/tile
    swissSURFACE3D   classified lidar points (LAS, zipped)       ~169 MB/tile

into OUTDIR/{alti,image,las}/. Existing files of the right size are skipped, so
it resumes. Data: swisstopo open government data -- free, attribution
"(c) swisstopo". Catalogue: the STAC API at data.geo.admin.ch.
"""
import json, os, sys, urllib.request

STAC = "https://data.geo.admin.ch/api/stac/v0.9/collections/%s/items?bbox=%s&limit=100"
SETS = [
    ("alti", "ch.swisstopo.swissalti3d", lambda k: k.endswith("_0.5_2056_5728.tif")),
    ("image", "ch.swisstopo.swissimage-dop10", lambda k: k.endswith("_0.1_2056.tif")),
    ("las", "ch.swisstopo.swisssurface3d", lambda k: k.endswith(".las.zip")),
]


def items(coll, bbox):
    url = STAC % (coll, bbox)
    while url:
        d = json.load(urllib.request.urlopen(url, timeout=120))
        yield from d["features"]
        url = next((l["href"] for l in d.get("links", []) if l.get("rel") == "next"), None)


def main():
    out, e0, e1, n0, n1 = sys.argv[1], *map(int, sys.argv[2:6])
    sets = [s for s in SETS if not ("--no-las" in sys.argv and s[0] == "las")]
    # A WGS84 box generously around the LV95 block (1 km ~ 0.013 deg lon, 0.009 lat here).
    # LV95 -> WGS84, swisstopo's approximate formulas (good to ~1 m).
    def wgs(e, n):
        y, x = (e * 1000 - 2600000) / 1e6, (n * 1000 - 1200000) / 1e6
        lon = 2.6779094 + 4.728982 * y + 0.791484 * y * x + 0.1306 * y * x * x - 0.0436 * y ** 3
        lat = 16.9023892 + 3.238272 * x - 0.270978 * y * y - 0.002528 * x * x - 0.0447 * y * y * x - 0.0140 * x ** 3
        return lon * 100 / 36, lat * 100 / 36
    lo0, la0 = wgs(e0, n0)
    lo1, la1 = wgs(e1, n1)
    bbox = "%.4f,%.4f,%.4f,%.4f" % (min(lo0, lo1) - 0.02, min(la0, la1) - 0.02, max(lo0, lo1) + 0.02, max(la0, la1) + 0.02)
    want = {"%d-%d" % (e, n) for e in range(e0, e1) for n in range(n0, n1)}
    for sub, coll, pick in sets:
        best = {}   # tile -> (year, href, size)
        for f in items(coll, bbox):
            parts = f["id"].split("_")
            tile, year = parts[-1], int(parts[-2])
            if tile not in want: continue
            for k, a in f["assets"].items():
                if pick(k) and (tile not in best or year > best[tile][0]):
                    best[tile] = (year, a["href"], a.get("file:size"))
        missing = want - set(best)
        print(f"{sub}: {len(best)} of {len(want)} tiles" + (f", MISSING {sorted(missing)}" if missing else ""), flush=True)
        os.makedirs(os.path.join(out, sub), exist_ok=True)
        for tile in sorted(best):
            year, href, size = best[tile]
            dst = os.path.join(out, sub, href.rsplit("/", 1)[1])
            if os.path.exists(dst) and (size is None or os.path.getsize(dst) == size):
                continue
            tmp = dst + ".part"
            urllib.request.urlretrieve(href, tmp)
            os.replace(tmp, dst)
            print(f"  {sub} {tile} {year} {os.path.getsize(dst) / 1e6:.0f} MB", flush=True)
    open(os.path.join(out, "done"), "w").write("ok\n")
    print("done", flush=True)


if __name__ == "__main__":
    main()
