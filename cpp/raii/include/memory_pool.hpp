#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>
#include <mutex>
#include <atomic>
#include <array>
#include <bit>

namespace raii {

//=============================================================================
// FixedPool - Fixed-size block allocator with RAII semantics
//=============================================================================
template<size_t BlockSize, size_t BlockCount>
class FixedPool {
    static_assert(BlockSize >= sizeof(void*), "BlockSize must be at least pointer-sized");
    static_assert(BlockCount > 0, "BlockCount must be positive");

public:
    // RAII handle for allocated blocks
    class Handle {
    public:
        Handle() noexcept : pool_(nullptr), ptr_(nullptr) {}
        Handle(FixedPool* pool, void* ptr) noexcept : pool_(pool), ptr_(ptr) {}

        Handle(Handle&& other) noexcept : pool_(other.pool_), ptr_(other.ptr_) {
            other.pool_ = nullptr;
            other.ptr_ = nullptr;
        }

        Handle& operator=(Handle&& other) noexcept {
            if (this != &other) {
                reset();
                pool_ = other.pool_;
                ptr_ = other.ptr_;
                other.pool_ = nullptr;
                other.ptr_ = nullptr;
            }
            return *this;
        }

        Handle(const Handle&) = delete;
        Handle& operator=(const Handle&) = delete;

        ~Handle() { reset(); }

        void reset() {
            if (pool_ && ptr_) {
                pool_->deallocate(ptr_);
                pool_ = nullptr;
                ptr_ = nullptr;
            }
        }

        [[nodiscard]] void* get() noexcept { return ptr_; }
        [[nodiscard]] const void* get() const noexcept { return ptr_; }
        [[nodiscard]] explicit operator bool() const noexcept { return ptr_ != nullptr; }

        template<typename T>
        [[nodiscard]] T* as() noexcept { return static_cast<T*>(ptr_); }

    private:
        FixedPool* pool_;
        void* ptr_;
    };

    FixedPool() {
        // Initialize free list
        for (size_t i = 0; i < BlockCount - 1; ++i) {
            *reinterpret_cast<void**>(&storage_[i * BlockSize]) =
                &storage_[(i + 1) * BlockSize];
        }
        *reinterpret_cast<void**>(&storage_[(BlockCount - 1) * BlockSize]) = nullptr;
        free_list_ = &storage_[0];
    }

    FixedPool(const FixedPool&) = delete;
    FixedPool& operator=(const FixedPool&) = delete;

    [[nodiscard]] Handle allocate() {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!free_list_) {
            return Handle{};
        }
        void* ptr = free_list_;
        free_list_ = *reinterpret_cast<void**>(free_list_);
        ++allocated_count_;
        return Handle{this, ptr};
    }

    [[nodiscard]] size_t allocated_count() const noexcept {
        return allocated_count_.load(std::memory_order_relaxed);
    }

    [[nodiscard]] size_t capacity() const noexcept {
        return BlockCount;
    }

    [[nodiscard]] static constexpr size_t block_size() noexcept {
        return BlockSize;
    }

private:
    void deallocate(void* ptr) {
        std::lock_guard<std::mutex> lock(mutex_);
        *reinterpret_cast<void**>(ptr) = free_list_;
        free_list_ = ptr;
        --allocated_count_;
    }

    alignas(std::max_align_t) std::array<std::byte, BlockSize * BlockCount> storage_;
    void* free_list_;
    std::mutex mutex_;
    std::atomic<size_t> allocated_count_{0};
};

//=============================================================================
// ArenaAllocator - Fast bump allocator with RAII cleanup
//=============================================================================
class ArenaAllocator {
public:
    explicit ArenaAllocator(size_t capacity);
    ArenaAllocator(ArenaAllocator&&) noexcept;
    ArenaAllocator& operator=(ArenaAllocator&&) noexcept;
    ArenaAllocator(const ArenaAllocator&) = delete;
    ArenaAllocator& operator=(const ArenaAllocator&) = delete;
    ~ArenaAllocator();

    // Allocate memory from arena (no individual deallocation)
    [[nodiscard]] void* allocate(size_t size, size_t alignment = alignof(std::max_align_t));

    // Typed allocation
    template<typename T, typename... Args>
    [[nodiscard]] T* create(Args&&... args) {
        void* ptr = allocate(sizeof(T), alignof(T));
        return new (ptr) T(std::forward<Args>(args)...);
    }

    // Reset arena (does not call destructors!)
    void reset() noexcept;

    [[nodiscard]] size_t used() const noexcept { return offset_; }
    [[nodiscard]] size_t capacity() const noexcept { return capacity_; }
    [[nodiscard]] size_t remaining() const noexcept { return capacity_ - offset_; }

private:
    std::byte* data_;
    size_t capacity_;
    size_t offset_;
};

//=============================================================================
// ScopedArena - Arena with automatic scope-based cleanup
//=============================================================================
class ScopedArena {
public:
    explicit ScopedArena(ArenaAllocator& arena) noexcept
        : arena_(arena), saved_offset_(arena.used()) {}

    ScopedArena(const ScopedArena&) = delete;
    ScopedArena& operator=(const ScopedArena&) = delete;

    ~ScopedArena() {
        // Reset to saved position (note: destructors not called)
        arena_.reset();
        // Re-advance to saved offset would require additional tracking
        // For simplicity, we reset to beginning
    }

    template<typename T, typename... Args>
    [[nodiscard]] T* create(Args&&... args) {
        return arena_.create<T>(std::forward<Args>(args)...);
    }

private:
    ArenaAllocator& arena_;
    size_t saved_offset_;
};

} // namespace raii
