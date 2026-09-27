// rockybridge.cpp -- see rockybridge.h. Built against Rocky; the only file in
// this engine that includes a Rocky header.
#define ROCKYBRIDGE_BUILD
#include "rockybridge.h"

#include <rocky/rocky.h>
#include <nlohmann/json.hpp>
#include <rocky/GDAL.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <limits>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

using namespace ROCKY_NAMESPACE;

namespace {

// GDAL/OGR registration lives in Rocky's context, so one must exist before
// any layer opens. One for the process: GDAL's registry is global anyway.
ContextSingleton &context() {
    static ContextSingleton ctx = ContextFactory::create();
    return ctx;
}

std::string localSRS(double lat0, double lon0) {
    char def[256];
    std::snprintf(def, sizeof def,
                  "+proj=tmerc +lat_0=%.10f +lon_0=%.10f +k=1 +x_0=0 +y_0=0 +datum=WGS84 +units=m +no_defs",
                  lat0, lon0);
    return def;
}

// Samples are handed out in square BLOCKS, not rows. Rocky's session keeps
// one tile warm; a row across a wide grid would leave that tile on every
// step and fetch it again on the way back.
constexpr int kBlock = 128;

struct Block { int i0, j0, i1, j1; };

std::vector<Block> blocks(int nx, int nz) {
    std::vector<Block> out;
    for (int j = 0; j < nz; j += kBlock)
        for (int i = 0; i < nx; i += kBlock)
            out.push_back({i, j, std::min(nx, i + kBlock), std::min(nz, j + kBlock)});
    return out;
}

template <class F>
void parallel(size_t n, F &&fn) {
    const unsigned nt = std::max(1u, std::min(16u, std::thread::hardware_concurrency()));
    std::atomic<size_t> next{0};
    std::vector<std::thread> pool;
    for (unsigned t = 0; t < nt; ++t)
        pool.emplace_back([&]() {
            for (size_t k = next.fetch_add(1); k < n; k = next.fetch_add(1)) fn(k);
        });
    for (auto &t : pool) t.join();
}

}  // namespace

struct rb_map {
    Map::Ptr map;
    IOOptions io;
    std::vector<ElevationLayer::Ptr> elev;   // TOP FIRST
    std::vector<ImageLayer::Ptr> img;        // TOP FIRST
    std::vector<std::shared_ptr<ElevationSampler>> samplers;
};

