// dem.h -- real elevation as the world's height field.
//
// Loads a .vbdem (tools/dem2raw.cpp writes them out of USGS 3DEP GeoTIFFs) and
// answers the one question the terrain asks: how high is the ground at this
// world point. Nothing here knows what a TIFF is; the conversion happened
// offline and this is a flat float32 grid, north up, row major.
//
// TWO THINGS THIS HAS TO GET RIGHT, and both are silent when wrong.
//
// THE DATUM. Colorado's ground is 1,000-4,400 m above sea level, and a world
// that starts 30,000 voxels up is a world where every constant tuned against a
// 14-84 m landform is meaningless -- the water line, the tree floor, the spawn.
// What makes a mountain is RELIEF, not altitude, and subtracting a constant
// costs none of it. So the lowest sample in the window is parked at baseM and
// everything rides up from there: a 1,796 m relief window becomes ground from
// 20 m to 1,816 m, which is a mountain range by any measure and still lands in
// the range the rest of the engine was built for.
//
// THE AXIS. The grid is north-up: row 0 is the NORTHERN edge. World +z runs
// south. Map row to +z directly and the terrain is correct; flip it and you get
// a plausible-looking mirrored landscape that matches no map on earth and no
// coordinate anyone can check against. It is only detectable by probing a
// summit you know the position of, which is why loadCheck() exists.
#pragma once

#include <cstdint>
#include <cstdio>
#include <cmath>
#include <string>
#include <vector>
#include "core/cowvec.h"   // the samples are shared between copies -- see g_

class DemField {
public:
    // Header written by tools/dem2raw.cpp. Packed and versioned by magic, so a
    // stale file is refused rather than read as garbage.
    #pragma pack(push, 1)
    struct Header {
        char     magic[8];          // "VBDEM01"
        int32_t  w, h;
        double   originLon, originLat;
        double   stepLon, stepLat;
        double   metresPerSampleX, metresPerSampleY;
        float    minM, maxM;
        int32_t  pad[8];
    };
    #pragma pack(pop)

    // shrink: how many REAL metres fit in one WORLD metre. 1 is true scale.
    // exag:   vertical multiplier applied AFTER the shrink. 1 is a true scale
    //         model (slopes identical to Colorado's); above 1 puts the height
    //         back that the shrink took out, at the cost of steeper ground.
    bool load(const std::string &path, float baseM = 20.0f,
              float shrink = 1.0f, float exag = 1.0f) {
        ok_ = false;
        shrink_ = (shrink > 0.01f) ? shrink : 1.0f;
        exag_ = (exag > 0.01f) ? exag : 1.0f;
        baseM_ = baseM;
        FILE *f = fopen(path.c_str(), "rb");
        if (!f) { snprintf(err_, sizeof err_, "cannot open %s", path.c_str()); return false; }
        Header hd{};
        if (fread(&hd, sizeof hd, 1, f) != 1) { fclose(f); snprintf(err_, sizeof err_, "short header"); return false; }
        if (memcmp(hd.magic, "VBDEM01", 7) != 0) {
            fclose(f); snprintf(err_, sizeof err_, "bad magic"); return false;
        }
        if (hd.w <= 1 || hd.h <= 1) { fclose(f); snprintf(err_, sizeof err_, "degenerate grid"); return false; }
        g_.resize((size_t)hd.w * hd.h);
        const size_t got = fread(g_.data(), 4, g_.size(), f);
        fclose(f);
        if (got != g_.size()) { snprintf(err_, sizeof err_, "short data: %zu of %zu", got, g_.size()); return false; }

        w_ = hd.w; h_ = hd.h;
        mx_ = hd.metresPerSampleX; my_ = hd.metresPerSampleY;
        minM_ = hd.minM; maxM_ = hd.maxM;
        originLon_ = hd.originLon; originLat_ = hd.originLat;
        stepLon_ = hd.stepLon; stepLat_ = hd.stepLat;
        datum_ = minM_ - baseM;   // kept for reporting; aslToWorld is the truth
        // -- WHAT THE GROUND DOES ONCE THE DATA STOPS -- see heightM --------
        //
        // The MEAN OF THE BORDER, not of the whole raster: the exterior is
        // continuous with the edge, so the number that belongs to it is the
        // number the edge is already saying. A whole-raster mean would put the
        // plain at the average of a mountain range, and the fade would then
        // run uphill off a valley floor and downhill off a summit.
        //
        // In ASL, because that is what every sample in g_ is and the
        // conversion happens once, at the return.
        {
            double sum = 0.0;
            long n = 0;
            for (int x = 0; x < w_; ++x) {
                sum += double(g_[size_t(x)]) + double(g_[size_t(h_ - 1) * size_t(w_) + size_t(x)]);
                n += 2;
            }
            for (int y = 0; y < h_; ++y) {
                sum += double(g_[size_t(y) * size_t(w_)]) +
                       double(g_[size_t(y) * size_t(w_) + size_t(w_ - 1)]);
                n += 2;
            }
            exterior_ = n ? float(sum / double(n)) : minM_;
        }
        buildEdgeSums();
        ok_ = true;
        return true;
    }

