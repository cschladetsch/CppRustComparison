#include "resource_manager.hpp"
#include "memory_pool.hpp"
#include "file_handle.hpp"

#include <cassert>
#include <iostream>
#include <vector>

using namespace raii;

void test_managed_buffer() {
    std::cout << "Testing ManagedBuffer..." << std::endl;

    {
        ManagedBuffer buf(1024);
        assert(buf.data() != nullptr);
        assert(buf.size() == 1024);
        assert(static_cast<bool>(buf));
    }

    // Test move semantics
    {
        ManagedBuffer buf1(512);
        void* original_ptr = buf1.data();

        ManagedBuffer buf2 = std::move(buf1);
        assert(buf2.data() == original_ptr);
        assert(!buf1); // NOLINT
    }

    std::cout << "  ManagedBuffer: PASS" << std::endl;
}

void test_shared_buffer() {
    std::cout << "Testing SharedBuffer..." << std::endl;

    SharedBuffer buf1(1024);
    assert(buf1.use_count() == 1);

    SharedBuffer buf2 = buf1;
    assert(buf1.use_count() == 2);
    assert(buf2.use_count() == 2);
    assert(buf1.data() == buf2.data());

    std::cout << "  SharedBuffer: PASS" << std::endl;
}

void test_scope_guard() {
    std::cout << "Testing ScopeGuard..." << std::endl;

    int cleanup_count = 0;

    {
        auto guard = make_scope_guard([&]() { ++cleanup_count; });
    }
    assert(cleanup_count == 1);

    // Test dismiss
    {
        auto guard = make_scope_guard([&]() { ++cleanup_count; });
        guard.dismiss();
    }
    assert(cleanup_count == 1); // Should not have incremented

    std::cout << "  ScopeGuard: PASS" << std::endl;
}

void test_transaction() {
    std::cout << "Testing Transaction..." << std::endl;

    int commit_count = 0;
    int rollback_count = 0;

    // Test commit path
    {
        auto tx = make_transaction(
            [&]() { ++commit_count; },
            [&]() { ++rollback_count; }
        );
        tx.commit();
    }
    assert(commit_count == 1);
    assert(rollback_count == 0);

    // Test rollback path
    {
        auto tx = make_transaction(
            [&]() { ++commit_count; },
            [&]() { ++rollback_count; }
        );
        // No commit
    }
    assert(commit_count == 1); // Unchanged
    assert(rollback_count == 1);

    std::cout << "  Transaction: PASS" << std::endl;
}

void test_fixed_pool() {
    std::cout << "Testing FixedPool..." << std::endl;

    FixedPool<64, 16> pool;
    std::vector<decltype(pool.allocate())> handles;

    // Allocate all blocks
    for (int i = 0; i < 16; ++i) {
        auto handle = pool.allocate();
        assert(handle);
        handles.push_back(std::move(handle));
    }
    assert(pool.allocated_count() == 16);

    // Pool should be exhausted
    auto empty_handle = pool.allocate();
    assert(!empty_handle);

    // Free one and allocate again
    handles.pop_back();
    assert(pool.allocated_count() == 15);

    auto new_handle = pool.allocate();
    assert(new_handle);
    assert(pool.allocated_count() == 16);

    std::cout << "  FixedPool: PASS" << std::endl;
}

void test_arena_allocator() {
    std::cout << "Testing ArenaAllocator..." << std::endl;

    ArenaAllocator arena(4096);
    assert(arena.capacity() == 4096);
    assert(arena.used() == 0);

    void* p1 = arena.allocate(100);
    assert(p1 != nullptr);
    assert(arena.used() >= 100);

    void* p2 = arena.allocate(200);
    assert(p2 != nullptr);
    assert(arena.used() >= 300);

    // Test typed allocation
    struct TestStruct {
        int a;
        double b;
    };

    TestStruct* ts = arena.create<TestStruct>();
    assert(ts != nullptr);
    ts->a = 42;
    ts->b = 3.14;

    arena.reset();
    assert(arena.used() == 0);

    std::cout << "  ArenaAllocator: PASS" << std::endl;
}

void test_temp_file() {
    std::cout << "Testing TempFile..." << std::endl;

    std::filesystem::path temp_path;

    {
        auto result = TempFile::create("test_prefix");
        assert(result.has_value());

        TempFile& tf = *result;
        temp_path = tf.path();

        assert(std::filesystem::exists(temp_path));

        // Write some data
        std::string_view data = "Hello, RAII!";
        auto write_result = tf.handle().write(
            std::span<const std::byte>(
                reinterpret_cast<const std::byte*>(data.data()),
                data.size()
            )
        );
        assert(write_result.has_value());
    }

    // File should be deleted after TempFile goes out of scope
    assert(!std::filesystem::exists(temp_path));

    std::cout << "  TempFile: PASS" << std::endl;
}

void test_unique_resource() {
    std::cout << "Testing UniqueResource..." << std::endl;

    int delete_count = 0;

    {
        auto deleter = [&](int* p) {
            ++delete_count;
            delete p;
        };

        UniqueResource<int*, decltype(deleter)> res(new int(42), deleter);
        assert(res);
        assert(*res.get() == 42);
    }

    assert(delete_count == 1);

    std::cout << "  UniqueResource: PASS" << std::endl;
}

int main() {
    std::cout << "=== RAII Tests ===" << std::endl;

    test_managed_buffer();
    test_shared_buffer();
    test_scope_guard();
    test_transaction();
    test_fixed_pool();
    test_arena_allocator();
    test_temp_file();
    test_unique_resource();

    std::cout << "\n=== All tests passed! ===" << std::endl;
    return 0;
}
