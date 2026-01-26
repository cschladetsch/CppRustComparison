//! Lock-free ring buffer implementations in Rust
//!
//! Provides SPSC (Single Producer, Single Consumer) and MPMC
//! (Multi Producer, Multi Consumer) ring buffers using atomic operations.

use std::cell::UnsafeCell;
use std::mem::MaybeUninit;
use std::sync::atomic::{AtomicUsize, Ordering};

//=============================================================================
// SPSC Ring Buffer - Single Producer, Single Consumer
//=============================================================================

/// A lock-free single-producer, single-consumer ring buffer.
///
/// Uses acquire-release semantics for synchronization between producer and consumer.
/// Capacity must be a power of 2.
pub struct SpscRingBuffer<T, const CAPACITY: usize> {
    buffer: Box<[UnsafeCell<MaybeUninit<T>>; CAPACITY]>,
    head: CachePadded<AtomicUsize>,
    tail: CachePadded<AtomicUsize>,
}

// SAFETY: SpscRingBuffer can be sent between threads as long as T is Send
unsafe impl<T: Send, const CAPACITY: usize> Send for SpscRingBuffer<T, CAPACITY> {}
// SAFETY: SpscRingBuffer can be shared between threads (one producer, one consumer)
unsafe impl<T: Send, const CAPACITY: usize> Sync for SpscRingBuffer<T, CAPACITY> {}

impl<T, const CAPACITY: usize> SpscRingBuffer<T, CAPACITY> {
    const MASK: usize = CAPACITY - 1;

    /// Create a new SPSC ring buffer.
    ///
    /// # Panics
    /// Panics if CAPACITY is not a power of 2 or is 0.
    pub fn new() -> Self {
        assert!(CAPACITY > 0, "Capacity must be positive");
        assert!(
            CAPACITY.is_power_of_two(),
            "Capacity must be a power of 2"
        );

        // Initialize buffer with uninitialized memory
        let buffer: Box<[UnsafeCell<MaybeUninit<T>>; CAPACITY]> = {
            let mut vec = Vec::with_capacity(CAPACITY);
            for _ in 0..CAPACITY {
                vec.push(UnsafeCell::new(MaybeUninit::uninit()));
            }
            vec.try_into().unwrap_or_else(|_| unreachable!())
        };

        Self {
            buffer,
            head: CachePadded(AtomicUsize::new(0)),
            tail: CachePadded(AtomicUsize::new(0)),
        }
    }

    /// Push an item into the buffer.
    ///
    /// Returns `true` if successful, `false` if the buffer is full.
    pub fn push(&self, item: T) -> bool {
        let head = self.head.0.load(Ordering::Relaxed);
        let next_head = (head + 1) & Self::MASK;

        if next_head == self.tail.0.load(Ordering::Acquire) {
            return false; // Full
        }

        // SAFETY: We have exclusive access to this slot (producer owns head)
        unsafe {
            (*self.buffer[head].get()).write(item);
        }

        self.head.0.store(next_head, Ordering::Release);
        true
    }

    /// Pop an item from the buffer.
    ///
    /// Returns `None` if the buffer is empty.
    pub fn pop(&self) -> Option<T> {
        let tail = self.tail.0.load(Ordering::Relaxed);

        if tail == self.head.0.load(Ordering::Acquire) {
            return None; // Empty
        }

        // SAFETY: We have exclusive access to this slot (consumer owns tail)
        let item = unsafe { (*self.buffer[tail].get()).assume_init_read() };

        self.tail.0.store((tail + 1) & Self::MASK, Ordering::Release);
        Some(item)
    }

    /// Check if the buffer is empty.
    pub fn is_empty(&self) -> bool {
        self.head.0.load(Ordering::Acquire) == self.tail.0.load(Ordering::Acquire)
    }

    /// Get the current number of items in the buffer.
    pub fn len(&self) -> usize {
        let head = self.head.0.load(Ordering::Acquire);
        let tail = self.tail.0.load(Ordering::Acquire);
        (head.wrapping_sub(tail)) & Self::MASK
    }

    /// Get the capacity (maximum number of items - 1).
    pub const fn capacity(&self) -> usize {
        CAPACITY - 1
    }
}

impl<T, const CAPACITY: usize> Default for SpscRingBuffer<T, CAPACITY> {
    fn default() -> Self {
        Self::new()
    }
}

impl<T, const CAPACITY: usize> Drop for SpscRingBuffer<T, CAPACITY> {
    fn drop(&mut self) {
        // Drop all remaining items
        while self.pop().is_some() {}
    }
}

//=============================================================================
// MPMC Ring Buffer - Multi Producer, Multi Consumer
//=============================================================================

/// A lock-free multi-producer, multi-consumer ring buffer.
///
/// Uses sequence numbers and CAS operations for synchronization.
pub struct MpmcRingBuffer<T, const CAPACITY: usize> {
    cells: Box<[Cell<T>; CAPACITY]>,
    enqueue_pos: CachePadded<AtomicUsize>,
    dequeue_pos: CachePadded<AtomicUsize>,
}

