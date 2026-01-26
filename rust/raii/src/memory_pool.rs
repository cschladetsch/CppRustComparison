//! Memory pool implementations with RAII semantics

use parking_lot::Mutex;
use std::alloc::{alloc, dealloc, Layout};
use std::cell::UnsafeCell;
use std::marker::PhantomData;
use std::mem::{align_of, size_of, MaybeUninit};
use std::ptr::NonNull;
use std::sync::atomic::{AtomicUsize, Ordering};

//=============================================================================
// FixedPool - Fixed-size block allocator
//=============================================================================

/// A fixed-size block allocator with RAII handles.
/// Generic over block size and count.
pub struct FixedPool<const BLOCK_SIZE: usize, const BLOCK_COUNT: usize> {
    storage: UnsafeCell<Box<[MaybeUninit<u8>]>>,
    free_list: Mutex<*mut u8>,
    allocated_count: AtomicUsize,
}

// SAFETY: The pool uses internal synchronization
unsafe impl<const BLOCK_SIZE: usize, const BLOCK_COUNT: usize> Send
    for FixedPool<BLOCK_SIZE, BLOCK_COUNT>
{
}
unsafe impl<const BLOCK_SIZE: usize, const BLOCK_COUNT: usize> Sync
    for FixedPool<BLOCK_SIZE, BLOCK_COUNT>
{
}

impl<const BLOCK_SIZE: usize, const BLOCK_COUNT: usize> FixedPool<BLOCK_SIZE, BLOCK_COUNT> {
    const _ASSERT_SIZE: () = assert!(BLOCK_SIZE >= size_of::<*mut u8>());
    const _ASSERT_COUNT: () = assert!(BLOCK_COUNT > 0);

    /// Create a new fixed pool.
    pub fn new() -> Self {
        let pool = Self {
            storage: UnsafeCell::new(
                vec![MaybeUninit::uninit(); BLOCK_SIZE * BLOCK_COUNT].into_boxed_slice(),
            ),
            free_list: Mutex::new(std::ptr::null_mut()),
            allocated_count: AtomicUsize::new(0),
        };

        // Initialize free list
        let storage_ptr = unsafe { (*pool.storage.get()).as_mut_ptr() as *mut u8 };
        let mut free_list = pool.free_list.lock();

        for i in 0..BLOCK_COUNT - 1 {
            let current = unsafe { storage_ptr.add(i * BLOCK_SIZE) };
            let next = unsafe { storage_ptr.add((i + 1) * BLOCK_SIZE) };
            unsafe {
                (current as *mut *mut u8).write(next);
            }
        }

        // Last block points to null
        let last = unsafe { storage_ptr.add((BLOCK_COUNT - 1) * BLOCK_SIZE) };
        unsafe {
            (last as *mut *mut u8).write(std::ptr::null_mut());
        }

        *free_list = storage_ptr;

        drop(free_list);
        pool
    }

    /// Allocate a block from the pool.
    /// Returns None if the pool is exhausted.
    pub fn allocate(&self) -> Option<PoolHandle<'_, BLOCK_SIZE, BLOCK_COUNT>> {
        let mut free_list = self.free_list.lock();

        if free_list.is_null() {
            return None;
        }

        let ptr = *free_list;
        *free_list = unsafe { (ptr as *const *mut u8).read() };
        self.allocated_count.fetch_add(1, Ordering::Relaxed);

        Some(PoolHandle {
            pool: self,
            ptr: NonNull::new(ptr).unwrap(),
        })
    }

    /// Return a block to the pool.
    fn deallocate(&self, ptr: *mut u8) {
        let mut free_list = self.free_list.lock();
        unsafe {
            (ptr as *mut *mut u8).write(*free_list);
        }
        *free_list = ptr;
        self.allocated_count.fetch_sub(1, Ordering::Relaxed);
    }

    /// Get the number of currently allocated blocks.
    pub fn allocated_count(&self) -> usize {
        self.allocated_count.load(Ordering::Relaxed)
    }

    /// Get the total capacity.
    pub const fn capacity(&self) -> usize {
        BLOCK_COUNT
    }

    /// Get the block size.
    pub const fn block_size(&self) -> usize {
        BLOCK_SIZE
    }
}

impl<const BLOCK_SIZE: usize, const BLOCK_COUNT: usize> Default
    for FixedPool<BLOCK_SIZE, BLOCK_COUNT>
{
    fn default() -> Self {
        Self::new()
    }
}

