#pragma once

#include <coroutine>
#include <optional>
#include <functional>
#include <memory>
#include <queue>
#include <mutex>
#include <condition_variable>
#include <thread>
#include <atomic>
#include <vector>
#include <chrono>
#include <future>
#include <variant>

namespace async {

//=============================================================================
// Task - Basic coroutine return type
//=============================================================================

template<typename T = void>
class Task;

template<typename T>
struct TaskPromise {
    std::optional<T> value;
    std::exception_ptr exception;
    std::coroutine_handle<> continuation;

    Task<T> get_return_object();

    std::suspend_always initial_suspend() noexcept { return {}; }

    auto final_suspend() noexcept {
        struct FinalAwaiter {
            bool await_ready() noexcept { return false; }

            std::coroutine_handle<> await_suspend(
                std::coroutine_handle<TaskPromise> h) noexcept {
                auto& promise = h.promise();
                if (promise.continuation) {
                    return promise.continuation;
                }
                return std::noop_coroutine();
            }

            void await_resume() noexcept {}
        };
        return FinalAwaiter{};
    }

    void return_value(T val) {
        value = std::move(val);
    }

    void unhandled_exception() {
        exception = std::current_exception();
    }
};

template<>
struct TaskPromise<void> {
    std::exception_ptr exception;
    std::coroutine_handle<> continuation;

    Task<void> get_return_object();

    std::suspend_always initial_suspend() noexcept { return {}; }

    auto final_suspend() noexcept {
        struct FinalAwaiter {
            bool await_ready() noexcept { return false; }

            std::coroutine_handle<> await_suspend(
                std::coroutine_handle<TaskPromise> h) noexcept {
                auto& promise = h.promise();
                if (promise.continuation) {
                    return promise.continuation;
                }
                return std::noop_coroutine();
            }

            void await_resume() noexcept {}
        };
        return FinalAwaiter{};
    }

    void return_void() {}

    void unhandled_exception() {
        exception = std::current_exception();
    }
};

template<typename T>
class Task {
public:
    using promise_type = TaskPromise<T>;
    using handle_type = std::coroutine_handle<promise_type>;

    Task() noexcept : handle_(nullptr) {}

    explicit Task(handle_type h) noexcept : handle_(h) {}

    Task(Task&& other) noexcept : handle_(other.handle_) {
        other.handle_ = nullptr;
    }

    Task& operator=(Task&& other) noexcept {
        if (this != &other) {
            if (handle_) {
                handle_.destroy();
            }
            handle_ = other.handle_;
            other.handle_ = nullptr;
        }
        return *this;
    }

    Task(const Task&) = delete;
    Task& operator=(const Task&) = delete;

    ~Task() {
        if (handle_) {
            handle_.destroy();
        }
    }

    // Awaiter interface
    bool await_ready() const noexcept {
        return !handle_ || handle_.done();
    }

    std::coroutine_handle<> await_suspend(std::coroutine_handle<> awaiting) noexcept {
        handle_.promise().continuation = awaiting;
        return handle_;
    }

    T await_resume() {
        if (handle_.promise().exception) {
            std::rethrow_exception(handle_.promise().exception);
        }
        if constexpr (!std::is_void_v<T>) {
            return std::move(*handle_.promise().value);
        }
    }

    // Synchronous wait
    T get() {
        // Resume until done
        while (!handle_.done()) {
            handle_.resume();
        }
        return await_resume();
    }

    handle_type handle() const noexcept { return handle_; }

    bool done() const noexcept {
        return !handle_ || handle_.done();
    }

private:
    handle_type handle_;
};

template<typename T>
Task<T> TaskPromise<T>::get_return_object() {
    return Task<T>{std::coroutine_handle<TaskPromise<T>>::from_promise(*this)};
}

inline Task<void> TaskPromise<void>::get_return_object() {
    return Task<void>{std::coroutine_handle<TaskPromise<void>>::from_promise(*this)};
}

//=============================================================================
// Executor - Simple thread pool executor
//=============================================================================

class Executor {
public:
    explicit Executor(size_t num_threads = std::thread::hardware_concurrency());
    ~Executor();

    Executor(const Executor&) = delete;
    Executor& operator=(const Executor&) = delete;

    // Schedule a coroutine handle for execution
    void schedule(std::coroutine_handle<> handle);

    // Schedule a callable
    template<typename F>
    void spawn(F&& f) {
        schedule_task([f = std::forward<F>(f)]() mutable {
            f();
        });
    }

    // Schedule a task
    template<typename T>
    void spawn(Task<T>&& task) {
        if (!task.done()) {
            schedule(task.handle());
        }
    }

    // Get number of workers
    size_t worker_count() const { return workers_.size(); }

    // Get pending task count
    size_t pending_count() const {
        std::lock_guard lock(mutex_);
        return tasks_.size();
    }

    // Metrics
    struct Metrics {
        std::atomic<uint64_t> tasks_executed{0};
        std::atomic<uint64_t> tasks_scheduled{0};
        std::chrono::nanoseconds total_wait_time{0};
    };

    const Metrics& metrics() const { return metrics_; }

private:
    void worker_loop();
    void schedule_task(std::function<void()> task);

    std::vector<std::thread> workers_;
    std::queue<std::function<void()>> tasks_;
    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::atomic<bool> stop_{false};
    Metrics metrics_;
};

//=============================================================================
// Awaitable utilities
//=============================================================================

// Sleep awaitable
class SleepAwaitable {
public:
    explicit SleepAwaitable(std::chrono::milliseconds duration)
        : duration_(duration) {}

