"""Fetch the ground and the photograph for a box in the United States.

    python tools/usfetch.py OUTDIR WEST SOUTH EAST NORTH

  dem/    USGS 3DEP 1 m DEM tiles (lidar bare earth, GeoTIFF, UTM), from The
          National Map's product API -- where two lidar projects cover the same
          10 km tile, the NEWEST (by publication date) is taken
  naip/   NAIP 0.6 m four-band (R, G, B, NIR) aerial photographs, the newest
          year, from Microsoft Planetary Computer (anonymous SAS token)

Both are public domain (USGS, USDA). Files already present at full size are
skipped, so it resumes. Writes OUTDIR/done at the end.
"""
import json, os, sys, urllib.parse, urllib.request

TNM = ("https://tnmaccess.nationalmap.gov/api/v1/products?datasets="
       + urllib.parse.quote("Digital Elevation Model (DEM) 1 meter") + "&bbox={bbox}&outputFormat=JSON&max=200")
PC_SEARCH = "https://planetarycomputer.microsoft.com/api/stac/v1/search"
PC_TOKEN = "https://planetarycomputer.microsoft.com/api/sas/v1/token/naip"


def get(url, data=None, headers=None):
    req = urllib.request.Request(url, data=data, headers=headers or {})
    return urllib.request.urlopen(req, timeout=300)


def fetch(url, dst):
    if os.path.exists(dst) and os.path.getsize(dst) > 0:
        return False
    tmp = dst + ".part"
    with get(url) as r, open(tmp, "wb") as f:
        while True:
            b = r.read(1 << 20)
            if not b:
                break
            f.write(b)
    os.replace(tmp, dst)
    return True


def main():
    out = sys.argv[1]
    w, s, e, n = map(float, sys.argv[2:6])
    bbox = "%f,%f,%f,%f" % (w, s, e, n)
    os.makedirs(os.path.join(out, "dem"), exist_ok=True)
    os.makedirs(os.path.join(out, "naip"), exist_ok=True)

    # -- 3DEP 1 m: one file per 10 km tile, newest project wins -------------
    items = json.load(get(TNM.replace("{bbox}", bbox)))["items"]
    best = {}
    for it in items:
        url = it["downloadURL"]
        tile = next((p for p in os.path.basename(url).split("_") if p.startswith("x") and "y" in p), None)
        zone = os.path.basename(url).split("_")[2] if os.path.basename(url).startswith("USGS_1M_") else "?"
        if not tile:
            continue
        key = zone + tile
        if key not in best or it.get("publicationDate", "") > best[key].get("publicationDate", ""):
            best[key] = it
    print("dem: %d tiles" % len(best), flush=True)
    for key, it in sorted(best.items()):
        dst = os.path.join(out, "dem", os.path.basename(it["downloadURL"]))
        if fetch(it["downloadURL"], dst):
            print("  dem %s %s %.0f MB" % (key, it.get("publicationDate", ""), os.path.getsize(dst) / 1e6), flush=True)

    # -- NAIP: newest year's quarter-quads ------------------------------------
    body = json.dumps({"collections": ["naip"], "bbox": [w, s, e, n], "limit": 100}).encode()
    feats = json.load(get(PC_SEARCH, body, {"Content-Type": "application/json"}))["features"]
    year = max(int(f["properties"]["naip:year"]) for f in feats)
    feats = [f for f in feats if int(f["properties"]["naip:year"]) == year]
    token = json.load(get(PC_TOKEN))["token"]
    print("naip: %d quarter-quads from %d" % (len(feats), year), flush=True)
    for f in feats:
        href = f["assets"]["image"]["href"]
        dst = os.path.join(out, "naip", os.path.basename(urllib.parse.urlparse(href).path))
        if fetch(href + "?" + token, dst):
            print("  naip %s %.0f MB" % (f["id"], os.path.getsize(dst) / 1e6), flush=True)
    open(os.path.join(out, "done"), "w").write("ok\n")
    print("done", flush=True)


if __name__ == "__main__":
    main()
