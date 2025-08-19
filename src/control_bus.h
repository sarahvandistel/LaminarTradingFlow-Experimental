#pragma once
#include <atomic>
#include <array>
#include <thread>
#include <type_traits>
#include <chrono>

// Lossless SPSC ring buffer with bounded back-pressure (spin-then-park).
template <typename T, size_t CapacityPow2>
class SpscRing {
    static_assert((CapacityPow2 & (CapacityPow2-1))==0, "Capacity must be power of two");
    static_assert(std::is_trivially_copyable_v<T>, "T must be trivially copyable");
public:
    SpscRing() : head_(0), tail_(0) {}

    void push(const T& v) noexcept {
        for (;;) {
            size_t h = head_.load(std::memory_order_relaxed);
            size_t t = tail_.load(std::memory_order_acquire);
            if (((h - t) & mask_) != mask_) {
                buf_[h & mask_] = v;
                head_.store(h + 1, std::memory_order_release);
                return;
            }
            for (int spins=0; spins<200; ++spins) {
                std::this_thread::yield();
                t = tail_.load(std::memory_order_acquire);
                if (((h - t) & mask_) != mask_) break;
            }
            if (((head_.load(std::memory_order_relaxed) - tail_.load(std::memory_order_acquire)) & mask_) == mask_)
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }

    bool pop(T& out) noexcept {
        size_t t = tail_.load(std::memory_order_relaxed);
        size_t h = head_.load(std::memory_order_acquire);
        if (t == h) return false;
        out = buf_[t & mask_];
        tail_.store(t + 1, std::memory_order_release);
        return true;
    }

    size_t size_approx() const noexcept {
        return head_.load(std::memory_order_acquire) - tail_.load(std::memory_order_acquire);
    }

private:
    static constexpr size_t mask_ = CapacityPow2 - 1;
    alignas(64) std::atomic<size_t> head_;
    alignas(64) std::atomic<size_t> tail_;
    alignas(64) std::array<T, CapacityPow2> buf_{};
};