    bool ok() const { return ok_; }
    const char *err() const { return err_; }
    int w() const { return w_; }
    int h() const { return h_; }
    float reliefM() const { return maxM_ - minM_; }
    float minM() const { return minM_; }
    float maxM() const { return maxM_; }
    float datum() const { return datum_; }
    // World extent of the data, in metres, centred on the origin.
    // THE WORLD X OF THE GRID'S CENTRE (2026-10-01, "fixed origin").
    // Every world<->grid conversion here subtracts it on the way in and adds it
    // on the way out, so a join that grows the grid east keeps every existing
    // place at the world x it always had -- the sidecar's "origin" line (see
    // VoxelTerrain::loadDem). 0 is the old centred world, bit for bit.
    void setOrigin(float x) { ox_ = double(x); }
    float originX() const { return float(ox_); }
    float spanX() const { return float(w_ * mx_ / shrink_); }
    float spanZ() const { return float(h_ * my_ / shrink_); }
    double metresPerSampleX() const { return mx_; }

    // THE HEIGHT, in world metres, datum removed.
    //
    // World (0,0) is the MIDDLE of the window, so the interesting terrain is
    // where the player starts rather than a corner they have to walk to.
    //
    // Outside the window the edge sample is held. That makes the world endless
    // without inventing terrain: walk far enough and the ground goes flat at
    // whatever height the border had. Mirroring would be seamless-looking and a
    // lie -- it would put a second Mount Elbert in the world.

    // HOW FAR PAST THE DATA THIS POINT IS, 0 inside and 1 once the fade is
    // done -- the same curve heightM uses, exposed so the terrain can put its
    // own relief back on top of the plain. See VoxelTerrain::heightM.
    float outFraction(float x, float z) const {
        if (!ok_) return 0.0f;
        const double gx = (double(x) - ox_) * shrink_ / mx_ + w_ * 0.5 - 0.5;
        const double gy = double(z) * shrink_ / my_ + h_ * 0.5 - 0.5;
        const float out =
            v2::maxf(v2::maxf(0.0f, v2::maxf(float(-gx), float(gx - double(w_ - 1)))),
                     v2::maxf(0.0f, v2::maxf(float(-gy), float(gy - double(h_ - 1)))));
        if (out <= 0.0f) return 0.0f;
        const float t = v2::minf(1.0f, out / edgeFadeCells());
        return t * t * (3.0f - 2.0f * t);
    }