struct Cell<T> {
    sequence: AtomicUsize,
    data: UnsafeCell<MaybeUninit<T>>,
}

unsafe impl<T: Send, const CAPACITY: usize> Send for MpmcRingBuffer<T, CAPACITY> {}
unsafe impl<T: Send, const CAPACITY: usize> Sync for MpmcRingBuffer<T, CAPACITY> {}

impl<T, const CAPACITY: usize> MpmcRingBuffer<T, CAPACITY> {
    const MASK: usize = CAPACITY - 1;

    /// Create a new MPMC ring buffer.
    pub fn new() -> Self {
        assert!(CAPACITY > 0, "Capacity must be positive");
        assert!(
            CAPACITY.is_power_of_two(),
            "Capacity must be a power of 2"
        );

        let cells: Box<[Cell<T>; CAPACITY]> = {
            let mut vec = Vec::with_capacity(CAPACITY);
            for i in 0..CAPACITY {
                vec.push(Cell {
                    sequence: AtomicUsize::new(i),
                    data: UnsafeCell::new(MaybeUninit::uninit()),
                });
            }
            vec.try_into().unwrap_or_else(|_| unreachable!())
        };

        Self {
            cells,
            enqueue_pos: CachePadded(AtomicUsize::new(0)),
            dequeue_pos: CachePadded(AtomicUsize::new(0)),
        }
    }

    /// Push an item into the buffer.
    pub fn push(&self, item: T) -> bool {
        let mut pos = self.enqueue_pos.0.load(Ordering::Relaxed);

        loop {
            let cell = &self.cells[pos & Self::MASK];
            let seq = cell.sequence.load(Ordering::Acquire);
            let diff = seq as isize - pos as isize;

            if diff == 0 {
                match self.enqueue_pos.0.compare_exchange_weak(
                    pos,
                    pos.wrapping_add(1),
                    Ordering::Relaxed,
                    Ordering::Relaxed,
                ) {
                    Ok(_) => {
                        // SAFETY: We've acquired exclusive access to this cell
                        unsafe {
                            (*cell.data.get()).write(item);
                        }
                        cell.sequence.store(pos.wrapping_add(1), Ordering::Release);
                        return true;
                    }
                    Err(p) => pos = p,
                }
            } else if diff < 0 {
                return false; // Full
            } else {
                pos = self.enqueue_pos.0.load(Ordering::Relaxed);
            }
        }
    }

    /// Pop an item from the buffer.
    pub fn pop(&self) -> Option<T> {
        let mut pos = self.dequeue_pos.0.load(Ordering::Relaxed);

        loop {
            let cell = &self.cells[pos & Self::MASK];
            let seq = cell.sequence.load(Ordering::Acquire);
            let diff = seq as isize - (pos.wrapping_add(1)) as isize;

            if diff == 0 {
                match self.dequeue_pos.0.compare_exchange_weak(
                    pos,
                    pos.wrapping_add(1),
                    Ordering::Relaxed,
                    Ordering::Relaxed,
                ) {
                    Ok(_) => {
                        // SAFETY: We've acquired exclusive access to this cell
                        let item = unsafe { (*cell.data.get()).assume_init_read() };
                        cell.sequence
                            .store(pos.wrapping_add(CAPACITY), Ordering::Release);
                        return Some(item);
                    }
                    Err(p) => pos = p,
                }
            } else if diff < 0 {
                return None; // Empty
            } else {
                pos = self.dequeue_pos.0.load(Ordering::Relaxed);
            }
        }
    }

    /// Check if the buffer is empty.
    pub fn is_empty(&self) -> bool {
        let pos = self.dequeue_pos.0.load(Ordering::Relaxed);
        let cell = &self.cells[pos & Self::MASK];
        let seq = cell.sequence.load(Ordering::Acquire);
        (seq as isize - (pos.wrapping_add(1)) as isize) < 0
    }

    /// Get the capacity.
    pub const fn capacity(&self) -> usize {
        CAPACITY
    }
}

impl<T, const CAPACITY: usize> Default for MpmcRingBuffer<T, CAPACITY> {
    fn default() -> Self {
        Self::new()
    }
}

impl<T, const CAPACITY: usize> Drop for MpmcRingBuffer<T, CAPACITY> {
    fn drop(&mut self) {
        while self.pop().is_some() {}
    }
}

//=============================================================================
// Cache Line Padding
//=============================================================================

/// Wrapper to prevent false sharing by padding to cache line size.
#[repr(align(64))]
struct CachePadded<T>(T);

//=============================================================================
// Latency Statistics
//=============================================================================

/// Statistics for latency measurements.
#[derive(Debug, Clone, Default)]
pub struct LatencyStats {
    pub p50_ns: f64,
    pub p95_ns: f64,
    pub p99_ns: f64,
    pub mean_ns: f64,
    pub min_ns: f64,
    pub max_ns: f64,
    pub samples: usize,
}