    bool await_ready() const noexcept { return duration_.count() <= 0; }

    void await_suspend(std::coroutine_handle<> h) const {
        std::thread([h, d = duration_]() {
            std::this_thread::sleep_for(d);
            h.resume();
        }).detach();
    }

    void await_resume() const noexcept {}

private:
    std::chrono::milliseconds duration_;
};

inline SleepAwaitable sleep_for(std::chrono::milliseconds duration) {
    return SleepAwaitable{duration};
}

// Yield awaitable - allows other tasks to run
struct YieldAwaitable {
    bool await_ready() const noexcept { return false; }

    void await_suspend(std::coroutine_handle<> h) const {
        // In a real executor, this would reschedule
        h.resume();
    }

    void await_resume() const noexcept {}
};

inline YieldAwaitable yield() {
    return YieldAwaitable{};
}

//=============================================================================
// AsyncChannel - Async MPMC channel
//=============================================================================

template<typename T>
class AsyncChannel {
public:
    explicit AsyncChannel(size_t capacity = 16)
        : capacity_(capacity), closed_(false) {}

    AsyncChannel(const AsyncChannel&) = delete;
    AsyncChannel& operator=(const AsyncChannel&) = delete;

    // Sender
    class Sender {
    public:
        explicit Sender(AsyncChannel& channel) : channel_(channel) {}

        bool await_ready() const noexcept {
            std::lock_guard lock(channel_.mutex_);
            return channel_.buffer_.size() < channel_.capacity_;
        }

        void await_suspend(std::coroutine_handle<> h) {
            std::lock_guard lock(channel_.mutex_);
            channel_.send_waiters_.push(h);
        }

        bool await_resume() const noexcept {
            return !channel_.closed_.load();
        }

        void set_value(T value) {
            value_ = std::move(value);
        }

        bool send() {
            std::unique_lock lock(channel_.mutex_);
            if (channel_.closed_.load()) {
                return false;
            }
            channel_.buffer_.push(std::move(value_));

            // Wake up a receiver
            if (!channel_.recv_waiters_.empty()) {
                auto h = channel_.recv_waiters_.front();
                channel_.recv_waiters_.pop();
                lock.unlock();
                h.resume();
            }
            return true;
        }

    private:
        AsyncChannel& channel_;
        T value_;
    };

    // Receiver
    class Receiver {
    public:
        explicit Receiver(AsyncChannel& channel) : channel_(channel) {}

        bool await_ready() const noexcept {
            std::lock_guard lock(channel_.mutex_);
            return !channel_.buffer_.empty() || channel_.closed_.load();
        }

        void await_suspend(std::coroutine_handle<> h) {
            std::lock_guard lock(channel_.mutex_);
            channel_.recv_waiters_.push(h);
        }

        std::optional<T> await_resume() {
            std::unique_lock lock(channel_.mutex_);
            if (channel_.buffer_.empty()) {
                return std::nullopt;
            }
            T value = std::move(channel_.buffer_.front());
            channel_.buffer_.pop();

            // Wake up a sender
            if (!channel_.send_waiters_.empty()) {
                auto h = channel_.send_waiters_.front();
                channel_.send_waiters_.pop();
                lock.unlock();
                h.resume();
            }
            return value;
        }

    private:
        AsyncChannel& channel_;
    };

    void close() {
        std::lock_guard lock(mutex_);
        closed_.store(true);

        // Wake all waiters
        while (!recv_waiters_.empty()) {
            recv_waiters_.front().resume();
            recv_waiters_.pop();
        }
        while (!send_waiters_.empty()) {
            send_waiters_.front().resume();
            send_waiters_.pop();
        }
    }

    bool is_closed() const { return closed_.load(); }

    Sender sender() { return Sender(*this); }
    Receiver receiver() { return Receiver(*this); }

private:
    std::queue<T> buffer_;
    size_t capacity_;
    mutable std::mutex mutex_;
    std::queue<std::coroutine_handle<>> send_waiters_;
    std::queue<std::coroutine_handle<>> recv_waiters_;
    std::atomic<bool> closed_;
};

//=============================================================================
// Pipeline stage
//=============================================================================

template<typename Input, typename Output>
class PipelineStage {
public:
    using TransformFn = std::function<Task<Output>(Input)>;

    PipelineStage(AsyncChannel<Input>& input, AsyncChannel<Output>& output,
                  TransformFn transform)
        : input_(input), output_(output), transform_(std::move(transform)) {}

    Task<void> run() {
        while (!input_.is_closed()) {
            auto receiver = input_.receiver();
            co_await receiver;
            auto value = receiver.await_resume();

            if (!value) {
                break;
            }

            auto result = co_await transform_(std::move(*value));

            auto sender = output_.sender();
            sender.set_value(std::move(result));
            co_await sender;
            sender.send();
        }
        output_.close();
    }

private:
    AsyncChannel<Input>& input_;
    AsyncChannel<Output>& output_;
    TransformFn transform_;
};

//=============================================================================
// Metrics and timing
//=============================================================================

struct PipelineMetrics {
    std::atomic<uint64_t> items_processed{0};
    std::atomic<uint64_t> total_latency_ns{0};
    std::atomic<size_t> memory_per_task{0};

    double avg_latency_us() const {
        auto count = items_processed.load();
        if (count == 0) return 0.0;
        return static_cast<double>(total_latency_ns.load()) / count / 1000.0;
    }
};

} // namespace async