    float heightM(float x, float z) const {
        if (!ok_) return 0.0f;
        // ONE WORLD METRE IS shrink_ REAL METRES. Compressing the ground is
        // the only way to get more of the dataset into a 300 m view disc: at
        // true scale that disc spans 29 postings of a 10 km mountain, which is
        // a smooth ramp with no shape in it. At shrink 6 it spans 175.
        const double gx = (double(x) - ox_) * shrink_ / mx_ + w_ * 0.5 - 0.5;
        const double gy = double(z) * shrink_ / my_ + h_ * 0.5 - 0.5;
        int x0 = int(std::floor(gx)), y0 = int(std::floor(gy));
        float tx = float(gx - x0), ty = float(gy - y0);
        // Clamp the CELL and the weight together. Clamping only the index would
        // keep interpolating toward a neighbour that is the same sample, which
        // is harmless, but clamping the weight too makes the flat exterior
        // exactly flat instead of very slightly rippled at the border.
        // -- HOW FAR OUTSIDE THE DATA WE ARE, BEFORE THE CLAMP EATS IT ----
        //
        // (user 2026-09-19, standing at -4230, 318, -781: "there are a
        //  straightline artifacts. investigate and fix".)
        //
        // The window is 8333 m across, so its edge is at 4167 -- that spot is
        // SIXTY-THREE METRES OUTSIDE IT. Past the edge the clamp below pins x0
        // and tx, which makes the height independent of x and still a function
        // of z: every ROW of the raster extends its last sample outward for
        // ever, and the exterior becomes a fan of perfectly straight ridges
        // and gullies. That is the artifact -- long parallel lines down an
        // otherwise smooth face, exactly as reported.
        //
        // The note below already says the exterior is "exactly flat". It is
        // flat ALONG X and corrugated along Z, and that is the half nobody had
        // stood in.
        //
        // MEASURED BEFORE THE CLAMP, because afterwards there is nothing left
        // to measure.
        const float outCells =
            v2::maxf(v2::maxf(0.0f, v2::maxf(float(-gx), float(gx - double(w_ - 1)))),
                     v2::maxf(0.0f, v2::maxf(float(-gy), float(gy - double(h_ - 1)))));

        if (x0 < 0)      { x0 = 0;      tx = 0.0f; }
        if (x0 >= w_ - 1){ x0 = w_ - 2; tx = 1.0f; }
        if (y0 < 0)      { y0 = 0;      ty = 0.0f; }
        if (y0 >= h_ - 1){ y0 = h_ - 2; ty = 1.0f; }
        // -- WHY THE WEIGHTS ARE PLAIN LINEAR, AFTER TRYING NOT TO BE -------
        //
        // (user 2026-09-18, with a picture of a shoreline stepping in a regular
        // zigzag and a lake bed striped like a ploughed field: "can you build
        // an ai to clean up abnormalities in the terrain like this".)
        //
        // SMOOTHSTEP WAS TRIED HERE AND IT DID NOT WORK. The reasoning was
        // sound -- a bilinear patch is a ruled facet and the facets meet at a
        // crease, so t*t*(3-2t) makes the join C1 and the contours curve. It
        // was built, shipped into a render of Lake Granby's bed, and the
        // corduroy was still there, pixel for pixel. Measured on four
        // transects: the longest flat tread went 56 -> 43 voxels on one and
        // 45 -> 60 on another, which is noise, not a fix.
        //
        // THE REASON IS THAT THE INTERPOLANT WAS NEVER THE PROBLEM. Terracing
        // is what QUANTISING a smooth ramp onto 0.1 m voxels does, and every
        // smooth ramp does it: a 2% grade puts a step every fifty voxels
        // whatever curve you draw between the postings. Smoothstep is in fact
        // slightly WORSE at the one place it was supposed to help, because
        // zero slope at each posting means the widest tread of all sits
        // exactly on the sample.
        //
        // THE REAL FIX IS A SUB-VOXEL DITHER at the point of quantisation,
        // and it lives in VoxelWorld::heightM, where the voxel grid actually
        // is. See "THE STEPS ARE DITHERED, NOT SMOOTHED" there. What this
        // function owes it is the SLOPE, which is what heightAndGrade is for.
        const float *r0 = &g_[(size_t)y0 * w_ + x0];
        const float *r1 = r0 + w_;
        const float a = r0[0] + (r0[1] - r0[0]) * tx;
        const float b = r1[0] + (r1[1] - r1[0]) * tx;
        const float h = a + (b - a) * ty;
        // -- ...AND OFF THE END IT SETTLES TO ONE HEIGHT -------------------
        //
        // See outCells. A clamped sample is still a per-row value, so leaving
        // it alone draws the straight ridges; fading it to a SINGLE number
        // leaves the exterior with no row and no column in it to draw a line
        // with. The interior is untouched -- outCells is zero everywhere
        // inside the window, so this is `h` and nothing else for every column
        // the data actually covers.
        //
        // OVER kEdgeFadeCells, which is about 200 world metres at the postings
        // this engine loads. Short enough that the fade is not a landscape
        // feature in its own right, long enough that the border relief sinks
        // rather than being sheared off at the boundary.
        //
        // THE PLAIN IS THE HONEST ANSWER AND NOT A NICE ONE -- it is what "the
        // data stops here" looks like. chooseSpawn already refuses to put you
        // out here (it keeps 200 m of margin) and /locate clamps into the
        // window; what this fixes is walking off the edge on your own, which
        // nothing prevents.
        if (outCells <= 0.0f) return aslToWorld(h);
        const float hb = exteriorBase(gx, gy, outCells, h);   // see buildEdgeSums
        const float t = v2::minf(1.0f, outCells / edgeFadeCells());
        return aslToWorld(hb + (exterior_ - hb) * (t * t * (3.0f - 2.0f * t)));
    }

