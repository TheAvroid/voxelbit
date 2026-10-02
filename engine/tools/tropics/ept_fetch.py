# The 2020 NOAA Maui/Oahu lidar (3DEP HI_NOAAMauiOahu_2_B20) over the Kualoa window,
# from USGS's public Entwine tile set on AWS: every octree node that meets the
# window, as its own LAZ (EPSG:3857 metres).
import concurrent.futures, json, os, urllib.request

B = "https://s3-us-west-2.amazonaws.com/usgs-lidar-public/HI_NOAAMauiOahu_2_B20/ept-data/"
D = "C:/voxelbit/source/kualoa/lpc/laz/"
os.makedirs(D, exist_ok=True)
nodes = [k for k, c in json.load(open("C:/voxelbit/source/kualoa/ept_nodes.json")) if c > 0]


def one(k):
    dst = D + k + ".laz"
    if os.path.exists(dst) and os.path.getsize(dst) > 0:
        return 0
    for attempt in range(6):
        try:
            data = urllib.request.urlopen(B + k + ".laz", timeout=120).read()
            open(dst + ".part", "wb").write(data)
            os.replace(dst + ".part", dst)
            return len(data)
        except Exception as ex:
            err = ex
    print("FAILED", k, err, flush=True)
    return -1


done, total = 0, 0
with concurrent.futures.ThreadPoolExecutor(32) as ex:
    for n in ex.map(one, nodes):
        done += 1
        total += max(0, n)
        if done % 1000 == 0:
            print("%d / %d  %.2f GB" % (done, len(nodes), total / 1e9), flush=True)
print("done", done, "%.2f GB" % (total / 1e9), flush=True)
