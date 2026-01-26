//! RAII Resource Management in Rust
//!
//! This module demonstrates idiomatic Rust ownership and Drop semantics
//! compared to C++ RAII patterns.

pub mod resource_manager;
pub mod memory_pool;
pub mod file_handle;

pub use resource_manager::*;
pub use memory_pool::*;
pub use file_handle::*;

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn test_managed_buffer() {
        let buf = ManagedBuffer::new(1024);
        assert_eq!(buf.len(), 1024);
        assert!(!buf.is_empty());
    }

    #[test]
    fn test_scope_guard() {
        use std::cell::Cell;

        let cleanup_count = Cell::new(0);

        {
            let _guard = ScopeGuard::new(|| {
                cleanup_count.set(cleanup_count.get() + 1);
            });
        }
        assert_eq!(cleanup_count.get(), 1);

        // Test dismiss
        {
            let guard = ScopeGuard::new(|| {
                cleanup_count.set(cleanup_count.get() + 1);
            });
            guard.dismiss();
        }
        assert_eq!(cleanup_count.get(), 1); // Unchanged
    }

    #[test]
    fn test_fixed_pool() {
        let pool: FixedPool<64, 16> = FixedPool::new();

        let handles: Vec<_> = (0..16).filter_map(|_| pool.allocate()).collect();
        assert_eq!(handles.len(), 16);

        // Pool should be exhausted
        assert!(pool.allocate().is_none());
    }

    #[test]
    fn test_arena_allocator() {
        let arena = ArenaAllocator::new(4096);

        let p1 = arena.allocate::<[u8; 100]>();
        assert!(p1.is_some());

        let p2 = arena.allocate::<[u8; 200]>();
        assert!(p2.is_some());

        arena.reset();
        assert_eq!(arena.used(), 0);
    }
}