    // THE HEIGHT AND THE SLOPE, OUT OF THE SAME FOUR TAPS.
    //
    // A bilinear patch has an EXACT analytic gradient -- the same four samples
    // and three subtractions -- so a caller that needs to know how steep the
    // ground is does not have to probe heightM four more times a column.
    // VoxelWorld::heightM needs exactly that, to decide whether quantising
    // this column to 0.1 m is going to show as a terrace.
    //
    // `grade` comes back as RISE OVER RUN IN WORLD UNITS -- world Y per world
    // metre, so 0.02 is a 2% slope in the world the player walks, with the
    // shrink and the exaggeration already folded in.
    float heightAndGrade(float x, float z, float *grade) const {
        if (!ok_) { *grade = 0.0f; return 0.0f; }
        const double gx = (double(x) - ox_) * shrink_ / mx_ + w_ * 0.5 - 0.5;
        const double gy = double(z) * shrink_ / my_ + h_ * 0.5 - 0.5;
        int x0 = int(std::floor(gx)), y0 = int(std::floor(gy));
        float tx = float(gx - x0), ty = float(gy - y0);
        // THE SAME MEASUREMENT heightM MAKES, and it has to be here too --
        // THIS is the function the terrain's ground actually calls
        // (VoxelTerrain::heightM asks heightAndGrade, because it wants the
        // slope in the same four taps). Fading only the other one left the
        // straight ridges exactly where they were and was how this was found.
        const float outCells =
            v2::maxf(v2::maxf(0.0f, v2::maxf(float(-gx), float(gx - double(w_ - 1)))),
                     v2::maxf(0.0f, v2::maxf(float(-gy), float(gy - double(h_ - 1)))));
        if (x0 < 0)      { x0 = 0;      tx = 0.0f; }
        if (x0 >= w_ - 1){ x0 = w_ - 2; tx = 1.0f; }
        if (y0 < 0)      { y0 = 0;      ty = 0.0f; }
        if (y0 >= h_ - 1){ y0 = h_ - 2; ty = 1.0f; }
        const float *r0 = &g_[(size_t)y0 * w_ + x0];
        const float *r1 = r0 + w_;
        const float dx0 = r0[1] - r0[0], dx1 = r1[1] - r1[0];
        const float a = r0[0] + dx0 * tx;
        const float b = r1[0] + dx1 * tx;
        // Per CELL first, then per world metre: one cell is mx_ real metres,
        // which is mx_/shrink_ world metres across, and the vertical carries
        // the same exag_/shrink_ that aslToWorld applies.
        const float vy = exag_ / shrink_;
        const float ddx = (dx0 + (dx1 - dx0) * ty) * vy / float(mx_ / shrink_);
        const float ddy = (b - a) * vy / float(my_ / shrink_);
        *grade = std::sqrt(ddx * ddx + ddy * ddy);
        const float h0 = a + (b - a) * ty;
        if (outCells <= 0.0f) return aslToWorld(h0);
        const float h = exteriorBase(gx, gy, outCells, h0);   // see buildEdgeSums
        // ...AND THE SLOPE GOES WITH IT. A plain has none, and leaving the
        // grade at the border's value would tell every caller that reads it --
        // the snow shed, the rock scatter, terraceBreakM -- that the flat
        // exterior is a mountainside.
        const float t = v2::minf(1.0f, outCells / edgeFadeCells());
        const float k = t * t * (3.0f - 2.0f * t);
        *grade *= (1.0f - k);
        return aslToWorld(h + (exterior_ - h) * k);
    }

