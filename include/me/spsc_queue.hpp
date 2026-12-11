#pragma once

#include <atomic>
#include <bit>
#include <cstddef>
#include <stdexcept>
#include <vector>

namespace me {

// Bounded lock-free queue for exactly one producer and one consumer thread.
template <class T>
class SpscQueue {
public:
    explicit SpscQueue(std::size_t capacity) : slots_(capacity), mask_(capacity - 1) {
        if (!std::has_single_bit(capacity))
            throw std::invalid_argument("capacity must be a power of two");
    }

    bool try_push(const T& value) {
        const auto tail = tail_.load(std::memory_order_relaxed);
        if (tail - cached_head_ == slots_.size()) {
            cached_head_ = head_.load(std::memory_order_acquire);
            if (tail - cached_head_ == slots_.size()) return false;
        }
        slots_[tail & mask_] = value;
        tail_.store(tail + 1, std::memory_order_release);
        return true;
    }

    bool try_pop(T& out) {
        const auto head = head_.load(std::memory_order_relaxed);
        if (head == cached_tail_) {
            cached_tail_ = tail_.load(std::memory_order_acquire);
            if (head == cached_tail_) return false;
        }
        out = slots_[head & mask_];
        head_.store(head + 1, std::memory_order_release);
        return true;
    }

private:
    // 128 bytes covers the cache line on Apple Silicon and x86 prefetch pairs.
    static constexpr std::size_t kLine = 128;

    std::vector<T> slots_;
    std::size_t mask_;
    alignas(kLine) std::atomic<std::size_t> head_{0};  // written by the consumer
    alignas(kLine) std::size_t cached_tail_ = 0;       // consumer only
    alignas(kLine) std::atomic<std::size_t> tail_{0};  // written by the producer
    alignas(kLine) std::size_t cached_head_ = 0;       // producer only
};

}  // namespace me
