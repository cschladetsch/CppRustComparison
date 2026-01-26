//! Scheduler utilities for async Rust

use std::future::Future;
use std::pin::Pin;
use std::sync::atomic::{AtomicU64, AtomicUsize, Ordering};
use std::sync::Arc;
use std::task::{Context, Poll, Waker};
use std::time::{Duration, Instant};
use tokio::sync::Notify;

//=============================================================================
// Scheduler Metrics
//=============================================================================

/// Metrics for the scheduler.
#[derive(Debug, Default)]
pub struct SchedulerMetrics {
    pub tasks_spawned: AtomicU64,
    pub tasks_completed: AtomicU64,
    pub total_wait_time_ns: AtomicU64,
}

impl SchedulerMetrics {
    pub fn new() -> Self {
        Self::default()
    }

    pub fn record_spawn(&self) {
        self.tasks_spawned.fetch_add(1, Ordering::Relaxed);
    }

    pub fn record_complete(&self) {
        self.tasks_completed.fetch_add(1, Ordering::Relaxed);
    }

    pub fn record_wait(&self, ns: u64) {
        self.total_wait_time_ns.fetch_add(ns, Ordering::Relaxed);
    }
}

//=============================================================================
// Simple Task Spawner
//=============================================================================

/// A simple task spawner that tracks metrics.
pub struct TaskSpawner {
    metrics: Arc<SchedulerMetrics>,
    active_tasks: Arc<AtomicUsize>,
}

impl TaskSpawner {
    pub fn new() -> Self {
        Self {
            metrics: Arc::new(SchedulerMetrics::new()),
            active_tasks: Arc::new(AtomicUsize::new(0)),
        }
    }

    pub fn spawn<F>(&self, future: F) -> tokio::task::JoinHandle<F::Output>
    where
        F: Future + Send + 'static,
        F::Output: Send + 'static,
    {
        self.metrics.record_spawn();
        self.active_tasks.fetch_add(1, Ordering::Relaxed);

        let metrics = Arc::clone(&self.metrics);
        let active_tasks = Arc::clone(&self.active_tasks);

        tokio::spawn(async move {
            let result = future.await;
            metrics.record_complete();
            active_tasks.fetch_sub(1, Ordering::Relaxed);
            result
        })
    }

    pub fn active_tasks(&self) -> usize {
        self.active_tasks.load(Ordering::Relaxed)
    }

    pub fn metrics(&self) -> &SchedulerMetrics {
        &self.metrics
    }
}

impl Default for TaskSpawner {
    fn default() -> Self {
        Self::new()
    }
}

//=============================================================================
// Rate Limiter
//=============================================================================

/// A rate limiter for controlling task execution rate.
pub struct RateLimiter {
    permits: Arc<tokio::sync::Semaphore>,
    interval: Duration,
}

impl RateLimiter {
    /// Create a new rate limiter with the given number of permits per interval.
    pub fn new(permits_per_interval: usize, interval: Duration) -> Self {
        let permits = Arc::new(tokio::sync::Semaphore::new(permits_per_interval));
        let permits_clone = Arc::clone(&permits);

        // Spawn a task to replenish permits
        tokio::spawn(async move {
            loop {
                tokio::time::sleep(interval).await;
                permits_clone.add_permits(permits_per_interval);
            }
        });

        Self { permits, interval }
    }

    /// Wait for a permit.
    pub async fn acquire(&self) {
        let _ = self.permits.acquire().await;
    }

    /// Try to acquire a permit without waiting.
    pub fn try_acquire(&self) -> bool {
        self.permits.try_acquire().is_ok()
    }
}

//=============================================================================
// Deadline Future
//=============================================================================

/// A future that must complete before a deadline.
pub struct Deadline<F> {
    inner: F,
    deadline: Instant,
}

impl<F: Future + Unpin> Deadline<F> {
    pub fn new(future: F, timeout: Duration) -> Self {
        Self {
            inner: future,
            deadline: Instant::now() + timeout,
        }
    }
}

impl<F: Future + Unpin> Future for Deadline<F> {
    type Output = Result<F::Output, ()>;

