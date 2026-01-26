#include "ringbuffer.hpp"
#include <cassert>
#include <iostream>
#include <thread>
#include <vector>
#include <atomic>

using namespace lockfree;

void test_spsc_basic() {
    std::cout << "Testing SPSC basic operations..." << std::endl;

    SPSCRingBuffer<int, 8> buffer;

    assert(buffer.is_empty());
    assert(buffer.size() == 0);

    // Push elements
    for (int i = 0; i < 7; ++i) {
        assert(buffer.push(i));
    }

    assert(buffer.size() == 7);
    assert(!buffer.is_empty());

    // Buffer should be full
    assert(!buffer.push(100));

    // Pop elements
    for (int i = 0; i < 7; ++i) {
        auto val = buffer.pop();
        assert(val.has_value());
        assert(*val == i);
    }

    assert(buffer.is_empty());
    assert(!buffer.pop().has_value());

    std::cout << "  SPSC basic: PASS" << std::endl;
}

void test_spsc_threaded() {
    std::cout << "Testing SPSC threaded operations..." << std::endl;

    SPSCRingBuffer<uint64_t, 1024> buffer;
    constexpr uint64_t num_items = 100000;
    std::atomic<bool> producer_done{false};

    std::thread producer([&]() {
        for (uint64_t i = 0; i < num_items; ++i) {
            while (!buffer.push(i)) {
                std::this_thread::yield();
            }
        }
        producer_done.store(true, std::memory_order_release);
    });

    std::vector<uint64_t> consumed;
    consumed.reserve(num_items);

    while (!producer_done.load(std::memory_order_acquire) || !buffer.is_empty()) {
        if (auto val = buffer.pop()) {
            consumed.push_back(*val);
        }
    }

    producer.join();

    assert(consumed.size() == num_items);
    for (uint64_t i = 0; i < num_items; ++i) {
        assert(consumed[i] == i);
    }

    std::cout << "  SPSC threaded: PASS" << std::endl;
}

void test_mpmc_basic() {
    std::cout << "Testing MPMC basic operations..." << std::endl;

    MPMCRingBuffer<int, 8> buffer;

    // Push elements
    for (int i = 0; i < 7; ++i) {
        assert(buffer.push(i));
    }

    // Pop elements
    for (int i = 0; i < 7; ++i) {
        auto val = buffer.pop();
        assert(val.has_value());
        assert(*val == i);
    }

    assert(!buffer.pop().has_value());

    std::cout << "  MPMC basic: PASS" << std::endl;
}

void test_mpmc_threaded() {
    std::cout << "Testing MPMC threaded operations..." << std::endl;

    MPMCRingBuffer<uint64_t, 1024> buffer;
    constexpr int num_producers = 4;
    constexpr int num_consumers = 4;
    constexpr uint64_t items_per_producer = 10000;

    std::atomic<uint64_t> produced{0};
    std::atomic<uint64_t> consumed{0};
    std::atomic<bool> done{false};

    std::vector<std::thread> producers;
    std::vector<std::thread> consumers;

    for (int p = 0; p < num_producers; ++p) {
        producers.emplace_back([&, p]() {
            for (uint64_t i = 0; i < items_per_producer; ++i) {
                uint64_t value = p * items_per_producer + i;
                while (!buffer.push(value)) {
                    std::this_thread::yield();
                }
                produced.fetch_add(1, std::memory_order_relaxed);
            }
        });
    }

    for (int c = 0; c < num_consumers; ++c) {
        consumers.emplace_back([&]() {
            while (!done.load(std::memory_order_acquire) ||
                   consumed.load(std::memory_order_relaxed) <
                   num_producers * items_per_producer) {
                if (buffer.pop().has_value()) {
                    consumed.fetch_add(1, std::memory_order_relaxed);
                } else {
                    std::this_thread::yield();
                }
            }
        });
    }

    for (auto& t : producers) {
        t.join();
    }

    // Signal consumers that producers are done
    done.store(true, std::memory_order_release);

    for (auto& t : consumers) {
        t.join();
    }

    assert(produced.load() == num_producers * items_per_producer);
    assert(consumed.load() == num_producers * items_per_producer);

    std::cout << "  MPMC threaded: PASS" << std::endl;
}

void test_bounded_mpmc_basic() {
    std::cout << "Testing BoundedMPMCQueue basic operations..." << std::endl;

    BoundedMPMCQueue<int, 8> queue;

    for (int i = 0; i < 7; ++i) {
        assert(queue.try_push(i));
    }

    for (int i = 0; i < 7; ++i) {
        auto val = queue.try_pop();
        assert(val.has_value());
        assert(*val == i);
    }

    assert(!queue.try_pop().has_value());

    std::cout << "  BoundedMPMCQueue basic: PASS" << std::endl;
}

void test_move_semantics() {
    std::cout << "Testing move semantics..." << std::endl;

    SPSCRingBuffer<std::unique_ptr<int>, 8> buffer;

    buffer.push(std::make_unique<int>(42));

    auto val = buffer.pop();
    assert(val.has_value());
    assert(**val == 42);

    std::cout << "  Move semantics: PASS" << std::endl;
}

int main() {
    std::cout << "=== Lock-Free Ring Buffer Tests ===" << std::endl;

    test_spsc_basic();
    test_spsc_threaded();
    test_mpmc_basic();
    test_mpmc_threaded();
    test_bounded_mpmc_basic();
    test_move_semantics();

    std::cout << "\n=== All tests passed! ===" << std::endl;
    return 0;
}
