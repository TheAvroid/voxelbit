"""desert_trees_filter.py -- keep the PLANTS out of lpc2trees' desert crowns.

The Organ Pipe lidar (AZ_OrganPipeCactusNM_2020_B20) is classified ground (2)
and unclassified (1) only: no vegetation class. So lpc2trees' "trees" there are
every non-ground top -- saguaros, palo verdes and big shrubs, but also cliff
faces, ledges and boulders on the Ajo Range's volcanic slopes. What separates
them, measured on its own CSV (2026-09-28):

  * HEIGHT. No Sonoran plant here tops ~14 m (a record saguaro); the 2,410
    tops over 14 m stand on median slope 355% -- cliffs.
  * SLOPE + MULTI-RETURN SHARE. A plant is porous (multi ~0.6 on the flats);
    a rock face returns once (tops on slopes > 100%: multi 0.30).

    python tools/desert_trees_filter.py desert_trees.csv desert.vbtrees
"""
import csv
import struct
import sys


def keep(r):
    h, s, m, cov = float(r["height_m"]), float(r["slope"]), float(r["multi"]), int(r["cover"])
    if h > 14.0:
        return False
    if s > 1.0:
        return False
    if s > 0.6 and m < 0.35:
        return False
    if cov == 3 and m < 0.25:   # the photo's Rock class, a single hard return
        return False
    return True


def main():
    src, out = sys.argv[1], sys.argv[2]
    rows = list(csv.DictReader(open(src)))
    kept = [r for r in rows if keep(r)]
    with open(out, "wb") as f:
        f.write(b"VBTREE1\0")
        f.write(struct.pack("<i", len(kept)))
        for r in kept:
            f.write(struct.pack("<4f", float(r["block_x"]), float(r["block_z"]), float(r["height_m"]), float(r["crown_r_m"])))
    print("%s: kept %d of %d tops (%.1f%%)" % (out, len(kept), len(rows), 100.0 * len(kept) / max(1, len(rows))))


if __name__ == "__main__":
    main()
