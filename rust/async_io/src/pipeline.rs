//! Async pipeline implementations

use std::future::Future;
use std::pin::Pin;
use std::sync::atomic::{AtomicU64, Ordering};
use std::sync::Arc;
use tokio::sync::mpsc;

//=============================================================================
// Pipeline Metrics
//=============================================================================

/// Metrics for pipeline operations.
#[derive(Debug, Default)]
pub struct PipelineMetrics {
    pub items_processed: AtomicU64,
    pub total_latency_ns: AtomicU64,
    pub memory_per_task: AtomicU64,
}

impl PipelineMetrics {
    pub fn new() -> Self {
        Self::default()
    }

    pub fn record(&self, latency_ns: u64) {
        self.items_processed.fetch_add(1, Ordering::Relaxed);
        self.total_latency_ns.fetch_add(latency_ns, Ordering::Relaxed);
    }

    pub fn avg_latency_us(&self) -> f64 {
        let count = self.items_processed.load(Ordering::Relaxed);
        if count == 0 {
            return 0.0;
        }
        self.total_latency_ns.load(Ordering::Relaxed) as f64 / count as f64 / 1000.0
    }
}

//=============================================================================
// Pipeline Stage
//=============================================================================

/// A pipeline stage that transforms inputs to outputs asynchronously.
pub struct PipelineStage<I, O, F>
where
    F: Fn(I) -> Pin<Box<dyn Future<Output = O> + Send>> + Send + Sync,
{
    input: mpsc::Receiver<I>,
    output: mpsc::Sender<O>,
    transform: F,
}

impl<I, O, F> PipelineStage<I, O, F>
where
    I: Send + 'static,
    O: Send + 'static,
    F: Fn(I) -> Pin<Box<dyn Future<Output = O> + Send>> + Send + Sync + 'static,
{
    pub fn new(input: mpsc::Receiver<I>, output: mpsc::Sender<O>, transform: F) -> Self {
        Self {
            input,
            output,
            transform,
        }
    }

    pub async fn run(mut self) {
        while let Some(item) = self.input.recv().await {
            let result = (self.transform)(item).await;
            if self.output.send(result).await.is_err() {
                break;
            }
        }
    }
}

//=============================================================================
// Simple Pipeline Builder
//=============================================================================

/// Builder for creating multi-stage pipelines.
pub struct Pipeline<T> {
    receiver: mpsc::Receiver<T>,
    sender: mpsc::Sender<T>,
}

impl<T: Send + 'static> Pipeline<T> {
    /// Create a new pipeline with the given channel capacity.
    pub fn new(capacity: usize) -> (mpsc::Sender<T>, Self) {
        let (sender, receiver) = mpsc::channel(capacity);
        let (out_sender, _out_receiver) = mpsc::channel(capacity);
        (
            sender,
            Self {
                receiver,
                sender: out_sender,
            },
        )
    }

    /// Add a transformation stage to the pipeline.
    pub fn map<O, F>(
        self,
        capacity: usize,
        transform: F,
    ) -> (Pipeline<O>, tokio::task::JoinHandle<()>)
    where
        O: Send + 'static,
        F: Fn(T) -> O + Send + Sync + Clone + 'static,
    {
        let (sender, receiver) = mpsc::channel(capacity);

        let stage_receiver = self.receiver;
        let stage_sender = sender.clone();

        let handle = tokio::spawn(async move {
            let mut recv = stage_receiver;
            while let Some(item) = recv.recv().await {
                let result = transform(item);
                if stage_sender.send(result).await.is_err() {
                    break;
                }
            }
        });

        (
            Pipeline {
                receiver,
                sender: self.sender,
            },
            handle,
        )
    }

    /// Consume the pipeline and collect results.
    pub async fn collect(mut self) -> Vec<T> {
        let mut results = Vec::new();
        while let Some(item) = self.receiver.recv().await {
            results.push(item);
        }
        results
    }
}

//=============================================================================
// Concurrent Request Handler
//=============================================================================

/// A concurrent request handler that processes requests in parallel.
pub struct RequestHandler<Req, Res> {
    sender: mpsc::Sender<(Req, tokio::sync::oneshot::Sender<Res>)>,
}

impl<Req, Res> Clone for RequestHandler<Req, Res> {
    fn clone(&self) -> Self {
        Self {
            sender: self.sender.clone(),
        }
    }
}

