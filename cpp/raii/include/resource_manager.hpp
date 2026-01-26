#pragma once

#include <memory>
#include <functional>
#include <optional>
#include <string>
#include <vector>
#include <mutex>
#include <atomic>
#include <chrono>

namespace raii {

// Forward declarations
class ResourceMetrics;

//=============================================================================
// ScopeGuard - Generic RAII cleanup mechanism
//=============================================================================
template<typename Func>
class ScopeGuard {
public:
    explicit ScopeGuard(Func&& cleanup) noexcept
        : cleanup_(std::forward<Func>(cleanup)), active_(true) {}

    ScopeGuard(ScopeGuard&& other) noexcept
        : cleanup_(std::move(other.cleanup_)), active_(other.active_) {
        other.dismiss();
    }

    ScopeGuard(const ScopeGuard&) = delete;
    ScopeGuard& operator=(const ScopeGuard&) = delete;
    ScopeGuard& operator=(ScopeGuard&&) = delete;

    ~ScopeGuard() {
        if (active_) {
            try {
                cleanup_();
            } catch (...) {
                // Destructor must not throw
            }
        }
    }

    void dismiss() noexcept { active_ = false; }

private:
    Func cleanup_;
    bool active_;
};

template<typename Func>
[[nodiscard]] auto make_scope_guard(Func&& cleanup) {
    return ScopeGuard<std::decay_t<Func>>(std::forward<Func>(cleanup));
}

//=============================================================================
// UniqueResource - Generalized unique ownership with custom deleter
//=============================================================================
template<typename Resource, typename Deleter>
class UniqueResource {
public:
    UniqueResource() noexcept : resource_{}, deleter_{}, has_resource_(false) {}

    UniqueResource(Resource res, Deleter del) noexcept
        : resource_(res), deleter_(std::move(del)), has_resource_(true) {}

    UniqueResource(UniqueResource&& other) noexcept
        : resource_(other.resource_)
        , deleter_(std::move(other.deleter_))
        , has_resource_(other.has_resource_) {
        other.has_resource_ = false;
    }

    UniqueResource& operator=(UniqueResource&& other) noexcept {
        if (this != &other) {
            reset();
            resource_ = other.resource_;
            deleter_ = std::move(other.deleter_);
            has_resource_ = other.has_resource_;
            other.has_resource_ = false;
        }
        return *this;
    }

    UniqueResource(const UniqueResource&) = delete;
    UniqueResource& operator=(const UniqueResource&) = delete;

    ~UniqueResource() {
        reset();
    }

    void reset() {
        if (has_resource_) {
            deleter_(resource_);
            has_resource_ = false;
        }
    }

    [[nodiscard]] Resource get() const noexcept { return resource_; }
    [[nodiscard]] explicit operator bool() const noexcept { return has_resource_; }

    Resource release() noexcept {
        has_resource_ = false;
        return resource_;
    }

private:
    Resource resource_;
    Deleter deleter_;
    bool has_resource_;
};

//=============================================================================
// ManagedBuffer - RAII memory buffer with tracking
//=============================================================================
class ManagedBuffer {
public:
    explicit ManagedBuffer(size_t size);
    ManagedBuffer(ManagedBuffer&& other) noexcept;
    ManagedBuffer& operator=(ManagedBuffer&& other) noexcept;
    ManagedBuffer(const ManagedBuffer&) = delete;
    ManagedBuffer& operator=(const ManagedBuffer&) = delete;
    ~ManagedBuffer();

    [[nodiscard]] void* data() noexcept { return data_; }
    [[nodiscard]] const void* data() const noexcept { return data_; }
    [[nodiscard]] size_t size() const noexcept { return size_; }
    [[nodiscard]] explicit operator bool() const noexcept { return data_ != nullptr; }

    // Track allocation statistics
    static std::atomic<size_t>& total_allocated();
    static std::atomic<size_t>& allocation_count();

private:
    void* data_;
    size_t size_;
};

//=============================================================================
// SharedBuffer - Reference-counted buffer
//=============================================================================
class SharedBuffer {
public:
    explicit SharedBuffer(size_t size);

    [[nodiscard]] void* data() noexcept { return impl_->data.get(); }
    [[nodiscard]] const void* data() const noexcept { return impl_->data.get(); }
    [[nodiscard]] size_t size() const noexcept { return impl_->size; }
    [[nodiscard]] long use_count() const noexcept { return impl_.use_count(); }

private:
    struct Impl {
        std::unique_ptr<std::byte[]> data;
        size_t size;
    };
    std::shared_ptr<Impl> impl_;
};

//=============================================================================
// ResourceMetrics - Performance tracking
//=============================================================================
struct ResourceMetrics {
    std::chrono::nanoseconds allocation_time{0};
    std::chrono::nanoseconds deallocation_time{0};
    size_t bytes_allocated{0};
    size_t allocation_count{0};

    void merge(const ResourceMetrics& other) {
        allocation_time += other.allocation_time;
        deallocation_time += other.deallocation_time;
        bytes_allocated += other.bytes_allocated;
        allocation_count += other.allocation_count;
    }
};

//=============================================================================
// ExceptionSafeTransaction - RAII transaction with rollback
//=============================================================================
template<typename CommitFunc, typename RollbackFunc>
class ExceptionSafeTransaction {
public:
    ExceptionSafeTransaction(CommitFunc commit, RollbackFunc rollback)
        : commit_(std::move(commit))
        , rollback_(std::move(rollback))
        , committed_(false) {}

    ExceptionSafeTransaction(const ExceptionSafeTransaction&) = delete;
    ExceptionSafeTransaction& operator=(const ExceptionSafeTransaction&) = delete;

    ~ExceptionSafeTransaction() {
        if (!committed_) {
            try {
                rollback_();
            } catch (...) {}
        }
    }

    void commit() {
        commit_();
        committed_ = true;
    }

private:
    CommitFunc commit_;
    RollbackFunc rollback_;
    bool committed_;
};

template<typename CommitFunc, typename RollbackFunc>
[[nodiscard]] auto make_transaction(CommitFunc&& commit, RollbackFunc&& rollback) {
    return ExceptionSafeTransaction<std::decay_t<CommitFunc>, std::decay_t<RollbackFunc>>(
        std::forward<CommitFunc>(commit),
        std::forward<RollbackFunc>(rollback)
    );
}

} // namespace raii
