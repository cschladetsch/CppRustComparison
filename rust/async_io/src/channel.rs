//! Async channel implementations

use std::collections::VecDeque;
use std::sync::atomic::{AtomicBool, AtomicUsize, Ordering};
use std::sync::Arc;
use parking_lot::Mutex;
use tokio::sync::Notify;

//=============================================================================
// Bounded Channel (similar to C++ AsyncChannel)
//=============================================================================

/// A bounded async channel with backpressure.
pub struct BoundedChannel<T> {
    #[allow(dead_code)]
    inner: Arc<ChannelInner<T>>,
}

struct ChannelInner<T> {
    buffer: Mutex<VecDeque<T>>,
    capacity: usize,
    closed: AtomicBool,
    send_notify: Notify,
    recv_notify: Notify,
    sender_count: AtomicUsize,
    receiver_count: AtomicUsize,
}

impl<T> BoundedChannel<T> {
    /// Create a new bounded channel with the given capacity.
    pub fn new(capacity: usize) -> (Sender<T>, Receiver<T>) {
        let inner = Arc::new(ChannelInner {
            buffer: Mutex::new(VecDeque::with_capacity(capacity)),
            capacity,
            closed: AtomicBool::new(false),
            send_notify: Notify::new(),
            recv_notify: Notify::new(),
            sender_count: AtomicUsize::new(1),
            receiver_count: AtomicUsize::new(1),
        });

        (
            Sender {
                inner: Arc::clone(&inner),
            },
            Receiver { inner },
        )
    }
}

/// Sending half of a bounded channel.
pub struct Sender<T> {
    inner: Arc<ChannelInner<T>>,
}

impl<T> Clone for Sender<T> {
    fn clone(&self) -> Self {
        self.inner.sender_count.fetch_add(1, Ordering::Relaxed);
        Self {
            inner: Arc::clone(&self.inner),
        }
    }
}

impl<T> Drop for Sender<T> {
    fn drop(&mut self) {
        if self.inner.sender_count.fetch_sub(1, Ordering::Relaxed) == 1 {
            // Last sender dropped, close the channel
            self.inner.closed.store(true, Ordering::Release);
            self.inner.recv_notify.notify_waiters();
        }
    }
}

impl<T> Sender<T> {
    /// Send a value, waiting if the channel is full.
    pub async fn send(&self, value: T) -> Result<(), SendError<T>> {
        loop {
            if self.inner.closed.load(Ordering::Acquire) {
                return Err(SendError(value));
            }

            {
                let mut buffer = self.inner.buffer.lock();
                if buffer.len() < self.inner.capacity {
                    buffer.push_back(value);
                    drop(buffer);
                    self.inner.recv_notify.notify_one();
                    return Ok(());
                }
            }

            self.inner.send_notify.notified().await;
        }
    }

    /// Try to send a value without waiting.
    pub fn try_send(&self, value: T) -> Result<(), TrySendError<T>> {
        if self.inner.closed.load(Ordering::Acquire) {
            return Err(TrySendError::Closed(value));
        }

        let mut buffer = self.inner.buffer.lock();
        if buffer.len() < self.inner.capacity {
            buffer.push_back(value);
            drop(buffer);
            self.inner.recv_notify.notify_one();
            Ok(())
        } else {
            Err(TrySendError::Full(value))
        }
    }

    /// Check if the channel is closed.
    pub fn is_closed(&self) -> bool {
        self.inner.closed.load(Ordering::Acquire)
    }
}

/// Receiving half of a bounded channel.
pub struct Receiver<T> {
    inner: Arc<ChannelInner<T>>,
}

impl<T> Clone for Receiver<T> {
    fn clone(&self) -> Self {
        self.inner.receiver_count.fetch_add(1, Ordering::Relaxed);
        Self {
            inner: Arc::clone(&self.inner),
        }
    }
}

impl<T> Drop for Receiver<T> {
    fn drop(&mut self) {
        if self.inner.receiver_count.fetch_sub(1, Ordering::Relaxed) == 1 {
            // Last receiver dropped, close the channel
            self.inner.closed.store(true, Ordering::Release);
            self.inner.send_notify.notify_waiters();
        }
    }
}

impl<T> Receiver<T> {
    /// Receive a value, waiting if the channel is empty.
    pub async fn recv(&self) -> Option<T> {
        loop {
            {
                let mut buffer = self.inner.buffer.lock();
                if let Some(value) = buffer.pop_front() {
                    drop(buffer);
                    self.inner.send_notify.notify_one();
                    return Some(value);
                }

                if self.inner.closed.load(Ordering::Acquire)
                    && self.inner.sender_count.load(Ordering::Relaxed) == 0
                {
                    return None;
                }
            }

            self.inner.recv_notify.notified().await;
        }
    }

