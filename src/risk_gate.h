#pragma once
#include <chrono>
#include <algorithm>

class RiskGate {
public:
    using Clock = std::chrono::steady_clock;

    RiskGate(int maxOrdersPerWindow = 12, int windowSeconds = 60) {
        set_window(maxOrdersPerWindow, windowSeconds);
    }

    void set_window(int maxOrdersPerWindow, int windowSeconds) {
        maxOrders_ = std::max(1, maxOrdersPerWindow);
        windowSec_ = std::max(1, windowSeconds);
        cap_ = double(maxOrders_);
        ratePerSec_ = cap_ / double(windowSec_);
        tokens_ = cap_;
        last_ = Clock::now();
    }

    bool try_admit() {
        auto now = Clock::now();
        double dt = std::chrono::duration<double>(now - last_).count();
        last_ = now;
        tokens_ = std::min(cap_, tokens_ + ratePerSec_ * dt);
        if (tokens_ >= 1.0) { tokens_ -= 1.0; return true; }
        return false;
    }

    int    maxOrdersPerWindow() const { return maxOrders_; }
    int    windowSeconds()       const { return windowSec_; }
    double tokens()              const { return tokens_; }

private:
    int maxOrders_{12};
    int windowSec_{60};
    double cap_{12.0};
    double ratePerSec_{0.2};
    double tokens_{12.0};
    Clock::time_point last_{Clock::now()};
};
