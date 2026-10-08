// ---------------------------------------------------------------------------
// framelows.h -- the 1% and 0.1% lows for the readout under the frame rate.
//
// (user 2026-10-07: "give me 1% lows and 0.1% lows underneath fps".)
//
// A RING OF THE LAST kN REAL FRAMES' PERIODS. A low is the mean of the slowest
// share of them, as a rate -- the definition the benchmark scripts use, so the
// number on the screen and the number in a report mean the same thing. 2,000
// frames is ~45 s at 45 real fps: enough that the 0.1% is two whole frames, and
// short enough that it follows where you are rather than the whole session.
// ---------------------------------------------------------------------------
#pragma once

#include <algorithm>
#include <array>
#include <functional>
#include <vector>

namespace v2 {

class FrameLows {
  public:
    static constexpr int kN = 2000;

    void push(float ms) {
        if (ms <= 0.0f || ms > 1000.0f) return;
        ms_[size_t(at_)] = ms;
        at_ = (at_ + 1) % kN;
        if (n_ < kN) ++n_;
    }

    // Frames a second at the slowest 1% and 0.1% of the window; 0 until the
    // window holds enough frames for that share to be at least one of them.
    void lows(float *low1, float *low01) const {
        *low1 = *low01 = 0.0f;
        if (n_ < 100) return;
        std::vector<float> v(ms_.begin(), ms_.begin() + n_);
        std::sort(v.begin(), v.end(), std::greater<float>());   // slowest first
        auto rate = [&](int k) {
            double sum = 0.0;
            for (int i = 0; i < k; ++i) sum += v[size_t(i)];
            return float(1000.0 * double(k) / sum);
        };
        *low1 = rate(std::max(1, n_ / 100));
        if (n_ >= 1000) *low01 = rate(std::max(1, n_ / 1000));
    }

  private:
    std::array<float, kN> ms_{};
    int n_ = 0, at_ = 0;
};

}  // namespace v2
