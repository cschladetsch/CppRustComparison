//! Resource management types with RAII semantics via Drop

use std::alloc::{alloc, dealloc, Layout};
use std::mem::ManuallyDrop;
use std::ops::{Deref, DerefMut};
use std::ptr::NonNull;
use std::sync::atomic::{AtomicUsize, Ordering};
use std::sync::Arc;

/// Global allocation statistics
static TOTAL_ALLOCATED: AtomicUsize = AtomicUsize::new(0);
static ALLOCATION_COUNT: AtomicUsize = AtomicUsize::new(0);

/// Get total bytes currently allocated by ManagedBuffer
pub fn total_allocated() -> usize {
    TOTAL_ALLOCATED.load(Ordering::Relaxed)
}

/// Get total allocation count
pub fn allocation_count() -> usize {
    ALLOCATION_COUNT.load(Ordering::Relaxed)
}

//=============================================================================
// ScopeGuard - Execute cleanup on drop
//=============================================================================

/// A guard that executes a closure when dropped.
/// Rust equivalent of C++ ScopeGuard.
pub struct ScopeGuard<F: FnOnce()> {
    cleanup: ManuallyDrop<F>,
    active: bool,
}

impl<F: FnOnce()> ScopeGuard<F> {
    /// Create a new scope guard that will execute `cleanup` on drop.
    #[inline]
    pub fn new(cleanup: F) -> Self {
        Self {
            cleanup: ManuallyDrop::new(cleanup),
            active: true,
        }
    }

    /// Dismiss the guard, preventing the cleanup from running.
    #[inline]
    pub fn dismiss(mut self) {
        self.active = false;
        // Don't drop self normally - we've disabled the cleanup
        std::mem::forget(self);
    }
}

impl<F: FnOnce()> Drop for ScopeGuard<F> {
    fn drop(&mut self) {
        if self.active {
            // SAFETY: We only take the value once, and only if active
            unsafe {
                let cleanup = ManuallyDrop::take(&mut self.cleanup);
                cleanup();
            }
        }
    }
}

/// Create a scope guard with the given cleanup function.
#[inline]
pub fn scope_guard<F: FnOnce()>(cleanup: F) -> ScopeGuard<F> {
    ScopeGuard::new(cleanup)
}

//=============================================================================
// ManagedBuffer - Owned buffer with tracking
//=============================================================================

/// An owned, aligned buffer that tracks allocation statistics.
/// Demonstrates Rust ownership with custom allocation.
pub struct ManagedBuffer {
    ptr: NonNull<u8>,
    layout: Layout,
}

// SAFETY: ManagedBuffer owns its data exclusively
unsafe impl Send for ManagedBuffer {}
unsafe impl Sync for ManagedBuffer {}

impl ManagedBuffer {
    /// Create a new buffer of the given size with 64-byte alignment.
    pub fn new(size: usize) -> Self {
        if size == 0 {
            return Self {
                ptr: NonNull::dangling(),
                layout: Layout::from_size_align(0, 64).unwrap(),
            };
        }

        let layout = Layout::from_size_align(size, 64).expect("Invalid layout");
        let ptr = unsafe { alloc(layout) };

        let ptr = NonNull::new(ptr).expect("Allocation failed");

        TOTAL_ALLOCATED.fetch_add(size, Ordering::Relaxed);
        ALLOCATION_COUNT.fetch_add(1, Ordering::Relaxed);

        Self { ptr, layout }
    }

    /// Get the buffer size.
    #[inline]
    pub fn len(&self) -> usize {
        self.layout.size()
    }

    /// Check if buffer is empty.
    #[inline]
    pub fn is_empty(&self) -> bool {
        self.layout.size() == 0
    }

    /// Get raw pointer to buffer data.
    #[inline]
    pub fn as_ptr(&self) -> *const u8 {
        self.ptr.as_ptr()
    }

    /// Get mutable raw pointer to buffer data.
    #[inline]
    pub fn as_mut_ptr(&mut self) -> *mut u8 {
        self.ptr.as_ptr()
    }
}

impl Drop for ManagedBuffer {
    fn drop(&mut self) {
        if self.layout.size() > 0 {
            TOTAL_ALLOCATED.fetch_sub(self.layout.size(), Ordering::Relaxed);
            ALLOCATION_COUNT.fetch_sub(1, Ordering::Relaxed);

            unsafe {
                dealloc(self.ptr.as_ptr(), self.layout);
            }
        }
    }
}

impl Deref for ManagedBuffer {
    type Target = [u8];

    fn deref(&self) -> &Self::Target {
        if self.layout.size() == 0 {
            &[]
        } else {
            unsafe { std::slice::from_raw_parts(self.ptr.as_ptr(), self.layout.size()) }
        }
    }
}

impl DerefMut for ManagedBuffer {
    fn deref_mut(&mut self) -> &mut Self::Target {
        if self.layout.size() == 0 {
            &mut []
        } else {
            unsafe { std::slice::from_raw_parts_mut(self.ptr.as_ptr(), self.layout.size()) }
        }
    }
}

//=============================================================================
// SharedBuffer - Reference-counted buffer
//=============================================================================