    // Where a lon/lat lands in world metres -- the only way to aim at a real
    // place, and what makes the summit check below possible.
    void worldOf(double lon, double lat, float *x, float *z) const {
        const double gx = (lon - originLon_) / stepLon_;
        const double gy = (originLat_ - lat) / stepLat_;
        *x = float((gx - w_ * 0.5 + 0.5) * mx_ / shrink_ + ox_);
        *z = float((gy - h_ * 0.5 + 0.5) * my_ / shrink_);
    }

    // ...AND THE WAY BACK. worldOf alone is enough to AIM at a recalled
    // coordinate; it is not enough to ASK what the data already found. Naming
    // the summits and lakes in poi.h is that second question -- take the peak
    // the DEM says is there, read off its real position, and check it against a
    // published one -- and it cannot be asked without the inverse.
    void lonLatOf(float x, float z, double *lon, double *lat) const {
        const double gx = (double(x) - ox_) * shrink_ / mx_ + w_ * 0.5 - 0.5;
        const double gy = double(z) * shrink_ / my_ + h_ * 0.5 - 0.5;
        if (lon) *lon = originLon_ + gx * stepLon_;
        if (lat) *lat = originLat_ - gy * stepLat_;
    }

    // THE ONE CONVERSION. Metres above sea level -> world Y. The timberline,
    // the probes and heightM all go through this, so they cannot disagree
    // about where a given altitude lands once the scale changes.
    float aslToWorld(float aslM) const {
        return (aslM - minM_) * (exag_ / shrink_) + baseM_;
    }
    // The inverse of aslToWorld. A column knows its world height; the stand
    // tables are written in metres above sea level, so something has to undo
    // the datum and the scale.
    float worldToAsl(float worldY) const {
        return (worldY - baseM_) * (shrink_ / exag_) + minM_;
    }
    float shrink() const { return shrink_; }
    float exag() const { return exag_; }

    // -- THE GRAFT'S DOOR (see VoxelTerrain::carveWorld) --------------------
    //
    // The arctic band's ground is a second window written INTO this one's grid
    // at load, so every system downstream -- the water, the shore plane, the
    // spawn, /locate -- reads one DEM and never learns there were two. These
    // are the only mutators this class has, and nothing calls them after load.
    //
    // A cell is addressed by its grid index; its world position is where
    // heightM would sample it, so a graft written per cell lands exactly on
    // the postings the ground is built from.
    float cellAsl(int i, int j) const { return g_[size_t(j) * size_t(w_) + size_t(i)]; }
    void setCellAsl(int i, int j, float asl) { g_[size_t(j) * size_t(w_) + size_t(i)] = asl; }

    // -- THE SAMPLES AGAIN, FROM THE FILE, IN PLACE (live.bat's /reloadterrain) --
    //
    // (user 2026-10-04: "but you should be able to write in real time? right?")
    // The file is read once at load and closed, so a tool that edits it
    // (tools/tropics/*.py) changes nothing in a running game. This re-reads the
    // samples into the SAME buffer -- same size, or it refuses -- so no pointer
    // to them moves; everything derived at load (the border mean, min/max from
    // the header, the origin) is left as it was, which is right for an edit
    // INSIDE the grid. Readers on other threads may see a mix of old and new
    // heights for the moment it takes; the re-mesh that follows settles it.
    // The raw samples and one setter by flat index -- for the live build's
    // file watcher (platform/livereload.h), which diffs the file on its own
    // thread and hands the main thread only the cells that changed.
    const float *samples() const { return g_.data(); }
    size_t sampleCount() const { return g_.size(); }
    void setSample(size_t k, float asl) { g_[k] = asl; }