    fn poll(mut self: Pin<&mut Self>, cx: &mut Context<'_>) -> Poll<Self::Output> {
        if Instant::now() >= self.deadline {
            return Poll::Ready(Err(()));
        }

        match Pin::new(&mut self.inner).poll(cx) {
            Poll::Ready(result) => Poll::Ready(Ok(result)),
            Poll::Pending => Poll::Pending,
        }
    }
}

//=============================================================================
// Cooperative Yielding
//=============================================================================

/// A yield point that allows other tasks to run.
pub struct YieldNow {
    yielded: bool,
}

impl YieldNow {
    pub fn new() -> Self {
        Self { yielded: false }
    }
}

impl Default for YieldNow {
    fn default() -> Self {
        Self::new()
    }
}

impl Future for YieldNow {
    type Output = ();

    fn poll(mut self: Pin<&mut Self>, cx: &mut Context<'_>) -> Poll<Self::Output> {
        if self.yielded {
            Poll::Ready(())
        } else {
            self.yielded = true;
            cx.waker().wake_by_ref();
            Poll::Pending
        }
    }
}

/// Yield to allow other tasks to run.
pub fn yield_now() -> YieldNow {
    YieldNow::new()
}

//=============================================================================
// Broadcast Notification
//=============================================================================

/// A broadcast notification that can wake multiple waiters.
pub struct BroadcastNotify {
    notify: Notify,
    waiters: AtomicUsize,
}

impl BroadcastNotify {
    pub fn new() -> Self {
        Self {
            notify: Notify::new(),
            waiters: AtomicUsize::new(0),
        }
    }

    pub async fn wait(&self) {
        self.waiters.fetch_add(1, Ordering::Relaxed);
        self.notify.notified().await;
        self.waiters.fetch_sub(1, Ordering::Relaxed);
    }

    pub fn notify_all(&self) {
        let count = self.waiters.load(Ordering::Relaxed);
        for _ in 0..count {
            self.notify.notify_one();
        }
    }

    pub fn notify_one(&self) {
        self.notify.notify_one();
    }

    pub fn waiter_count(&self) -> usize {
        self.waiters.load(Ordering::Relaxed)
    }
}

impl Default for BroadcastNotify {
    fn default() -> Self {
        Self::new()
    }
}

//=============================================================================
// Task Group
//=============================================================================

/// A group of tasks that can be awaited together.
pub struct TaskGroup<T> {
    handles: Vec<tokio::task::JoinHandle<T>>,
}

impl<T: Send + 'static> TaskGroup<T> {
    pub fn new() -> Self {
        Self { handles: Vec::new() }
    }

    pub fn spawn<F>(&mut self, future: F)
    where
        F: Future<Output = T> + Send + 'static,
    {
        self.handles.push(tokio::spawn(future));
    }

    pub async fn join_all(self) -> Vec<Result<T, tokio::task::JoinError>> {
        let mut results = Vec::with_capacity(self.handles.len());
        for handle in self.handles {
            results.push(handle.await);
        }
        results
    }

    pub fn len(&self) -> usize {
        self.handles.len()
    }

    pub fn is_empty(&self) -> bool {
        self.handles.is_empty()
    }
}

impl<T: Send + 'static> Default for TaskGroup<T> {
    fn default() -> Self {
        Self::new()
    }
}

//=============================================================================
// Timed Future Wrapper
//=============================================================================

/// Wraps a future to measure its execution time.
pub struct Timed<F> {
    inner: F,
}

impl<F: Future + Unpin> Timed<F> {
    pub fn new(future: F) -> Self {
        Self { inner: future }
    }
}

impl<F: Future + Unpin> Future for Timed<F> {
    type Output = (F::Output, Duration);

    fn poll(mut self: Pin<&mut Self>, cx: &mut Context<'_>) -> Poll<Self::Output> {
        let start = Instant::now();
        match Pin::new(&mut self.inner).poll(cx) {
            Poll::Ready(result) => Poll::Ready((result, start.elapsed())),
            Poll::Pending => Poll::Pending,
        }
    }
}

/// Time a future's execution.
pub fn timed<F: Future + Unpin>(future: F) -> Timed<F> {
    Timed::new(future)
}

/// Measure async execution time.
pub async fn measure_async<F, T>(f: F) -> (T, Duration)
where
    F: Future<Output = T>,
{
    let start = Instant::now();
    let result = f.await;
    (result, start.elapsed())
}
