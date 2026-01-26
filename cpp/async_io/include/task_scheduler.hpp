#pragma once

#include <coroutine>
#include <queue>
#include <mutex>
#include <condition_variable>
#include <thread>
#include <atomic>
#include <vector>
#include <functional>
#include <memory>
#include <chrono>

namespace async {

//=============================================================================
// WorkStealingScheduler - Multi-threaded work-stealing scheduler
//=============================================================================

class WorkStealingScheduler {
public:
    explicit WorkStealingScheduler(size_t num_threads = std::thread::hardware_concurrency());
    ~WorkStealingScheduler();

    WorkStealingScheduler(const WorkStealingScheduler&) = delete;
    WorkStealingScheduler& operator=(const WorkStealingScheduler&) = delete;

    // Schedule work
    void schedule(std::coroutine_handle<> handle);
    void schedule(std::function<void()> work);

    // Run until all work is complete
    void run_until_complete();

    // Metrics
    struct Metrics {
        std::atomic<uint64_t> tasks_executed{0};
        std::atomic<uint64_t> tasks_stolen{0};
        std::atomic<uint64_t> steals_attempted{0};
    };

    const Metrics& metrics() const { return metrics_; }

private:
    // Per-thread work queue
    struct WorkQueue {
        std::queue<std::function<void()>> tasks;
        std::mutex mutex;

        void push(std::function<void()> work) {
            std::lock_guard lock(mutex);
            tasks.push(std::move(work));
        }

        std::optional<std::function<void()>> try_pop() {
            std::lock_guard lock(mutex);
            if (tasks.empty()) return std::nullopt;
            auto work = std::move(tasks.front());
            tasks.pop();
            return work;
        }

        std::optional<std::function<void()>> try_steal() {
            std::lock_guard lock(mutex);
            if (tasks.empty()) return std::nullopt;
            auto work = std::move(tasks.front());
            tasks.pop();
            return work;
        }

        bool empty() const {
            std::lock_guard lock(mutex);
            return tasks.empty();
        }
    };

    void worker_loop(size_t id);
    bool try_steal(size_t thief_id);

    std::vector<std::thread> workers_;
    std::vector<std::unique_ptr<WorkQueue>> queues_;
    std::atomic<size_t> next_queue_{0};
    std::atomic<bool> stop_{false};
    std::atomic<size_t> active_tasks_{0};
    std::mutex completion_mutex_;
    std::condition_variable completion_cv_;
    Metrics metrics_;
};

//=============================================================================
// SimpleScheduler - Single-threaded scheduler for benchmarking
//=============================================================================

class SimpleScheduler {
public:
    void schedule(std::coroutine_handle<> handle) {
        ready_.push(handle);
    }

    void run() {
        while (!ready_.empty()) {
            auto h = ready_.front();
            ready_.pop();
            if (!h.done()) {
                h.resume();
            }
        }
    }

    bool empty() const { return ready_.empty(); }

private:
    std::queue<std::coroutine_handle<>> ready_;
};

//=============================================================================
// TimerQueue - Scheduling delayed tasks
//=============================================================================

class TimerQueue {
public:
    using TimePoint = std::chrono::steady_clock::time_point;

    void schedule_at(TimePoint when, std::coroutine_handle<> handle) {
        std::lock_guard lock(mutex_);
        timers_.push({when, handle});
    }

    void schedule_after(std::chrono::milliseconds delay, std::coroutine_handle<> handle) {
        schedule_at(std::chrono::steady_clock::now() + delay, handle);
    }

    // Returns handles that are ready to run
    std::vector<std::coroutine_handle<>> get_ready() {
        std::vector<std::coroutine_handle<>> ready;
        auto now = std::chrono::steady_clock::now();

        std::lock_guard lock(mutex_);
        while (!timers_.empty() && timers_.top().when <= now) {
            ready.push_back(timers_.top().handle);
            timers_.pop();
        }

        return ready;
    }

    std::optional<TimePoint> next_deadline() const {
        std::lock_guard lock(mutex_);
        if (timers_.empty()) return std::nullopt;
        return timers_.top().when;
    }

    bool empty() const {
        std::lock_guard lock(mutex_);
        return timers_.empty();
    }

private:
    struct Timer {
        TimePoint when;
        std::coroutine_handle<> handle;

        bool operator>(const Timer& other) const {
            return when > other.when;
        }
    };

    std::priority_queue<Timer, std::vector<Timer>, std::greater<>> timers_;
    mutable std::mutex mutex_;
};

//=============================================================================
// IoContext - Combines scheduling and I/O
//=============================================================================

class IoContext {
public:
    explicit IoContext(size_t num_threads = 1);
    ~IoContext();

    // Schedule a coroutine
    void spawn(std::coroutine_handle<> handle);

    // Schedule after delay
    void spawn_after(std::chrono::milliseconds delay, std::coroutine_handle<> handle);

    // Run the event loop
    void run();

    // Stop the event loop
    void stop();

    // Get metrics
    struct Metrics {
        std::atomic<uint64_t> tasks_completed{0};
        std::atomic<uint64_t> timers_fired{0};
        std::chrono::nanoseconds total_idle_time{0};
    };

    const Metrics& metrics() const { return metrics_; }

private:
    void process_timers();
    void worker_loop();

    std::vector<std::thread> workers_;
    std::queue<std::coroutine_handle<>> ready_;
    TimerQueue timers_;
    std::mutex mutex_;
    std::condition_variable cv_;
    std::atomic<bool> stop_{false};
    Metrics metrics_;
};

} // namespace async