/// A reference-counted buffer, similar to Rc<[u8]> but with custom allocation.
#[derive(Clone)]
pub struct SharedBuffer {
    inner: Arc<ManagedBuffer>,
}

impl SharedBuffer {
    /// Create a new shared buffer of the given size.
    pub fn new(size: usize) -> Self {
        Self {
            inner: Arc::new(ManagedBuffer::new(size)),
        }
    }

    /// Get the reference count.
    #[inline]
    pub fn ref_count(&self) -> usize {
        Arc::strong_count(&self.inner)
    }

    /// Get buffer length.
    #[inline]
    pub fn len(&self) -> usize {
        self.inner.len()
    }

    /// Check if buffer is empty.
    #[inline]
    pub fn is_empty(&self) -> bool {
        self.inner.is_empty()
    }
}

impl Deref for SharedBuffer {
    type Target = [u8];

    fn deref(&self) -> &Self::Target {
        &self.inner
    }
}

//=============================================================================
// UniqueResource - Generalized unique ownership
//=============================================================================

/// A unique ownership wrapper for any resource type with custom cleanup.
/// Rust equivalent of C++ unique_ptr with custom deleter.
pub struct UniqueResource<T, D: FnOnce(T)> {
    resource: ManuallyDrop<T>,
    deleter: ManuallyDrop<D>,
    has_resource: bool,
}

impl<T, D: FnOnce(T)> UniqueResource<T, D> {
    /// Create a new UniqueResource with the given resource and deleter.
    pub fn new(resource: T, deleter: D) -> Self {
        Self {
            resource: ManuallyDrop::new(resource),
            deleter: ManuallyDrop::new(deleter),
            has_resource: true,
        }
    }

    /// Get a reference to the underlying resource.
    pub fn get(&self) -> Option<&T> {
        if self.has_resource {
            Some(&self.resource)
        } else {
            None
        }
    }

    /// Get a mutable reference to the underlying resource.
    pub fn get_mut(&mut self) -> Option<&mut T> {
        if self.has_resource {
            Some(&mut self.resource)
        } else {
            None
        }
    }

    /// Release ownership and return the resource without calling the deleter.
    pub fn release(mut self) -> Option<T> {
        if self.has_resource {
            self.has_resource = false;
            // SAFETY: We're taking ownership and preventing the destructor from running
            let resource = unsafe { ManuallyDrop::take(&mut self.resource) };
            std::mem::forget(self);
            Some(resource)
        } else {
            None
        }
    }

    /// Check if the resource is present.
    pub fn is_valid(&self) -> bool {
        self.has_resource
    }
}

impl<T, D: FnOnce(T)> Drop for UniqueResource<T, D> {
    fn drop(&mut self) {
        if self.has_resource {
            unsafe {
                let resource = ManuallyDrop::take(&mut self.resource);
                let deleter = ManuallyDrop::take(&mut self.deleter);
                deleter(resource);
            }
        }
    }
}

//=============================================================================
// Transaction - Exception-safe (panic-safe) transaction
//=============================================================================

/// A transaction that either commits or rolls back.
/// Provides panic-safety guarantees similar to C++ exception safety.
pub struct Transaction<C: FnOnce(), R: FnOnce()> {
    commit_fn: ManuallyDrop<C>,
    rollback_fn: ManuallyDrop<R>,
    committed: bool,
}

impl<C: FnOnce(), R: FnOnce()> Transaction<C, R> {
    /// Create a new transaction with commit and rollback functions.
    pub fn new(commit: C, rollback: R) -> Self {
        Self {
            commit_fn: ManuallyDrop::new(commit),
            rollback_fn: ManuallyDrop::new(rollback),
            committed: false,
        }
    }

    /// Commit the transaction.
    pub fn commit(mut self) {
        unsafe {
            let commit = ManuallyDrop::take(&mut self.commit_fn);
            commit();
        }
        self.committed = true;
        std::mem::forget(self);
    }
}

impl<C: FnOnce(), R: FnOnce()> Drop for Transaction<C, R> {
    fn drop(&mut self) {
        if !self.committed {
            unsafe {
                let rollback = ManuallyDrop::take(&mut self.rollback_fn);
                // Note: If rollback panics during another panic, this will abort
                rollback();
            }
        }
    }
}

/// Create a new transaction with the given commit and rollback functions.
pub fn transaction<C: FnOnce(), R: FnOnce()>(commit: C, rollback: R) -> Transaction<C, R> {
    Transaction::new(commit, rollback)
}

//=============================================================================
// ResourceMetrics - Performance tracking
//=============================================================================

/// Metrics for resource operations.
#[derive(Debug, Clone, Default)]
pub struct ResourceMetrics {
    pub allocation_time_ns: u64,
    pub deallocation_time_ns: u64,
    pub bytes_allocated: usize,
    pub allocation_count: usize,
}

impl ResourceMetrics {
    pub fn merge(&mut self, other: &ResourceMetrics) {
        self.allocation_time_ns += other.allocation_time_ns;
        self.deallocation_time_ns += other.deallocation_time_ns;
        self.bytes_allocated += other.bytes_allocated;
        self.allocation_count += other.allocation_count;
    }
}
