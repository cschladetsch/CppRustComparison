#include "task_scheduler.hpp"
#include <random>

namespace async {

//=============================================================================
// WorkStealingScheduler implementation
//=============================================================================

WorkStealingScheduler::WorkStealingScheduler(size_t num_threads) {
    queues_.reserve(num_threads);
    for (size_t i = 0; i < num_threads; ++i) {
        queues_.push_back(std::make_unique<WorkQueue>());
    }

    workers_.reserve(num_threads);
    for (size_t i = 0; i < num_threads; ++i) {
        workers_.emplace_back([this, i]() { worker_loop(i); });
    }
}

WorkStealingScheduler::~WorkStealingScheduler() {
    stop_.store(true);
    completion_cv_.notify_all();

    for (auto& worker : workers_) {
        if (worker.joinable()) {
            worker.join();
        }
    }
}

void WorkStealingScheduler::schedule(std::coroutine_handle<> handle) {
    schedule([handle]() {
        if (!handle.done()) {
            handle.resume();
        }
    });
}

void WorkStealingScheduler::schedule(std::function<void()> work) {
    active_tasks_.fetch_add(1, std::memory_order_relaxed);

    // Round-robin distribution
    size_t idx = next_queue_.fetch_add(1, std::memory_order_relaxed) % queues_.size();
    queues_[idx]->push(std::move(work));

    completion_cv_.notify_one();
}

void WorkStealingScheduler::worker_loop(size_t id) {
    std::random_device rd;
    std::mt19937 gen(rd());
    std::uniform_int_distribution<size_t> dist(0, queues_.size() - 1);

    while (!stop_.load(std::memory_order_relaxed)) {
        std::function<void()> work;

        // Try local queue first
        if (auto local = queues_[id]->try_pop()) {
            work = std::move(*local);
        }
        // Try stealing from another queue
        else if (try_steal(id)) {
            continue; // Stolen work will be in local queue
        }
        else {
            // No work available, wait
            std::unique_lock lock(completion_mutex_);
            completion_cv_.wait_for(lock, std::chrono::milliseconds(1));
            continue;
        }

        if (work) {
            work();
            metrics_.tasks_executed.fetch_add(1, std::memory_order_relaxed);
            active_tasks_.fetch_sub(1, std::memory_order_relaxed);
        }
    }
}

bool WorkStealingScheduler::try_steal(size_t thief_id) {
    metrics_.steals_attempted.fetch_add(1, std::memory_order_relaxed);

    for (size_t i = 0; i < queues_.size(); ++i) {
        if (i == thief_id) continue;

        if (auto stolen = queues_[i]->try_steal()) {
            queues_[thief_id]->push(std::move(*stolen));
            metrics_.tasks_stolen.fetch_add(1, std::memory_order_relaxed);
            return true;
        }
    }

    return false;
}

void WorkStealingScheduler::run_until_complete() {
    while (active_tasks_.load(std::memory_order_relaxed) > 0) {
        std::this_thread::yield();
    }
}

//=============================================================================
// IoContext implementation
//=============================================================================

IoContext::IoContext(size_t num_threads) {
    workers_.reserve(num_threads);
    for (size_t i = 0; i < num_threads; ++i) {
        workers_.emplace_back([this]() { worker_loop(); });
    }
}

IoContext::~IoContext() {
    stop();
    for (auto& worker : workers_) {
        if (worker.joinable()) {
            worker.join();
        }
    }
}

void IoContext::spawn(std::coroutine_handle<> handle) {
    {
        std::lock_guard lock(mutex_);
        ready_.push(handle);
    }
    cv_.notify_one();
}

void IoContext::spawn_after(std::chrono::milliseconds delay, std::coroutine_handle<> handle) {
    timers_.schedule_after(delay, handle);
    cv_.notify_one();
}

void IoContext::run() {
    while (!stop_.load()) {
        process_timers();

        std::coroutine_handle<> handle;

        {
            std::unique_lock lock(mutex_);

            if (ready_.empty() && timers_.empty()) {
                cv_.wait(lock, [this]() {
                    return stop_.load() || !ready_.empty() || !timers_.empty();
                });
            }

            if (!ready_.empty()) {
                handle = ready_.front();
                ready_.pop();
            }
        }

        if (handle && !handle.done()) {
            handle.resume();
            metrics_.tasks_completed.fetch_add(1, std::memory_order_relaxed);
        }
    }
}

void IoContext::stop() {
    stop_.store(true);
    cv_.notify_all();
}

void IoContext::process_timers() {
    auto ready = timers_.get_ready();
    for (auto h : ready) {
        spawn(h);
        metrics_.timers_fired.fetch_add(1, std::memory_order_relaxed);
    }
}

void IoContext::worker_loop() {
    while (!stop_.load()) {
        process_timers();

        std::coroutine_handle<> handle;

        {
            std::unique_lock lock(mutex_);

            auto deadline = timers_.next_deadline();
            if (deadline) {
                cv_.wait_until(lock, *deadline, [this]() {
                    return stop_.load() || !ready_.empty();
                });
            } else if (ready_.empty()) {
                cv_.wait(lock, [this]() {
                    return stop_.load() || !ready_.empty() || !timers_.empty();
                });
            }

            if (!ready_.empty()) {
                handle = ready_.front();
                ready_.pop();
            }
        }

        if (handle && !handle.done()) {
            handle.resume();
            metrics_.tasks_completed.fetch_add(1, std::memory_order_relaxed);
        }
    }
}

} // namespace async
