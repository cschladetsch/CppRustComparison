#pragma once

#include <atomic>
#include <array>
#include <optional>
#include <cstddef>
#include <new>
#include <thread>
#include <vector>
#include <chrono>
#include <algorithm>
#include <numeric>

namespace lockfree {

//=============================================================================
// SPSC Ring Buffer - Single Producer, Single Consumer
// Uses acquire-release semantics for synchronization
//=============================================================================

template<typename T, size_t Capacity>
class SPSCRingBuffer {
    static_assert(Capacity > 0, "Capacity must be positive");
    static_assert((Capacity & (Capacity - 1)) == 0, "Capacity must be power of 2");

public:
    SPSCRingBuffer() : head_(0), tail_(0) {}

    // Non-copyable, non-movable
    SPSCRingBuffer(const SPSCRingBuffer&) = delete;
    SPSCRingBuffer& operator=(const SPSCRingBuffer&) = delete;

    // Producer: Push an element
    // Returns false if buffer is full
    [[nodiscard]] bool push(const T& item) {
        const size_t head = head_.load(std::memory_order_relaxed);
        const size_t next_head = (head + 1) & (Capacity - 1);

        if (next_head == tail_.load(std::memory_order_acquire)) {
            return false; // Full
        }

        buffer_[head] = item;
        head_.store(next_head, std::memory_order_release);
        return true;
    }

    [[nodiscard]] bool push(T&& item) {
        const size_t head = head_.load(std::memory_order_relaxed);
        const size_t next_head = (head + 1) & (Capacity - 1);

        if (next_head == tail_.load(std::memory_order_acquire)) {
            return false;
        }

        buffer_[head] = std::move(item);
        head_.store(next_head, std::memory_order_release);
        return true;
    }

    // Consumer: Pop an element
    [[nodiscard]] std::optional<T> pop() {
        const size_t tail = tail_.load(std::memory_order_relaxed);

        if (tail == head_.load(std::memory_order_acquire)) {
            return std::nullopt; // Empty
        }

        T item = std::move(buffer_[tail]);
        tail_.store((tail + 1) & (Capacity - 1), std::memory_order_release);
        return item;
    }

    [[nodiscard]] bool is_empty() const {
        return head_.load(std::memory_order_acquire) ==
               tail_.load(std::memory_order_acquire);
    }

    [[nodiscard]] size_t size() const {
        const size_t head = head_.load(std::memory_order_acquire);
        const size_t tail = tail_.load(std::memory_order_acquire);
        return (head - tail) & (Capacity - 1);
    }

    [[nodiscard]] static constexpr size_t capacity() { return Capacity - 1; }

private:
    // Cache line padding to prevent false sharing
    static constexpr size_t CacheLineSize = 64;

    alignas(CacheLineSize) std::atomic<size_t> head_;
    alignas(CacheLineSize) std::atomic<size_t> tail_;
    alignas(CacheLineSize) std::array<T, Capacity> buffer_;
};

//=============================================================================
// MPMC Ring Buffer - Multi Producer, Multi Consumer
// Uses CAS operations with proper memory ordering
//=============================================================================

template<typename T, size_t Capacity>
class MPMCRingBuffer {
    static_assert(Capacity > 0, "Capacity must be positive");
    static_assert((Capacity & (Capacity - 1)) == 0, "Capacity must be power of 2");

    struct Cell {
        std::atomic<size_t> sequence;
        T data;
    };

public:
    MPMCRingBuffer() : enqueue_pos_(0), dequeue_pos_(0) {
        for (size_t i = 0; i < Capacity; ++i) {
            cells_[i].sequence.store(i, std::memory_order_relaxed);
        }
    }

    MPMCRingBuffer(const MPMCRingBuffer&) = delete;
    MPMCRingBuffer& operator=(const MPMCRingBuffer&) = delete;

    [[nodiscard]] bool push(const T& item) {
        Cell* cell;
        size_t pos = enqueue_pos_.load(std::memory_order_relaxed);

        for (;;) {
            cell = &cells_[pos & (Capacity - 1)];
            size_t seq = cell->sequence.load(std::memory_order_acquire);
            intptr_t diff = static_cast<intptr_t>(seq) - static_cast<intptr_t>(pos);

            if (diff == 0) {
                if (enqueue_pos_.compare_exchange_weak(
                        pos, pos + 1, std::memory_order_relaxed)) {
                    break;
                }
            } else if (diff < 0) {
                return false; // Full
            } else {
                pos = enqueue_pos_.load(std::memory_order_relaxed);
            }
        }

        cell->data = item;
        cell->sequence.store(pos + 1, std::memory_order_release);
        return true;
    }

    [[nodiscard]] bool push(T&& item) {
        Cell* cell;
        size_t pos = enqueue_pos_.load(std::memory_order_relaxed);

        for (;;) {
            cell = &cells_[pos & (Capacity - 1)];
            size_t seq = cell->sequence.load(std::memory_order_acquire);
            intptr_t diff = static_cast<intptr_t>(seq) - static_cast<intptr_t>(pos);

            if (diff == 0) {
                if (enqueue_pos_.compare_exchange_weak(
                        pos, pos + 1, std::memory_order_relaxed)) {
                    break;
                }
            } else if (diff < 0) {
                return false;
            } else {
                pos = enqueue_pos_.load(std::memory_order_relaxed);
            }
        }

        cell->data = std::move(item);
        cell->sequence.store(pos + 1, std::memory_order_release);
        return true;
    }

