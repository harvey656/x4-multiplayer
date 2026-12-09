#pragma once
#include <array>
#include <atomic>
#include <cstddef>
#include <optional>

namespace x4mp {

// Lock-free single-producer/single-consumer ring. N must be a power of two.
template <typename T, std::size_t N>
class SpscRing {
    static_assert((N & (N - 1)) == 0 && N >= 2, "N must be a power of two");
public:
    bool push(const T& v) {
        const auto h = head_.load(std::memory_order_relaxed);
        if (h - tail_.load(std::memory_order_acquire) == N) return false;  // full
        buf_[h & (N - 1)] = v;
        head_.store(h + 1, std::memory_order_release);
        return true;
    }
    std::optional<T> pop() {
        const auto t = tail_.load(std::memory_order_relaxed);
        if (t == head_.load(std::memory_order_acquire)) return std::nullopt;
        T v = buf_[t & (N - 1)];
        tail_.store(t + 1, std::memory_order_release);
        return v;
    }
private:
    alignas(64) std::atomic<std::size_t> head_{0};
    alignas(64) std::atomic<std::size_t> tail_{0};
    std::array<T, N> buf_{};
};

}  // namespace x4mp