    bool reloadSamples(const std::string &path) {
        FILE *f = fopen(path.c_str(), "rb");
        if (!f) return false;
        Header hd{};
        const bool same = fread(&hd, sizeof hd, 1, f) == 1 && memcmp(hd.magic, "VBDEM01", 7) == 0 && hd.w == w_ &&
                          hd.h == h_ && g_.size() == size_t(hd.w) * size_t(hd.h);
        const bool ok = same && fread(g_.data(), 4, g_.size(), f) == g_.size();
        fclose(f);
        return ok;
    }
    float cellWorldX(int i) const { return float((double(i) - w_ * 0.5 + 0.5) * mx_ / shrink_ + ox_); }
    float cellWorldZ(int j) const { return float((double(j) - h_ * 0.5 + 0.5) * my_ / shrink_); }
    // ...AND WHAT THE EDIT MOVED. maxM_ and the exterior plain follow the new
    // grid; minM_ does NOT, because it is the DATUM -- aslToWorld hangs every
    // height in the world off it, and a graft that moved it would re-seat the
    // whole of Colorado under the player's feet. The graft keeps every cell at
    // or above it instead.
    void refreshAfterEdit() {
        float hi = -1e30f;
        for (float v : g_) hi = v > hi ? v : hi;
        maxM_ = hi;
        double sum = 0.0;
        long n = 0;
        for (int x = 0; x < w_; ++x) {
            sum += double(g_[size_t(x)]) + double(g_[size_t(h_ - 1) * size_t(w_) + size_t(x)]);
            n += 2;
        }
        for (int y = 0; y < h_; ++y) {
            sum += double(g_[size_t(y) * size_t(w_)]) +
                   double(g_[size_t(y) * size_t(w_) + size_t(w_ - 1)]);
            n += 2;
        }
        exterior_ = n ? float(sum / double(n)) : minM_;
        buildEdgeSums();
    }
    // The measured altitude at a world point, bilinear, with the same edge
    // fade heightM has. The graft reads the SOURCE window through this.
    float aslAt(float x, float z) const { return ok_ ? worldToAsl(heightM(x, z)) : 0.0f; }

private:
    double ox_ = 0.0;   // see setOrigin
    // -- THE BORDER, BLURRED WIDER THE FURTHER OUT YOU ARE (2026-09-27) --------
    //
    // (user, standing at -5500 603 -1681: "the terrain is a straight line.
    //  investigate and fix. audit the entire world for straight line terrain".)
    //
    // THE FADE BELOW WAS ONLY HALF A FIX. Past the window the clamp pins x0 and
    // tx, so the height is a function of the ROW alone: every row's last sample
    // runs straight out, and the fade to exterior_ only turns those ridges down
    // over 1.5 km -- it never bends them. Near the border, where the fade has
    // barely started, the exterior was still a fan of dead-straight ridges and
    // gullies at right angles to the edge. That is the line at -5500 (the
    // joined world's west border).
    //
    // SO THE EXTERIOR NO LONGER READS ONE ROW. It reads the border averaged
    // over a window along the edge whose half-width is how far out the point
    // is: one cell out it is the border as it is, a hundred cells out it is the
    // border smoothed over two hundred -- no row survives long enough to draw a
    // line, and the contours bend round the corner of the data instead of
    // running off it. Prefix sums make it O(1). The fade to exterior_ and the
    // procedural relief VoxelTerrain lays on top (exteriorRelief) are unchanged.
    void buildEdgeSums() {
        auto pref = [](std::vector<double> &P, int n, auto at) {
            P.assign(size_t(n) + 1, 0.0);
            for (int i = 0; i < n; ++i) P[size_t(i) + 1] = P[size_t(i)] + double(at(i));
        };
        pref(edgeW_, h_, [&](int y) { return g_[size_t(y) * size_t(w_)]; });
        pref(edgeE_, h_, [&](int y) { return g_[size_t(y) * size_t(w_) + size_t(w_ - 1)]; });
        pref(edgeN_, w_, [&](int x) { return g_[size_t(x)]; });
        pref(edgeS_, w_, [&](int x) { return g_[size_t(h_ - 1) * size_t(w_) + size_t(x)]; });
    }
    // Mean of one border over cells [c - r, c + r], clamped to the border.
    static float edgeBox(const std::vector<double> &P, int n, double c, double r) {
        if (n <= 0 || P.size() < size_t(n) + 1) return 0.0f;
        int a = int(std::floor(c - r)), b = int(std::ceil(c + r));
        a = a < 0 ? 0 : (a > n - 1 ? n - 1 : a);
        b = b < 0 ? 0 : (b > n - 1 ? n - 1 : b);
        return float((P[size_t(b) + 1] - P[size_t(a)]) / double(b - a + 1));
    }
    // What the exterior stands on before the fade: the blurred border. `hEdge`
    // is the clamped bilinear value, used as-is for the first cell out so the
    // border itself is continuous.
    float exteriorBase(double gx, double gy, float outCells, float hEdge) const {
        const bool ox = gx < 0.0 || gx > double(w_ - 1);
        const bool oy = gy < 0.0 || gy > double(h_ - 1);
        const double r = double(outCells);
        const double cy = gy < 0.0 ? 0.0 : (gy > double(h_ - 1) ? double(h_ - 1) : gy);
        const double cx = gx < 0.0 ? 0.0 : (gx > double(w_ - 1) ? double(w_ - 1) : gx);
        // -- EACH BORDER WEIGHTED BY HOW FAR PAST IT THE POINT IS --------------
        //
        // (user 2026-09-30, at 13641 2989: "there is a wall of stone".) Past a
        // CORNER both borders count, and they counted EQUALLY -- so the moment
        // a point east of the map crossed z = 3000 as well, the north border's
        // mean switched in at full weight, and the ground stepped 68 m in one
        // metre (392.4 -> 460.8, measured). Weighted by the distance past each
        // border, the second one comes in from nothing on the line itself, and
        // the corner is the smooth blend of the two it always meant to be.
        const double ex = gx < 0.0 ? -gx : (gx > double(w_ - 1) ? gx - double(w_ - 1) : 0.0);
        const double ey = gy < 0.0 ? -gy : (gy > double(h_ - 1) ? gy - double(h_ - 1) : 0.0);
        double sum = 0.0, wsum = 0.0;
        if (ox) { sum += ex * double(edgeBox(gx < 0.0 ? edgeW_ : edgeE_, h_, cy, r)); wsum += ex; }
        if (oy) { sum += ey * double(edgeBox(gy < 0.0 ? edgeN_ : edgeS_, w_, cx, r)); wsum += ey; }
        if (wsum <= 0.0) return hEdge;
        const float blurred = float(sum / wsum);
        const float k = v2::minf(1.0f, outCells);
        return hEdge + (blurred - hEdge) * k;
    }

