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
import concurrent.futures, http.client, json, os, sys, time, urllib.error, urllib.parse, urllib.request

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
    # A DROPPED CONNECTION TRIES AGAIN FROM WHERE IT GOT TO (2026-10-29: one read timeout on a Desolation DEM tile after
    # 3 hours took the whole fetch -- and the chain -- down with it)
    for attempt in range(10):
        try:
            # A .part LEFT BY A STOPPED RUN GOES ON FROM WHERE IT STOPPED (user 2026-10-29: Maroon's five photos started
            # over from nothing twice, ~1 GB each time) -- a Range request; a server that answers 200 sends it all again
            have = os.path.getsize(tmp) if os.path.exists(tmp) else 0
            with get(url, headers={"Range": "bytes=%d-" % have} if have else None) as r, \
                    open(tmp, "ab" if have and r.status == 206 else "wb") as f:
                while True:
                    b = r.read(1 << 20)
                    if not b:
                        break
                    f.write(b)
            break
        except (OSError, http.client.HTTPException) as e:
            # (a 403 is the photo token run out -- straight back to the caller for a fresh one; retried here it waited
            #  ~30 min on a dead token, Grand Canyon 2026-10-30)
            if attempt == 9 or (isinstance(e, urllib.error.HTTPError) and e.code == 403):
                raise
            print("  retry %s (%s)" % (os.path.basename(dst), e), flush=True)
            time.sleep(min(300, 15 * 2 ** attempt))
    os.replace(tmp, dst)
    return True


def main():
    out = sys.argv[1]
    w, s, e, n = map(float, sys.argv[2:6])
    skip_dem = "--no-dem" in sys.argv
    bbox = "%f,%f,%f,%f" % (w, s, e, n)
    os.makedirs(os.path.join(out, "dem"), exist_ok=True)
    os.makedirs(os.path.join(out, "naip"), exist_ok=True)

    # -- 3DEP 1 m: one file per 10 km tile, newest project wins -------------
    items = [] if skip_dem else json.load(get(TNM.replace("{bbox}", bbox)))["items"]
    best = {}
    for it in items:
        url = it["downloadURL"]
        tile = next((p for p in os.path.basename(url).split("_") if p.startswith("x") and "y" in p), None)
        zone = os.path.basename(url).split("_")[2] if os.path.basename(url).startswith("USGS_1M_") else "?"
        if not tile:
            continue
        key = zone + tile
        # THE MOST COMPLETE FILE, then the newest: a later project that only
        # clips the tile's corner (Kebler Pass: a 14 MB 2026 fragment against
        # the full 200 MB 2019 tile) must not replace the whole tile.
        rank = (it.get("sizeInBytes", 0) or 0, it.get("publicationDate", ""))
        if key not in best or rank > (best[key].get("sizeInBytes", 0) or 0, best[key].get("publicationDate", "")):
            best[key] = it
    print("dem: %d tiles" % len(best), flush=True)
    # (--jobs at once, 2026-10-28: The National Map sends ~1.6 MB/s a connection -- the Weminuche's 15 tiles one by one
    #  were an hour)
    demJobs = int(sys.argv[sys.argv.index("--jobs") + 1]) if "--jobs" in sys.argv else 1

    def one(kv):
        key, it = kv
        dst = os.path.join(out, "dem", os.path.basename(it["downloadURL"]))
        if fetch(it["downloadURL"], dst):
            print("  dem %s %s %.0f MB" % (key, it.get("publicationDate", ""), os.path.getsize(dst) / 1e6), flush=True)

    with concurrent.futures.ThreadPoolExecutor(max(1, demJobs)) as ex:
        list(ex.map(one, sorted(best.items())))

    # -- NAIP: newest year's quarter-quads ------------------------------------
    # EVERY PAGE (a box over several years has more than one page of results), and
    # the newest year PER STATE (Lake Tahoe, 2026-10-10: California and Nevada are
    # flown in different years -- one newest year for the box left a state blank)
    body = {"collections": ["naip"], "bbox": [w, s, e, n], "limit": 250}
    # THE RECENT YEARS ONLY (Yosemite 50 km, 2026-11-17: the box holds NAIP from every year since ~2005 and Planetary
    # Computer's search answered page 2 with HTTP 504 every time, ~15 s in -- the first page came in 1.3 s). Only the
    # newest year per state is kept below anyway, so the search asks for the last 4 years (NAIP flies each state every 2-3;
    # Yosemite's: 2024 + 2022, 198 quarter-quads, one page); with nothing there, the whole archive as before.
    # --naip-all: always the whole archive
    first = dict(body)
    if "--naip-all" not in sys.argv:
        y1 = time.gmtime().tm_year
        body["datetime"] = "%d-01-01T00:00:00Z/%d-12-31T23:59:59Z" % (y1 - 4, y1)
    feats = []
    while True:
        page = json.load(get(PC_SEARCH, json.dumps(body).encode(), {"Content-Type": "application/json"}))
        feats += page["features"]
        nxt = next((l for l in page.get("links", []) if l.get("rel") == "next"), None)
        if not nxt or not page["features"]:
            if not feats and "datetime" in body:   # (none in the recent years: the whole archive)
                body = first
                continue
            break
        body = nxt.get("body", body)
    # --naip-year Y picks a year (Minnesota's newest is 0.3 m, 1.6 GB a tile --
    # a 0.6 m year is plenty under a 1 m DEM); default the newest, state by state.
    newest = {}
    for f in feats:
        st = f["properties"].get("naip:state", "?")
        newest[st] = max(newest.get(st, 0), int(f["properties"]["naip:year"]))
    if "--naip-year" in sys.argv:
        y = int(sys.argv[sys.argv.index("--naip-year") + 1])
        newest = {st: y for st in newest}
    feats = [f for f in feats if int(f["properties"]["naip:year"]) == newest.get(f["properties"].get("naip:state", "?"))]
    token = [json.load(get(PC_TOKEN))["token"]]
    print("naip: %d quarter-quads (%s)" % (len(feats), ", ".join("%s %d" % kv for kv in sorted(newest.items()))), flush=True)

    def one(f):
        href = f["assets"]["image"]["href"]
        dst = os.path.join(out, "naip", os.path.basename(urllib.parse.urlparse(href).path))
        # THE TOKEN RUNS OUT (Tahoe 60 km, 2026-10-23: a 403 an hour in killed the run) -- a fresh one and again; other
        # failures a few tries, a minute apart
        for attempt in range(5):
            try:
                got = fetch(href + "?" + token[0], dst)
                break
            except urllib.error.HTTPError as ex:
                if attempt == 4:
                    raise
                if ex.code == 403:
                    token[0] = json.load(get(PC_TOKEN))["token"]
                else:
                    time.sleep(60)
            except OSError:
                if attempt == 4:
                    raise
                time.sleep(60)
        if got:
            print("  naip %s %.0f MB" % (f["id"], os.path.getsize(dst) / 1e6), flush=True)

    # --jobs N AT ONCE (Colorado 2026-10-24: its 2023 NAIP is 0.3 m, 2.2 GB a tile, ~5 MB/s a connection -- 20 tiles
    # one at a time took two hours)
    jobs = int(sys.argv[sys.argv.index("--jobs") + 1]) if "--jobs" in sys.argv else 1
    with concurrent.futures.ThreadPoolExecutor(jobs) as ex:
        list(ex.map(one, feats))
    open(os.path.join(out, "done"), "w").write("ok\n")
    print("done", flush=True)


if __name__ == "__main__":
    main()
