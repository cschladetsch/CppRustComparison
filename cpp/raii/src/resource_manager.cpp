#include "resource_manager.hpp"
#include <cstdlib>
#include <new>

namespace raii {

//=============================================================================
// ManagedBuffer implementation
//=============================================================================

static std::atomic<size_t> g_total_allocated{0};
static std::atomic<size_t> g_allocation_count{0};

std::atomic<size_t>& ManagedBuffer::total_allocated() {
    return g_total_allocated;
}

std::atomic<size_t>& ManagedBuffer::allocation_count() {
    return g_allocation_count;
}

ManagedBuffer::ManagedBuffer(size_t size)
    : data_(nullptr), size_(size)
{
    if (size > 0) {
        // Use aligned allocation for better cache performance
        data_ = std::aligned_alloc(64, size);
        if (!data_) {
            throw std::bad_alloc();
        }
        g_total_allocated.fetch_add(size, std::memory_order_relaxed);
        g_allocation_count.fetch_add(1, std::memory_order_relaxed);
    }
}

ManagedBuffer::ManagedBuffer(ManagedBuffer&& other) noexcept
    : data_(other.data_), size_(other.size_)
{
    other.data_ = nullptr;
    other.size_ = 0;
}

ManagedBuffer& ManagedBuffer::operator=(ManagedBuffer&& other) noexcept {
    if (this != &other) {
        if (data_) {
            g_total_allocated.fetch_sub(size_, std::memory_order_relaxed);
            g_allocation_count.fetch_sub(1, std::memory_order_relaxed);
            std::free(data_);
        }
        data_ = other.data_;
        size_ = other.size_;
        other.data_ = nullptr;
        other.size_ = 0;
    }
    return *this;
}

ManagedBuffer::~ManagedBuffer() {
    if (data_) {
        g_total_allocated.fetch_sub(size_, std::memory_order_relaxed);
        g_allocation_count.fetch_sub(1, std::memory_order_relaxed);
        std::free(data_);
    }
}

//=============================================================================
// SharedBuffer implementation
//=============================================================================

SharedBuffer::SharedBuffer(size_t size)
    : impl_(std::make_shared<Impl>())
{
    impl_->data = std::make_unique<std::byte[]>(size);
    impl_->size = size;
}

} // namespace raii
