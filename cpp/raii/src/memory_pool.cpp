#include "memory_pool.hpp"
#include <cstdlib>
#include <new>

namespace raii {

//=============================================================================
// ArenaAllocator implementation
//=============================================================================

ArenaAllocator::ArenaAllocator(size_t capacity)
    : data_(nullptr), capacity_(capacity), offset_(0)
{
    if (capacity > 0) {
        data_ = static_cast<std::byte*>(std::aligned_alloc(64, capacity));
        if (!data_) {
            throw std::bad_alloc();
        }
    }
}

ArenaAllocator::ArenaAllocator(ArenaAllocator&& other) noexcept
    : data_(other.data_)
    , capacity_(other.capacity_)
    , offset_(other.offset_)
{
    other.data_ = nullptr;
    other.capacity_ = 0;
    other.offset_ = 0;
}

ArenaAllocator& ArenaAllocator::operator=(ArenaAllocator&& other) noexcept {
    if (this != &other) {
        std::free(data_);
        data_ = other.data_;
        capacity_ = other.capacity_;
        offset_ = other.offset_;
        other.data_ = nullptr;
        other.capacity_ = 0;
        other.offset_ = 0;
    }
    return *this;
}

ArenaAllocator::~ArenaAllocator() {
    std::free(data_);
}

void* ArenaAllocator::allocate(size_t size, size_t alignment) {
    // Calculate aligned offset
    size_t aligned_offset = (offset_ + alignment - 1) & ~(alignment - 1);

    if (aligned_offset + size > capacity_) {
        throw std::bad_alloc();
    }

    void* ptr = data_ + aligned_offset;
    offset_ = aligned_offset + size;
    return ptr;
}

void ArenaAllocator::reset() noexcept {
    offset_ = 0;
}

} // namespace raii
