#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <array>
#include <type_traits>

// Single-producer, multi-consumer broadcast ring (lossy).
// Producer writes then publishes (release). Consumers poll with acquire.
// Slow consumers drop backlog automatically to stay current.
template <typename T, size_t CapacityPow2>
class BroadcastQueue {
    static_assert((CapacityPow2 & (CapacityPow2-1))==0, "Capacity must be power of two");
    static_assert(std::is_trivially_copyable_v<T>, "T must be trivially copyable");
    static constexpr size_t mask_ = CapacityPow2 - 1;
public:
    struct Cursor {
        size_t seq{0};
        alignas(64) char pad_[64 - sizeof(size_t)]{};
    };

    BroadcastQueue() : head_(0) {}

    // Producer: write, then publish (release).
    void push(const T& v) noexcept {
        size_t h = head_.load(std::memory_order_relaxed);
        buf_[h & mask_] = v;
        head_.store(h + 1, std::memory_order_release);
    }

    // Consumer: returns false if no new data.
    bool poll(Cursor& c, T& out) const noexcept {
        const size_t h = head_.load(std::memory_order_acquire);
        if (c.seq == h) return false;
        if ((h - c.seq) > CapacityPow2) c.seq = h - CapacityPow2; // drop backlog
        out = buf_[c.seq & mask_];
        ++c.seq;
        return true;
    }

    void jump_to_tip(Cursor& c) const noexcept {
        c.seq = head_.load(std::memory_order_acquire);
    }

    size_t size_approx() const noexcept {
        return head_.load(std::memory_order_acquire);
    }

private:
    alignas(64) mutable std::atomic<size_t> head_;
    alignas(64) std::array<T, CapacityPow2> buf_{};
    alignas(64) char pad_[64]{};
};