impl<Req: Send + 'static, Res: Send + 'static> RequestHandler<Req, Res> {
    /// Create a new request handler with the given number of workers.
    pub fn new<F, Fut>(workers: usize, capacity: usize, handler: F) -> Self
    where
        F: Fn(Req) -> Fut + Send + Sync + Clone + 'static,
        Fut: Future<Output = Res> + Send + 'static,
    {
        let (sender, receiver) = mpsc::channel::<(Req, tokio::sync::oneshot::Sender<Res>)>(capacity);
        let receiver = Arc::new(tokio::sync::Mutex::new(receiver));

        for _ in 0..workers {
            let receiver = Arc::clone(&receiver);
            let handler = handler.clone();

            tokio::spawn(async move {
                loop {
                    let maybe_req = {
                        let mut guard = receiver.lock().await;
                        guard.recv().await
                    };

                    match maybe_req {
                        Some((req, reply)) => {
                            let result = handler(req).await;
                            let _ = reply.send(result);
                        }
                        None => break,
                    }
                }
            });
        }

        Self { sender }
    }

    /// Send a request and wait for the response.
    pub async fn request(&self, req: Req) -> Option<Res> {
        let (reply_tx, reply_rx) = tokio::sync::oneshot::channel();
        self.sender.send((req, reply_tx)).await.ok()?;
        reply_rx.await.ok()
    }
}

//=============================================================================
// Fan-out / Fan-in Pattern
//=============================================================================

/// Fan-out work to multiple workers and fan-in results.
pub async fn fan_out_fan_in<I, O, F, Fut>(
    inputs: Vec<I>,
    workers: usize,
    handler: F,
) -> Vec<O>
where
    I: Send + 'static,
    O: Send + 'static,
    F: Fn(I) -> Fut + Send + Sync + Clone + 'static,
    Fut: Future<Output = O> + Send + 'static,
{
    let (input_tx, input_rx) = mpsc::channel::<I>(workers * 2);
    let (output_tx, mut output_rx) = mpsc::channel::<O>(workers * 2);
    let input_rx = Arc::new(tokio::sync::Mutex::new(input_rx));

    // Spawn workers
    let mut handles = Vec::new();
    for _ in 0..workers {
        let input_rx = Arc::clone(&input_rx);
        let output_tx = output_tx.clone();
        let handler = handler.clone();

        handles.push(tokio::spawn(async move {
            loop {
                let maybe_item = {
                    let mut guard = input_rx.lock().await;
                    guard.recv().await
                };

                match maybe_item {
                    Some(item) => {
                        let result = handler(item).await;
                        if output_tx.send(result).await.is_err() {
                            break;
                        }
                    }
                    None => break,
                }
            }
        }));
    }
    drop(output_tx); // Close sender so receiver knows when done

    // Send inputs
    let input_count = inputs.len();
    for input in inputs {
        if input_tx.send(input).await.is_err() {
            break;
        }
    }
    drop(input_tx);

    // Collect results
    let mut results = Vec::with_capacity(input_count);
    while let Some(result) = output_rx.recv().await {
        results.push(result);
    }

    // Wait for workers to finish
    for handle in handles {
        let _ = handle.await;
    }

    results
}

//=============================================================================
// Batch Processor
//=============================================================================

/// Process items in batches for efficiency.
pub struct BatchProcessor<T> {
    batch_size: usize,
    sender: mpsc::Sender<Vec<T>>,
    buffer: Vec<T>,
}

impl<T: Send + 'static> BatchProcessor<T> {
    pub fn new<F, Fut>(batch_size: usize, capacity: usize, processor: F) -> Self
    where
        F: Fn(Vec<T>) -> Fut + Send + 'static,
        Fut: Future<Output = ()> + Send + 'static,
    {
        let (sender, mut receiver) = mpsc::channel::<Vec<T>>(capacity);

        tokio::spawn(async move {
            while let Some(batch) = receiver.recv().await {
                processor(batch).await;
            }
        });

        Self {
            batch_size,
            sender,
            buffer: Vec::with_capacity(batch_size),
        }
    }

    pub async fn push(&mut self, item: T) -> Result<(), mpsc::error::SendError<Vec<T>>> {
        self.buffer.push(item);
        if self.buffer.len() >= self.batch_size {
            self.flush().await?;
        }
        Ok(())
    }

    pub async fn flush(&mut self) -> Result<(), mpsc::error::SendError<Vec<T>>> {
        if !self.buffer.is_empty() {
            let batch = std::mem::replace(&mut self.buffer, Vec::with_capacity(self.batch_size));
            self.sender.send(batch).await?;
        }
        Ok(())
    }
}
