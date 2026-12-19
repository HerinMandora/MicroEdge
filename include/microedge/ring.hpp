#pragma once
#include <array>
#include <atomic>
#include <cstddef>
#include <type_traits>
#include <utility>
namespace edge {
template <class T, std::size_t N> class Ring {
    static_assert(N >= 2 && (N & (N - 1)) == 0);
    static_assert(std::is_nothrow_move_assignable_v<T>);
    std::array<T, N> slots{};
    alignas(64) std::atomic<std::size_t> head{};
    alignas(64) std::atomic<std::size_t> tail{};

  public:
    bool push(T &&item) {
        auto h = head.load(std::memory_order_relaxed);
        if (h - tail.load(std::memory_order_acquire) == N)
            return false;
        slots[h & (N - 1)] = std::move(item);
        head.store(h + 1, std::memory_order_release);
        return true;
    }
    bool pop(T &item) {
        auto t = tail.load(std::memory_order_relaxed);
        if (t == head.load(std::memory_order_acquire))
            return false;
        item = std::move(slots[t & (N - 1)]);
        tail.store(t + 1, std::memory_order_release);
        return true;
    }
    // Called only by the consumer. The producer can advance during this read.
    std::size_t occupancy() const {
        auto t = tail.load(std::memory_order_relaxed);
        return head.load(std::memory_order_acquire) - t;
    }
};
} // namespace edge