    /// Try to receive a value without waiting.
    pub fn try_recv(&self) -> Result<T, TryRecvError> {
        let mut buffer = self.inner.buffer.lock();
        if let Some(value) = buffer.pop_front() {
            drop(buffer);
            self.inner.send_notify.notify_one();
            Ok(value)
        } else if self.inner.closed.load(Ordering::Acquire) {
            Err(TryRecvError::Closed)
        } else {
            Err(TryRecvError::Empty)
        }
    }

    /// Check if the channel is empty.
    pub fn is_empty(&self) -> bool {
        self.inner.buffer.lock().is_empty()
    }

    /// Check if the channel is closed.
    pub fn is_closed(&self) -> bool {
        self.inner.closed.load(Ordering::Acquire)
    }
}

//=============================================================================
// Error Types
//=============================================================================

/// Error returned when sending fails because the channel is closed.
#[derive(Debug)]
pub struct SendError<T>(pub T);

/// Error returned when try_send fails.
#[derive(Debug)]
pub enum TrySendError<T> {
    Full(T),
    Closed(T),
}

/// Error returned when try_recv fails.
#[derive(Debug)]
pub enum TryRecvError {
    Empty,
    Closed,
}

//=============================================================================
// Oneshot Channel
//=============================================================================

/// A oneshot channel for sending a single value.
pub struct OneshotChannel<T> {
    #[allow(dead_code)]
    inner: Arc<OneshotInner<T>>,
}

struct OneshotInner<T> {
    value: Mutex<Option<T>>,
    notify: Notify,
    consumed: AtomicBool,
}

impl<T> OneshotChannel<T> {
    pub fn new() -> (OneshotSender<T>, OneshotReceiver<T>) {
        let inner = Arc::new(OneshotInner {
            value: Mutex::new(None),
            notify: Notify::new(),
            consumed: AtomicBool::new(false),
        });

        (
            OneshotSender {
                inner: Arc::clone(&inner),
            },
            OneshotReceiver { inner },
        )
    }
}

impl<T> Default for OneshotChannel<T> {
    fn default() -> Self {
        let inner = Arc::new(OneshotInner {
            value: Mutex::new(None),
            notify: Notify::new(),
            consumed: AtomicBool::new(false),
        });
        Self { inner }
    }
}

/// Sending half of a oneshot channel.
pub struct OneshotSender<T> {
    inner: Arc<OneshotInner<T>>,
}

impl<T> OneshotSender<T> {
    pub fn send(self, value: T) -> Result<(), T> {
        if self.inner.consumed.load(Ordering::Acquire) {
            return Err(value);
        }

        *self.inner.value.lock() = Some(value);
        self.inner.notify.notify_one();
        Ok(())
    }
}

/// Receiving half of a oneshot channel.
pub struct OneshotReceiver<T> {
    inner: Arc<OneshotInner<T>>,
}

impl<T> OneshotReceiver<T> {
    pub async fn recv(self) -> Option<T> {
        loop {
            {
                let mut value = self.inner.value.lock();
                if value.is_some() {
                    self.inner.consumed.store(true, Ordering::Release);
                    return value.take();
                }
            }

            self.inner.notify.notified().await;
        }
    }

    pub fn try_recv(&self) -> Option<T> {
        let mut value = self.inner.value.lock();
        if value.is_some() {
            self.inner.consumed.store(true, Ordering::Release);
            value.take()
        } else {
            None
        }
    }
}

//=============================================================================
// Tests
//=============================================================================

#[cfg(test)]
mod tests {
    use super::*;
    use tokio::runtime::Runtime;

    #[test]
    fn test_bounded_channel() {
        let rt = Runtime::new().unwrap();
        rt.block_on(async {
            let (tx, rx) = BoundedChannel::<i32>::new(2);

            tx.send(1).await.unwrap();
            tx.send(2).await.unwrap();

            assert_eq!(rx.recv().await, Some(1));
            assert_eq!(rx.recv().await, Some(2));
        });
    }

    #[test]
    fn test_oneshot_channel() {
        let rt = Runtime::new().unwrap();
        rt.block_on(async {
            let (tx, rx) = OneshotChannel::<i32>::new();

            tx.send(42).unwrap();
            assert_eq!(rx.recv().await, Some(42));
        });
    }
}