/// RAII handle for a block allocated from a FixedPool.
pub struct PoolHandle<'a, const BLOCK_SIZE: usize, const BLOCK_COUNT: usize> {
    pool: &'a FixedPool<BLOCK_SIZE, BLOCK_COUNT>,
    ptr: NonNull<u8>,
}

impl<'a, const BLOCK_SIZE: usize, const BLOCK_COUNT: usize>
    PoolHandle<'a, BLOCK_SIZE, BLOCK_COUNT>
{
    /// Get the raw pointer to the block.
    pub fn as_ptr(&self) -> *mut u8 {
        self.ptr.as_ptr()
    }

    /// Get the block as a typed reference.
    /// # Safety
    /// Caller must ensure T fits in BLOCK_SIZE and is properly aligned.
    pub unsafe fn as_ref<T>(&self) -> &T {
        &*(self.ptr.as_ptr() as *const T)
    }

    /// Get the block as a mutable typed reference.
    /// # Safety
    /// Caller must ensure T fits in BLOCK_SIZE and is properly aligned.
    pub unsafe fn as_mut<T>(&mut self) -> &mut T {
        &mut *(self.ptr.as_ptr() as *mut T)
    }
}

impl<const BLOCK_SIZE: usize, const BLOCK_COUNT: usize> Drop
    for PoolHandle<'_, BLOCK_SIZE, BLOCK_COUNT>
{
    fn drop(&mut self) {
        self.pool.deallocate(self.ptr.as_ptr());
    }
}

//=============================================================================
// ArenaAllocator - Bump allocator with reset capability
//=============================================================================

/// A fast bump allocator that resets all allocations at once.
/// Does NOT call destructors on reset - use only for trivial types or
/// manually manage cleanup.
pub struct ArenaAllocator {
    data: NonNull<u8>,
    capacity: usize,
    offset: AtomicUsize,
}

// SAFETY: ArenaAllocator uses atomic operations for thread safety
unsafe impl Send for ArenaAllocator {}
unsafe impl Sync for ArenaAllocator {}

impl ArenaAllocator {
    /// Create a new arena with the given capacity.
    pub fn new(capacity: usize) -> Self {
        let layout = Layout::from_size_align(capacity, 64).expect("Invalid layout");
        let ptr = unsafe { alloc(layout) };
        let data = NonNull::new(ptr).expect("Allocation failed");

        Self {
            data,
            capacity,
            offset: AtomicUsize::new(0),
        }
    }

    /// Allocate space for a value of type T.
    /// Returns None if the arena is exhausted.
    pub fn allocate<T>(&self) -> Option<NonNull<T>> {
        let size = size_of::<T>();
        let align = align_of::<T>();

        loop {
            let current = self.offset.load(Ordering::Relaxed);
            let aligned = (current + align - 1) & !(align - 1);

            if aligned + size > self.capacity {
                return None;
            }

            if self
                .offset
                .compare_exchange(current, aligned + size, Ordering::Relaxed, Ordering::Relaxed)
                .is_ok()
            {
                let ptr = unsafe { self.data.as_ptr().add(aligned) as *mut T };
                return NonNull::new(ptr);
            }
        }
    }

    /// Allocate and initialize a value.
    pub fn create<T>(&self, value: T) -> Option<&mut T> {
        let ptr = self.allocate::<T>()?;
        unsafe {
            ptr.as_ptr().write(value);
            Some(&mut *ptr.as_ptr())
        }
    }

    /// Allocate a slice of the given length.
    pub fn allocate_slice<T>(&self, len: usize) -> Option<NonNull<[T]>> {
        let size = size_of::<T>() * len;
        let align = align_of::<T>();

        loop {
            let current = self.offset.load(Ordering::Relaxed);
            let aligned = (current + align - 1) & !(align - 1);

            if aligned + size > self.capacity {
                return None;
            }

            if self
                .offset
                .compare_exchange(current, aligned + size, Ordering::Relaxed, Ordering::Relaxed)
                .is_ok()
            {
                let ptr = unsafe { self.data.as_ptr().add(aligned) as *mut T };
                let slice = std::ptr::slice_from_raw_parts_mut(ptr, len);
                return NonNull::new(slice);
            }
        }
    }

    /// Reset the arena, making all memory available again.
    /// # Safety
    /// Does not call destructors! Only use with types that don't need cleanup.
    pub fn reset(&self) {
        self.offset.store(0, Ordering::Relaxed);
    }

    /// Get the current used bytes.
    pub fn used(&self) -> usize {
        self.offset.load(Ordering::Relaxed)
    }

