#include "async_pipeline.hpp"

namespace async {

//=============================================================================
// Executor implementation
//=============================================================================

Executor::Executor(size_t num_threads) {
    workers_.reserve(num_threads);
    for (size_t i = 0; i < num_threads; ++i) {
        workers_.emplace_back([this]() { worker_loop(); });
    }
}

Executor::~Executor() {
    {
        std::lock_guard lock(mutex_);
        stop_.store(true);
    }
    cv_.notify_all();

    for (auto& worker : workers_) {
        if (worker.joinable()) {
            worker.join();
        }
    }
}

void Executor::schedule(std::coroutine_handle<> handle) {
    schedule_task([handle]() {
        if (!handle.done()) {
            handle.resume();
        }
    });
    metrics_.tasks_scheduled.fetch_add(1, std::memory_order_relaxed);
}

void Executor::schedule_task(std::function<void()> task) {
    {
        std::lock_guard lock(mutex_);
        tasks_.push(std::move(task));
    }
    cv_.notify_one();
}

void Executor::worker_loop() {
    while (true) {
        std::function<void()> task;

        {
            std::unique_lock lock(mutex_);
            cv_.wait(lock, [this]() {
                return stop_.load() || !tasks_.empty();
            });

            if (stop_.load() && tasks_.empty()) {
                return;
            }

            if (!tasks_.empty()) {
                task = std::move(tasks_.front());
                tasks_.pop();
            }
        }

        if (task) {
            task();
            metrics_.tasks_executed.fetch_add(1, std::memory_order_relaxed);
        }
    }
}

} // namespace async