extern "C" {

rb_map *rb_open(const char *path, char *err, int errLen) {
    auto fail = [&](const std::string &why) -> rb_map * {
        if (err && errLen > 0) std::snprintf(err, size_t(errLen), "%s", why.c_str());
        return nullptr;
    };
    (void)context();
    if (std::getenv("RB_DEBUG")) Log()->set_level(spdlog::level::debug);
    std::ifstream f(path, std::ios::binary);
    if (!f) return fail(std::string("cannot open ") + path);
    std::stringstream ss;
    ss << f.rdbuf();
    auto m = std::make_unique<rb_map>();
    m->map = Map::create();
    // Relative URIs in the map (a GeoTIFF beside it) resolve from the file.
    m->io = IOOptions().from(path);
    // A DOWNLOADED TILE NEEDS A DECODER, and Rocky's core has none: its VSG
    // renderer installs one, and nothing here runs that renderer ("Services.
    // readImageFromStream is not implemented" -- every TMS tile failed while
    // the local GeoTIFFs, which GDAL reads directly, worked). This is the same
    // decoder the renderer's GDAL reader uses, GDAL_detail::readImage, picked by the
    // content type or failing that by the stream's first bytes.
    m->io.services().readImageFromStream = [](std::istream &in, std::string type,
                                              const IOOptions &) -> Result<std::shared_ptr<Image>> {
        std::string data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        auto has = [&](const char *s) { return type.find(s) != std::string::npos; };
        std::string driver = has("png") ? "png" : has("jpeg") || has("jpg") ? "jpeg" : has("tif") ? "gtiff" : has("webp") ? "webp" : "";
        if (driver.empty() && data.size() > 4) {
            const auto *b = reinterpret_cast<const unsigned char *>(data.data());
            driver = (b[0] == 0x89 && b[1] == 'P') ? "png"
                     : (b[0] == 0xFF && b[1] == 0xD8) ? "jpeg"
                     : ((b[0] == 'I' && b[1] == 'I') || (b[0] == 'M' && b[1] == 'M')) ? "gtiff"
                     : (b[0] == 'R' && b[1] == 'I') ? "webp" : "";
        }
        if (driver.empty()) return Failure(Failure::ServiceUnavailable, "no decoder for \"" + type + "\"");
        auto img = GDAL_detail::readImage(reinterpret_cast<unsigned char *>(data.data()), data.size(), driver);
        // ROW 0 IS SOUTH in a Rocky image (its GDAL layer writes every tile
        // to tileSize - row - 1); readImage hands rows back top first. Left
        // unflipped, every 256 px tile was upside down in place -- the
        // 20 km preview came out as bands that did not meet -- and so was
        // every ReadyMap elevation tile, which decodes through here too.
        if (img.ok() && img.value()) img.value()->flipVerticalInPlace();
        return img;
    };
    // A map FILE wraps the map in {"map": {...}}; Map::from_json wants the
    // inner object -- unwrapped the way rocky's own MapNode does it.
    std::string text = ss.str();
    try {
        const auto j = nlohmann::json::parse(text);
        if (j.contains("map")) text = j.at("map").dump();
    } catch (const std::exception &e) {
        return fail(std::string("map json: ") + e.what());
    }
    auto r = m->map->from_json(text, m->io);
    if (!r.ok()) return fail("map: " + r.error().message);
    (void)m->map->openAllLayers(m->io);
    auto elev = m->map->layers<ElevationLayer>();
    auto img = m->map->layers<ImageLayer>();
    for (auto it = elev.rbegin(); it != elev.rend(); ++it) {
        if ((*it)->status().ok()) {
            m->elev.push_back(*it);
            auto s = std::make_shared<ElevationSampler>();
            s->layer = *it;
            s->cache = std::make_shared<detail::LRUCache<TileKey, Result<GeoImage>>>(256);
            m->samplers.push_back(s);
        } else {
            std::fprintf(stderr, "rockybridge: elevation layer '%s' did not open: %s\n",
                         (*it)->name.c_str(), (*it)->status().error().message.c_str());
        }
    }
    for (auto it = img.rbegin(); it != img.rend(); ++it) {
        if ((*it)->status().ok()) m->img.push_back(*it);
        else
            std::fprintf(stderr, "rockybridge: imagery layer '%s' did not open: %s\n",
                         (*it)->name.c_str(), (*it)->status().error().message.c_str());
    }
    if (m->elev.empty() && m->img.empty()) return fail("no layer in the map opened");
    return m.release();
}

void rb_close(rb_map *m) { delete m; }

void rb_layers(const rb_map *m, int *e, int *i) {
    if (e) *e = m ? int(m->elev.size()) : 0;
    if (i) *i = m ? int(m->img.size()) : 0;
}

const char *rb_layer_name(const rb_map *m, int kind, int i) {
    if (!m) return "";
    if (kind == 0 && i >= 0 && i < int(m->elev.size())) return m->elev[size_t(i)]->name.c_str();
    if (kind == 1 && i >= 0 && i < int(m->img.size())) return m->img[size_t(i)]->name.c_str();
    return "";
}

int64_t rb_heights(rb_map *m, double lat0, double lon0, double x0, double z0, int nx, int nz, double step,
                   float *out) {
    if (!m || nx <= 0 || nz <= 0) return 0;
    const float nan = std::numeric_limits<float>::quiet_NaN();
    std::fill(out, out + size_t(nx) * size_t(nz), nan);
    const SRS local(localSRS(lat0, lon0));
    if (!local.valid()) return 0;
    const auto bl = blocks(nx, nz);
    std::atomic<int64_t> got{0};
    parallel(bl.size(), [&](size_t k) {
        const Block &b = bl[k];
        std::vector<glm::dvec3> pts;
        std::vector<size_t> idx;
        for (size_t L = 0; L < m->samplers.size(); ++L) {
            pts.clear();
            idx.clear();
            for (int j = b.j0; j < b.j1; ++j)
                for (int i = b.i0; i < b.i1; ++i) {
                    const size_t o = size_t(j) * size_t(nx) + size_t(i);
                    if (!std::isnan(out[o])) continue;   // a layer above already answered
                    // The plane's y is NORTH; the engine's z is SOUTH.
                    pts.emplace_back(x0 + i * step, -(z0 + j * step), 0.0);
                    idx.push_back(o);
                }
            if (pts.empty()) break;
            auto sesh = m->samplers[L]->session(m->io);
            sesh.srs = local;
            sesh.resolution = Distance(step, Units::METERS);
            sesh.referenceLatitude = Angle(lat0, Units::DEGREES);
            // z STARTS AT ZERO. The points go through a full 3D transform on the
            // way in and out, and for a layer on a local datum (swissALTI3D is
            // CH1903+ on the Bessel ellipsoid) a NO_DATA height of -3.4e38 was
            // taken for a real one and threw x and y sixty kilometres off.
            //
            // ONE MISSING POINT FAILS THE WHOLE RANGE: clampRange returns false
            // the first time a point has no data, part-way through and before
            // transforming back. So the block is tried whole -- the fast case,
            // a block entirely inside the layer -- and only when that fails is
            // it redone one point at a time, which is what a block straddling
            // a local survey's edge needs.
            std::vector<glm::dvec3> whole(pts);
            for (auto &p : whole) p.z = 0.0;
            std::vector<uint8_t> ok(pts.size(), 0);
            if (sesh.clampRange(whole.begin(), whole.end())) {
                std::fill(ok.begin(), ok.end(), 1);
                pts.swap(whole);
            } else {
                for (size_t q = 0; q < pts.size(); ++q) {
                    glm::dvec3 one[1] = {glm::dvec3(pts[q].x, pts[q].y, 0.0)};
                    if (sesh.clampRange(one, one + 1)) { pts[q] = one[0]; ok[q] = 1; }
                }
            }
            if (k == 0 && std::getenv("RB_DEBUG"))
                std::fprintf(stderr, "rockybridge: layer %zu '%s' block 0: %zu of %zu points, first z %g\n", L,
                             m->elev[L]->name.c_str(), size_t(std::count(ok.begin(), ok.end(), 1)), pts.size(), pts[0].z);
            for (size_t q = 0; q < pts.size(); ++q) {
                if (!ok[q]) continue;
                const double h = pts[q].z;
                if (h == double(NO_DATA_VALUE) || !std::isfinite(h) || h < -12000.0 || h > 9000.0) continue;
                out[idx[q]] = float(h);
                ++got;
            }
        }
    });
    return got.load();
}

int64_t rb_colours(rb_map *m, double lat0, double lon0, double x0, double z0, int nx, int nz, double step,
                   uint8_t *out) {
    if (!m || nx <= 0 || nz <= 0) return 0;
    std::memset(out, 0, size_t(nx) * size_t(nz) * 3);
    std::vector<uint8_t> have(size_t(nx) * size_t(nz), 0);
    const SRS local(localSRS(lat0, lon0));
    if (!local.valid()) return 0;
    std::atomic<int64_t> got{0};
    for (const auto &layer : m->img) {
        const Profile &prof = layer->profile;
        const SRS &lsrs = prof.srs();
        const double r = lsrs.transformDistance(Distance(step, Units::METERS), lsrs.units(), Angle(lat0, Units::DEGREES));
        const unsigned level = prof.levelOfDetailForHorizResolution(r, int(layer->tileSize.value()));
        const auto nt = prof.numTiles(level);
        const auto ext = prof.extent();
        std::mutex mu;
        std::map<std::pair<unsigned, unsigned>, std::shared_ptr<Result<GeoImage>>> tiles;
        auto tileFor = [&](unsigned tx, unsigned ty) {
            {
                std::lock_guard<std::mutex> g(mu);
                auto it = tiles.find({tx, ty});
                if (it != tiles.end()) return it->second;
            }
            TileKey key = layer->bestAvailableTileKey(TileKey(level, tx, ty, prof));
            auto res = std::make_shared<Result<GeoImage>>(
                key.valid() ? layer->createTile(key, m->io) : Result<GeoImage>(Failure(Failure::ResourceUnavailable)));
            std::lock_guard<std::mutex> g(mu);
            tiles[{tx, ty}] = res;
            return res;
        };
        const auto bl = blocks(nx, nz);
        parallel(bl.size(), [&](size_t k) {
            const Block &b = bl[k];
            auto xf = local.to(lsrs);
            for (int j = b.j0; j < b.j1; ++j)
                for (int i = b.i0; i < b.i1; ++i) {
                    const size_t o = size_t(j) * size_t(nx) + size_t(i);
                    if (have[o]) continue;
                    glm::dvec3 p(x0 + i * step, -(z0 + j * step), 0.0), q;
                    if (!xf(p, q)) continue;
                    const double rx = (q.x - ext.xmin()) / ext.width(), ry = (q.y - ext.ymin()) / ext.height();
                    if (rx < 0 || rx >= 1 || ry < 0 || ry >= 1) continue;
                    const unsigned tx = std::min(unsigned(rx * nt.x), nt.x - 1u);
                    const unsigned ty = std::min(unsigned((1.0 - ry) * nt.y), nt.y - 1u);
                    auto t = tileFor(tx, ty);
                    if (!t->ok()) continue;
                    auto px = t->value().read(q.x, q.y);
                    if (!px.ok()) continue;
                    const auto &c = px.value();
                    if (c.a <= 0.0f) continue;
                    auto to8 = [](float v) { return uint8_t(std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f)); };
                    out[o * 3] = to8(c.r);
                    out[o * 3 + 1] = to8(c.g);
                    out[o * 3 + 2] = to8(c.b);
                    have[o] = 1;
                    ++got;
                }
        });
    }
    return got.load();
}

int rb_to_lonlat(double lat0, double lon0, double x, double z, double *lon, double *lat) {
    const SRS local(localSRS(lat0, lon0));
    auto xf = local.to(SRS::WGS84);
    glm::dvec3 q;
    if (!xf(glm::dvec3(x, -z, 0.0), q)) return 0;
    if (lon) *lon = q.x;
    if (lat) *lat = q.y;
    return 1;
}

}  // extern "C"
