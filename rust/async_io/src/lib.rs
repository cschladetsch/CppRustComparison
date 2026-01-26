//! Async I/O Pipeline implementations in Rust
//!
//! Demonstrates idiomatic async Rust using tokio.

pub mod pipeline;
pub mod scheduler;
pub mod channel;

pub use pipeline::*;
pub use scheduler::*;
pub use channel::*;

#[cfg(test)]
mod tests {
    use super::*;
    use tokio::runtime::Runtime;

    #[test]
    fn test_simple_async() {
        let rt = Runtime::new().unwrap();
        rt.block_on(async {
            let result = simple_task(41).await;
            assert_eq!(result, 42);
        });
    }

    #[test]
    fn test_chained_tasks() {
        let rt = Runtime::new().unwrap();
        rt.block_on(async {
            let result = chained_task(10).await;
            assert_eq!(result, 10);
        });
    }

    #[test]
    fn test_yielding_task() {
        let rt = Runtime::new().unwrap();
        rt.block_on(async {
            let result = yielding_task(5).await;
            assert_eq!(result, 0 + 1 + 2 + 3 + 4);
        });
    }

    async fn simple_task(x: i32) -> i32 {
        x + 1
    }

    async fn chained_task(depth: i32) -> i32 {
        if depth <= 0 {
            return 0;
        }
        let result = Box::pin(chained_task(depth - 1)).await;
        result + 1
    }

    async fn yielding_task(iterations: i32) -> i32 {
        let mut sum = 0;
        for i in 0..iterations {
            sum += i;
            tokio::task::yield_now().await;
        }
        sum
    }
}