    std::vector<double> edgeW_, edgeE_, edgeN_, edgeS_;   // prefix sums -- see buildEdgeSums
    // SHARED BY EVERY COPY OF THIS FIELD (2026-10-08): the mesher's terrain copy
    // no longer duplicates 778 MB on each World::retargetTerrain -- see core/cowvec.h.
    v2::CowVector<float> g_;
    // The one height the ground settles to outside the window -- the mean of
    // the border ring, in ASL. See heightM's fade.
    float exterior_ = 0.0f;
    // ...and how far that fade runs, in RASTER CELLS, so a coarse window and a
    // fine one fade over the same number of POSTINGS rather than the same
    // number of metres.
    //
    // 150 IS ABOUT 260 WORLD METRES at rmnp50's posting, and the number is set
    // by the GRADE rather than by taste. The drop is whatever the local border
    // happens to sit above the ring mean -- 82 m at the spot this was reported
    // from -- so 20 cells put a 2.4 grade on it, which is a cliff, and the fix
    // read worse than the artifact. At 150 the same drop is about 0.3, which
    // is a hillside.
    static constexpr float kEdgeFadeCells = 150.0f;
    // ...BUT AT LEAST kEdgeFadeWorldM OF WORLD. 150 cells was chosen on a
    // 10 m posting (1.5 km of fade); on Tahoe's 1 m lidar it is 150 m, and the
    // few hundred metres between the border and the exterior plain came out
    // as a sheer wall (user 2026-09-26: "the terrain is extremely steep ...
    // there is a waterfall but it cuts through the terrain"). The fade is a
    // DISTANCE, whatever the posting.
    static constexpr float kEdgeFadeWorldM = 1500.0f;
    float edgeFadeCells() const {
        const float cellWorldM = float(mx_ / shrink_);
        return v2::maxf(kEdgeFadeCells, kEdgeFadeWorldM / v2::maxf(0.01f, cellWorldM));
    }
    int w_ = 0, h_ = 0;
    double mx_ = 1, my_ = 1;
    double originLon_ = 0, originLat_ = 0, stepLon_ = 1, stepLat_ = 1;
    float minM_ = 0, maxM_ = 0, datum_ = 0;
    float shrink_ = 1.0f, exag_ = 1.0f, baseM_ = 20.0f;
    bool ok_ = false;
    char err_[160] = {0};
};