impl LatencyStats {
    /// Calculate statistics from a vector of samples (in nanoseconds).
    pub fn from_samples(samples: &mut Vec<f64>) -> Self {
        if samples.is_empty() {
            return Self::default();
        }

        samples.sort_by(|a, b| a.partial_cmp(b).unwrap());
        let n = samples.len();
        let sum: f64 = samples.iter().sum();

        Self {
            p50_ns: samples[n * 50 / 100],
            p95_ns: samples[n * 95 / 100],
            p99_ns: samples[n * 99 / 100],
            mean_ns: sum / n as f64,
            min_ns: samples[0],
            max_ns: samples[n - 1],
            samples: n,
        }
    }
}

//=============================================================================
// Tests
//=============================================================================

#[cfg(test)]
mod tests {
    use super::*;
    use std::sync::Arc;
    use std::thread;

    #[test]
    fn test_spsc_basic() {
        let buffer: SpscRingBuffer<i32, 8> = SpscRingBuffer::new();

        assert!(buffer.is_empty());
        assert_eq!(buffer.len(), 0);

        for i in 0..7 {
            assert!(buffer.push(i));
        }

        assert_eq!(buffer.len(), 7);
        assert!(!buffer.is_empty());
        assert!(!buffer.push(100)); // Full

        for i in 0..7 {
            assert_eq!(buffer.pop(), Some(i));
        }

        assert!(buffer.is_empty());
        assert_eq!(buffer.pop(), None);
    }

    #[test]
    fn test_spsc_threaded() {
        let buffer = Arc::new(SpscRingBuffer::<u64, 1024>::new());
        let buffer_clone = Arc::clone(&buffer);
        const NUM_ITEMS: u64 = 100_000;

        let producer = thread::spawn(move || {
            for i in 0..NUM_ITEMS {
                while !buffer_clone.push(i) {
                    thread::yield_now();
                }
            }
        });

        let mut consumed = Vec::with_capacity(NUM_ITEMS as usize);
        while consumed.len() < NUM_ITEMS as usize {
            if let Some(val) = buffer.pop() {
                consumed.push(val);
            }
        }

        producer.join().unwrap();

        assert_eq!(consumed.len(), NUM_ITEMS as usize);
        for (i, &val) in consumed.iter().enumerate() {
            assert_eq!(val, i as u64);
        }
    }

    #[test]
    fn test_mpmc_basic() {
        let buffer: MpmcRingBuffer<i32, 8> = MpmcRingBuffer::new();

        for i in 0..7 {
            assert!(buffer.push(i));
        }

        for i in 0..7 {
            assert_eq!(buffer.pop(), Some(i));
        }

        assert_eq!(buffer.pop(), None);
    }

    #[test]
    fn test_mpmc_threaded() {
        let buffer = Arc::new(MpmcRingBuffer::<u64, 1024>::new());
        const NUM_PRODUCERS: usize = 4;
        const NUM_CONSUMERS: usize = 4;
        const ITEMS_PER_PRODUCER: u64 = 10_000;

        let produced = Arc::new(AtomicUsize::new(0));
        let consumed = Arc::new(AtomicUsize::new(0));
        let done = Arc::new(std::sync::atomic::AtomicBool::new(false));

        let mut producers = vec![];
        let mut consumers = vec![];

        for p in 0..NUM_PRODUCERS {
            let buffer = Arc::clone(&buffer);
            let produced = Arc::clone(&produced);
            producers.push(thread::spawn(move || {
                for i in 0..ITEMS_PER_PRODUCER {
                    let value = (p as u64) * ITEMS_PER_PRODUCER + i;
                    while !buffer.push(value) {
                        thread::yield_now();
                    }
                    produced.fetch_add(1, Ordering::Relaxed);
                }
            }));
        }

        for _ in 0..NUM_CONSUMERS {
            let buffer = Arc::clone(&buffer);
            let consumed = Arc::clone(&consumed);
            let done = Arc::clone(&done);
            consumers.push(thread::spawn(move || {
                while !done.load(Ordering::Acquire)
                    || consumed.load(Ordering::Relaxed) < (NUM_PRODUCERS as u64 * ITEMS_PER_PRODUCER) as usize
                {
                    if buffer.pop().is_some() {
                        consumed.fetch_add(1, Ordering::Relaxed);
                    } else {
                        thread::yield_now();
                    }
                }
            }));
        }

        for p in producers {
            p.join().unwrap();
        }

        done.store(true, Ordering::Release);

        for c in consumers {
            c.join().unwrap();
        }

        assert_eq!(
            produced.load(Ordering::Relaxed),
            (NUM_PRODUCERS as u64 * ITEMS_PER_PRODUCER) as usize
        );
        assert_eq!(
            consumed.load(Ordering::Relaxed),
            (NUM_PRODUCERS as u64 * ITEMS_PER_PRODUCER) as usize
        );
    }
}