    [[nodiscard]] std::optional<T> pop() {
        Cell* cell;
        size_t pos = dequeue_pos_.load(std::memory_order_relaxed);

        for (;;) {
            cell = &cells_[pos & (Capacity - 1)];
            size_t seq = cell->sequence.load(std::memory_order_acquire);
            intptr_t diff = static_cast<intptr_t>(seq) - static_cast<intptr_t>(pos + 1);

            if (diff == 0) {
                if (dequeue_pos_.compare_exchange_weak(
                        pos, pos + 1, std::memory_order_relaxed)) {
                    break;
                }
            } else if (diff < 0) {
                return std::nullopt; // Empty
            } else {
                pos = dequeue_pos_.load(std::memory_order_relaxed);
            }
        }

        T item = std::move(cell->data);
        cell->sequence.store(pos + Capacity, std::memory_order_release);
        return item;
    }

    [[nodiscard]] bool is_empty() const {
        size_t pos = dequeue_pos_.load(std::memory_order_relaxed);
        Cell* cell = &cells_[pos & (Capacity - 1)];
        size_t seq = cell->sequence.load(std::memory_order_acquire);
        return static_cast<intptr_t>(seq) - static_cast<intptr_t>(pos + 1) < 0;
    }

    [[nodiscard]] static constexpr size_t capacity() { return Capacity; }

private:
    static constexpr size_t CacheLineSize = 64;

    alignas(CacheLineSize) std::atomic<size_t> enqueue_pos_;
    alignas(CacheLineSize) std::atomic<size_t> dequeue_pos_;
    alignas(CacheLineSize) mutable std::array<Cell, Capacity> cells_;
};

//=============================================================================
// Bounded MPMC Queue - Alternative implementation using different algorithm
//=============================================================================

template<typename T, size_t Capacity>
class BoundedMPMCQueue {
    static_assert(Capacity > 0, "Capacity must be positive");

public:
    BoundedMPMCQueue() : head_(0), tail_(0) {
        for (size_t i = 0; i < Capacity; ++i) {
            slots_[i].turn.store(i, std::memory_order_relaxed);
        }
    }

    BoundedMPMCQueue(const BoundedMPMCQueue&) = delete;
    BoundedMPMCQueue& operator=(const BoundedMPMCQueue&) = delete;

    template<typename U>
    [[nodiscard]] bool try_push(U&& item) {
        size_t head = head_.load(std::memory_order_relaxed);

        for (;;) {
            Slot& slot = slots_[head % Capacity];
            size_t turn = slot.turn.load(std::memory_order_acquire);

            if (turn == head) {
                if (head_.compare_exchange_weak(
                        head, head + 1,
                        std::memory_order_relaxed,
                        std::memory_order_relaxed)) {
                    slot.data = std::forward<U>(item);
                    slot.turn.store(head + 1, std::memory_order_release);
                    return true;
                }
            } else if (turn < head) {
                return false; // Full
            } else {
                head = head_.load(std::memory_order_relaxed);
            }
        }
    }

    [[nodiscard]] std::optional<T> try_pop() {
        size_t tail = tail_.load(std::memory_order_relaxed);

        for (;;) {
            Slot& slot = slots_[tail % Capacity];
            size_t turn = slot.turn.load(std::memory_order_acquire);

            if (turn == tail + 1) {
                if (tail_.compare_exchange_weak(
                        tail, tail + 1,
                        std::memory_order_relaxed,
                        std::memory_order_relaxed)) {
                    T item = std::move(slot.data);
                    slot.turn.store(tail + Capacity + 1, std::memory_order_release);
                    return item;
                }
            } else if (turn < tail + 1) {
                return std::nullopt; // Empty
            } else {
                tail = tail_.load(std::memory_order_relaxed);
            }
        }
    }

    [[nodiscard]] static constexpr size_t capacity() { return Capacity; }

private:
    struct Slot {
        std::atomic<size_t> turn;
        T data;
    };

    static constexpr size_t CacheLineSize = 64;

    alignas(CacheLineSize) std::atomic<size_t> head_;
    alignas(CacheLineSize) std::atomic<size_t> tail_;
    std::array<Slot, Capacity> slots_;
};

//=============================================================================
// Latency Statistics
//=============================================================================

struct LatencyStats {
    double p50_ns;
    double p95_ns;
    double p99_ns;
    double mean_ns;
    double min_ns;
    double max_ns;
    size_t samples;

    static LatencyStats from_samples(std::vector<double>& samples) {
        if (samples.empty()) {
            return {0, 0, 0, 0, 0, 0, 0};
        }

        std::sort(samples.begin(), samples.end());
        size_t n = samples.size();

        double sum = std::accumulate(samples.begin(), samples.end(), 0.0);

        return LatencyStats{
            .p50_ns = samples[n * 50 / 100],
            .p95_ns = samples[n * 95 / 100],
            .p99_ns = samples[n * 99 / 100],
            .mean_ns = sum / n,
            .min_ns = samples.front(),
            .max_ns = samples.back(),
            .samples = n
        };
    }
};

} // namespace lockfree