    /// Get the total capacity.
    pub fn capacity(&self) -> usize {
        self.capacity
    }

    /// Get remaining capacity.
    pub fn remaining(&self) -> usize {
        self.capacity.saturating_sub(self.used())
    }
}

impl Drop for ArenaAllocator {
    fn drop(&mut self) {
        let layout = Layout::from_size_align(self.capacity, 64).unwrap();
        unsafe {
            dealloc(self.data.as_ptr(), layout);
        }
    }
}

//=============================================================================
// TypedArena - Arena with proper Drop semantics for a single type
//=============================================================================

/// An arena allocator that properly drops allocated values.
/// Unlike ArenaAllocator, this calls destructors on drop.
pub struct TypedArena<T> {
    chunks: Mutex<Vec<Box<[MaybeUninit<T>]>>>,
    current: Mutex<CurrentChunk<T>>,
}

struct CurrentChunk<T> {
    ptr: *mut MaybeUninit<T>,
    end: *mut MaybeUninit<T>,
    allocated: Vec<*mut T>,
}

// SAFETY: Mutex provides synchronization
unsafe impl<T: Send> Send for TypedArena<T> {}
unsafe impl<T: Send> Sync for TypedArena<T> {}
unsafe impl<T: Send> Send for CurrentChunk<T> {}
unsafe impl<T: Send> Sync for CurrentChunk<T> {}

impl<T> TypedArena<T> {
    const INITIAL_CAPACITY: usize = 8;

    /// Create a new typed arena.
    pub fn new() -> Self {
        let chunk: Box<[MaybeUninit<T>]> =
            (0..Self::INITIAL_CAPACITY).map(|_| MaybeUninit::uninit()).collect();
        let ptr = chunk.as_ptr() as *mut MaybeUninit<T>;
        let end = unsafe { ptr.add(Self::INITIAL_CAPACITY) };

        Self {
            chunks: Mutex::new(vec![chunk]),
            current: Mutex::new(CurrentChunk {
                ptr,
                end,
                allocated: Vec::new(),
            }),
        }
    }

    /// Allocate a value in the arena.
    pub fn alloc(&self, value: T) -> &mut T {
        let mut current = self.current.lock();

        if current.ptr == current.end {
            self.grow(&mut current);
        }

        let ptr = current.ptr;
        current.ptr = unsafe { current.ptr.add(1) };

        unsafe {
            (*ptr).write(value);
            let result = (*ptr).assume_init_mut();
            current.allocated.push(result as *mut T);
            result
        }
    }

    fn grow(&self, current: &mut CurrentChunk<T>) {
        let mut chunks = self.chunks.lock();
        let new_capacity = chunks.last().map_or(Self::INITIAL_CAPACITY, |c| c.len() * 2);

        let chunk: Box<[MaybeUninit<T>]> =
            (0..new_capacity).map(|_| MaybeUninit::uninit()).collect();
        let ptr = chunk.as_ptr() as *mut MaybeUninit<T>;
        let end = unsafe { ptr.add(new_capacity) };

        chunks.push(chunk);
        current.ptr = ptr;
        current.end = end;
    }
}

impl<T> Default for TypedArena<T> {
    fn default() -> Self {
        Self::new()
    }
}

impl<T> Drop for TypedArena<T> {
    fn drop(&mut self) {
        let current = self.current.get_mut();
        for ptr in current.allocated.drain(..) {
            unsafe {
                std::ptr::drop_in_place(ptr);
            }
        }
    }
}

//=============================================================================
// ScopedArena - Scoped allocation within an arena
//=============================================================================

/// A scoped view of an arena that resets on drop.
/// WARNING: Does not call destructors!
pub struct ScopedArena<'a> {
    arena: &'a ArenaAllocator,
    saved_offset: usize,
    _marker: PhantomData<&'a mut ()>,
}

impl<'a> ScopedArena<'a> {
    /// Create a new scoped arena view.
    pub fn new(arena: &'a ArenaAllocator) -> Self {
        Self {
            arena,
            saved_offset: arena.used(),
            _marker: PhantomData,
        }
    }

    /// Allocate a value in this scope.
    pub fn create<T>(&self, value: T) -> Option<&mut T> {
        self.arena.create(value)
    }
}

impl Drop for ScopedArena<'_> {
    fn drop(&mut self) {
        // Reset to saved offset
        self.arena
            .offset
            .store(self.saved_offset, Ordering::Relaxed);
    }
}
