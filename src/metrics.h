#pragma once
#include <array>
#include <cstdint>
#include <algorithm>
#include <cmath>

struct MicroHist {
    static constexpr uint32_t MAX_US = 5'000'000;
    static constexpr size_t   BINS   = 5001; // 0..5000us; >5000 saturates
    std::array<uint32_t, BINS> h{};

    inline void add(uint32_t us) {
        size_t b = (us < BINS) ? us : (BINS - 1);
        ++h[b];
    }
    inline uint32_t pct(double p) const {
        uint64_t tot = 0; for (auto v : h) tot += v; if (!tot) return 0;
        uint64_t target = (uint64_t)std::ceil(p * tot), acc = 0;
        for (size_t i = 0; i < BINS; ++i) { acc += h[i]; if (acc >= target) return (uint32_t)i; }
        return (uint32_t)BINS - 1;
    }
};

struct Metrics {
    MicroHist pretrade_guard_us;       // health checks + sizing
    MicroHist place_call_us;           // ib.placeLimit() call duration
    MicroHist ack_latency_us;          // submit -> first ACK
    MicroHist button_to_place_us;      // click -> place() returns
    MicroHist escalation_overshoot_us; // deadline overshoot at escalation
};
