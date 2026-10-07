// ---------------------------------------------------------------------------
// skystars.h -- the real night sky (2026-10-06, user: "can you add stars to the
// night sky", "based off the real constellation").
//
// The Yale Bright Star Catalogue (render/starcatalog.h, baked by
// tools/stars_bake.py): every star the eye can see, to magnitude 6.5, at its
// J2000 place. The constellations are not drawn; they are simply where their
// stars are. Uploaded once as two buffers -- each star's direction on the
// celestial sphere and brightness, its colour -- sorted into a 1-degree grid of
// right ascension x declination so a sky pixel looks at its own cell and the
// eight round it (Sky.slang, starLight). The sky turns with the game's day:
// see Sky.slang for the frame.
// ---------------------------------------------------------------------------
#pragma once

#include "Core/API/Device.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "render/starcatalog.h"

namespace v2 {

class SkyStars {
  public:
    static constexpr int kRaCells = 360, kDecCells = 180;

    bool ready() const { return dir_ != nullptr; }
    const Falcor::ref<Falcor::Buffer> &dir() const { return dir_; }
    const Falcor::ref<Falcor::Buffer> &colour() const { return colour_; }
    const Falcor::ref<Falcor::Buffer> &cells() const { return cells_; }

    void init(const Falcor::ref<Falcor::Device> &device) {
        struct Star {
            float x, y, z, flux;
            float r, g, b, pad;
            int cell;
        };
        std::vector<Star> s;
        s.reserve(size_t(kCatalogStars));
        for (int i = 0; i < kCatalogStars; ++i) {
            const CatalogStar &c = kCatalog[i];
            Star t{};
            t.x = std::cos(c.dec) * std::cos(c.ra);
            t.y = std::cos(c.dec) * std::sin(c.ra);
            t.z = std::sin(c.dec);
            // BRIGHTNESS, COMPRESSED: the flux ratio across the naked-eye sky is
            // a thousand to one, which a tone curve turns into a dozen stars;
            // the eye sees far more than that. Flux^0.66 keeps the faint ones
            // and still lets Sirius and Betelgeuse stand out.
            t.flux = std::pow(std::pow(10.0f, -0.4f * c.mag), 0.66f);
            // COLOUR from B-V (Ballesteros' temperature, then a blackbody fit),
            // kept pale: a star's colour is a hint, not a paint
            const float bv = std::clamp(c.bv, -0.4f, 2.0f);
            const float T = 4600.0f * (1.0f / (0.92f * bv + 1.7f) + 1.0f / (0.92f * bv + 0.62f));
            float r, g, b;
            blackbody(T, r, g, b);
            const float l = 0.2126f * r + 0.7152f * g + 0.0722f * b;
            t.r = 0.45f + 0.55f * r / l, t.g = 0.45f + 0.55f * g / l, t.b = 0.45f + 0.55f * b / l;
            float raDeg = c.ra * 57.2957795f;
            raDeg -= 360.0f * std::floor(raDeg / 360.0f);
            const int ci = std::min(int(raDeg), kRaCells - 1);
            const int cj = std::clamp(int(c.dec * 57.2957795f + 90.0f), 0, kDecCells - 1);
            t.cell = cj * kRaCells + ci;
            s.push_back(t);
        }
        std::stable_sort(s.begin(), s.end(), [](const Star &a, const Star &b) { return a.cell < b.cell; });
        std::vector<float> dir(s.size() * 4), col(s.size() * 4);
        std::vector<uint32_t> cells(size_t(kRaCells) * kDecCells * 2, 0u);
        for (size_t i = 0; i < s.size(); ++i) {
            dir[i * 4 + 0] = s[i].x, dir[i * 4 + 1] = s[i].y, dir[i * 4 + 2] = s[i].z, dir[i * 4 + 3] = s[i].flux;
            col[i * 4 + 0] = s[i].r, col[i * 4 + 1] = s[i].g, col[i * 4 + 2] = s[i].b, col[i * 4 + 3] = 0.0f;
            uint32_t *c = &cells[size_t(s[i].cell) * 2];
            if (c[1] == 0u) c[0] = uint32_t(i);
            ++c[1];
        }
        using Falcor::ResourceBindFlags;
        dir_ = device->createStructuredBuffer(16u, uint32_t(s.size()), ResourceBindFlags::ShaderResource,
                                              Falcor::MemoryType::DeviceLocal, dir.data());
        colour_ = device->createStructuredBuffer(16u, uint32_t(s.size()), ResourceBindFlags::ShaderResource,
                                                 Falcor::MemoryType::DeviceLocal, col.data());
        cells_ = device->createStructuredBuffer(8u, uint32_t(kRaCells * kDecCells), ResourceBindFlags::ShaderResource,
                                                Falcor::MemoryType::DeviceLocal, cells.data());
    }

  private:
    // a blackbody's colour at temperature T, roughly (Tanner Helland's fit), 0..1
    static void blackbody(float T, float &r, float &g, float &b) {
        const float t = T / 100.0f;
        r = t <= 66.0f ? 1.0f : std::clamp(1.2929362f * std::pow(t - 60.0f, -0.1332048f), 0.0f, 1.0f);
        g = t <= 66.0f ? std::clamp(0.3900816f * std::log(t) - 0.6318414f, 0.0f, 1.0f)
                       : std::clamp(1.1298909f * std::pow(t - 60.0f, -0.0755148f), 0.0f, 1.0f);
        b = t >= 66.0f ? 1.0f : (t <= 19.0f ? 0.0f : std::clamp(0.5432068f * std::log(t - 10.0f) - 1.1962541f, 0.0f, 1.0f));
        r = std::max(r, 0.05f), g = std::max(g, 0.05f), b = std::max(b, 0.05f);
    }

    Falcor::ref<Falcor::Buffer> dir_, colour_, cells_;
};

}  // namespace v2
