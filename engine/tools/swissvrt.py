"""Mosaic a directory of swisstopo 1 km tiles into one GDAL VRT, so a Rocky map
can use the whole block as a single GDALElevation / GDALImage layer.

    python tools/swissvrt.py alti  C:/voxelbit/source/swiss/lauterbrunnen/alti  OUT.vrt
    python tools/swissvrt.py image C:/voxelbit/source/swiss/lauterbrunnen/image OUT.vrt

The tiles sit on one LV95 lattice (EPSG:2056) named by their south-west
kilometre ("..._2633-1156_..."), so the mosaic is pure placement: each tile
is a SimpleSource at its own offset, nothing resampled. alti is 0.5 m float32
(2000 px a tile), image is 10 cm RGB (10000 px a tile, JPEG-in-TIFF, which
GDAL decodes itself).
"""
import os, re, sys

KIND = {
    "alti": dict(px=2000, res=0.5, bands=1, dtype="Float32", nodata="-9999", suffix=".tif", match="_0.5_2056_5728.tif"),
    "image": dict(px=10000, res=0.1, bands=3, dtype="Byte", nodata=None, suffix=".tif", match="_0.1_2056.tif"),
}


def main():
    kind, src, out = sys.argv[1], sys.argv[2], sys.argv[3]
    k = KIND[kind]
    tiles = {}
    for name in os.listdir(src):
        if not name.endswith(k["match"]):
            continue
        m = re.search(r"_(\d{4})-(\d{4})_", name)
        if m:
            tiles[(int(m.group(1)), int(m.group(2)))] = os.path.abspath(os.path.join(src, name)).replace("\\", "/")
    es = [e for e, _ in tiles]
    ns = [n for _, n in tiles]
    e0, e1, n0, n1 = min(es), max(es) + 1, min(ns), max(ns) + 1
    W, H = (e1 - e0) * k["px"], (n1 - n0) * k["px"]
    lines = ['<VRTDataset rasterXSize="%d" rasterYSize="%d">' % (W, H),
             "  <SRS>EPSG:2056</SRS>",
             "  <GeoTransform>%d, %g, 0, %d, 0, %g</GeoTransform>" % (e0 * 1000, k["res"], n1 * 1000, -k["res"])]
    interp = ["Red", "Green", "Blue"]
    for b in range(1, k["bands"] + 1):
        lines.append('  <VRTRasterBand dataType="%s" band="%d">' % (k["dtype"], b))
        if k["nodata"] is not None:
            lines.append("    <NoDataValue>%s</NoDataValue>" % k["nodata"])
        if k["bands"] == 3:
            lines.append("    <ColorInterp>%s</ColorInterp>" % interp[b - 1])
        for (e, n), path in sorted(tiles.items()):
            ox, oy = (e - e0) * k["px"], (n1 - 1 - n) * k["px"]
            lines += ["    <SimpleSource>",
                      '      <SourceFilename relativeToVRT="0">%s</SourceFilename>' % path,
                      "      <SourceBand>%d</SourceBand>" % b,
                      '      <SrcRect xOff="0" yOff="0" xSize="%d" ySize="%d"/>' % (k["px"], k["px"]),
                      '      <DstRect xOff="%d" yOff="%d" xSize="%d" ySize="%d"/>' % (ox, oy, k["px"], k["px"]),
                      "    </SimpleSource>"]
        lines.append("  </VRTRasterBand>")
    lines.append("</VRTDataset>")
    open(out, "w").write("\n".join(lines) + "\n")
    print("%s: %d tiles, E %d-%d N %d-%d km, %dx%d px -> %s" % (kind, len(tiles), e0, e1, n0, n1, W, H, out))


if __name__ == "__main__":
    main()
