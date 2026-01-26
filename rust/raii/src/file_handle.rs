//! File handling with RAII semantics

use memmap2::Mmap;
use std::fs::{File, OpenOptions};
use std::io::{self, Read, Write};
use std::path::{Path, PathBuf};

//=============================================================================
// FileError - Strongly typed errors
//=============================================================================

/// File operation errors.
#[derive(Debug, Clone, PartialEq, Eq)]
pub enum FileError {
    NotFound,
    PermissionDenied,
    AlreadyExists,
    InvalidPath,
    IoError(String),
    WouldBlock,
    OutOfMemory,
    Unknown,
}

impl std::fmt::Display for FileError {
    fn fmt(&self, f: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        match self {
            FileError::NotFound => write!(f, "File not found"),
            FileError::PermissionDenied => write!(f, "Permission denied"),
            FileError::AlreadyExists => write!(f, "File already exists"),
            FileError::InvalidPath => write!(f, "Invalid path"),
            FileError::IoError(msg) => write!(f, "I/O error: {}", msg),
            FileError::WouldBlock => write!(f, "Operation would block"),
            FileError::OutOfMemory => write!(f, "Out of memory"),
            FileError::Unknown => write!(f, "Unknown error"),
        }
    }
}

impl std::error::Error for FileError {}

impl From<io::Error> for FileError {
    fn from(err: io::Error) -> Self {
        match err.kind() {
            io::ErrorKind::NotFound => FileError::NotFound,
            io::ErrorKind::PermissionDenied => FileError::PermissionDenied,
            io::ErrorKind::AlreadyExists => FileError::AlreadyExists,
            io::ErrorKind::WouldBlock => FileError::WouldBlock,
            io::ErrorKind::OutOfMemory => FileError::OutOfMemory,
            _ => FileError::IoError(err.to_string()),
        }
    }
}

//=============================================================================
// FileHandle - RAII wrapper for files
//=============================================================================

/// RAII wrapper around std::fs::File.
/// Demonstrates that Rust's File already has RAII semantics via Drop.
pub struct FileHandle {
    file: Option<File>,
}

impl FileHandle {
    /// Create a new file handle from a File.
    pub fn new(file: File) -> Self {
        Self { file: Some(file) }
    }

    /// Open a file for reading.
    pub fn open_read(path: impl AsRef<Path>) -> Result<Self, FileError> {
        let file = File::open(path)?;
        Ok(Self::new(file))
    }

    /// Open a file for writing.
    pub fn open_write(path: impl AsRef<Path>) -> Result<Self, FileError> {
        let file = OpenOptions::new().write(true).open(path)?;
        Ok(Self::new(file))
    }

    /// Create a new file.
    pub fn create(path: impl AsRef<Path>) -> Result<Self, FileError> {
        let file = File::create(path)?;
        Ok(Self::new(file))
    }

    /// Get a reference to the underlying file.
    pub fn get(&self) -> Option<&File> {
        self.file.as_ref()
    }

    /// Get a mutable reference to the underlying file.
    pub fn get_mut(&mut self) -> Option<&mut File> {
        self.file.as_mut()
    }

    /// Take ownership of the underlying file.
    pub fn take(&mut self) -> Option<File> {
        self.file.take()
    }

    /// Check if the handle is valid.
    pub fn is_valid(&self) -> bool {
        self.file.is_some()
    }

    /// Read into a buffer.
    pub fn read(&mut self, buf: &mut [u8]) -> Result<usize, FileError> {
        match self.file.as_mut() {
            Some(f) => Ok(f.read(buf)?),
            None => Err(FileError::IoError("Handle not valid".into())),
        }
    }

    /// Write from a buffer.
    pub fn write(&mut self, data: &[u8]) -> Result<usize, FileError> {
        match self.file.as_mut() {
            Some(f) => Ok(f.write(data)?),
            None => Err(FileError::IoError("Handle not valid".into())),
        }
    }

    /// Get the file size.
    pub fn size(&self) -> Result<u64, FileError> {
        match self.file.as_ref() {
            Some(f) => Ok(f.metadata()?.len()),
            None => Err(FileError::IoError("Handle not valid".into())),
        }
    }
}

impl Default for FileHandle {
    fn default() -> Self {
        Self { file: None }
    }
}

// Note: File already implements Drop, so FileHandle automatically
// cleans up via its Option<File> field.

//=============================================================================
// MappedFile - Memory-mapped file with RAII
//=============================================================================

/// A memory-mapped file with RAII semantics.
/// The mapping is automatically unmapped when dropped.
pub struct MappedFile {
    mmap: Option<Mmap>,
    _file: FileHandle,
}

impl MappedFile {
    /// Open and map a file.
    pub fn open(path: impl AsRef<Path>) -> Result<Self, FileError> {
        let file = File::open(path)?;

        let mmap = if file.metadata()?.len() > 0 {
            // SAFETY: We're creating a read-only mapping of an existing file
            Some(unsafe { Mmap::map(&file)? })
        } else {
            None
        };

        Ok(Self {
            mmap,
            _file: FileHandle::new(file),
        })
    }

    /// Get the mapped data as a byte slice.
    pub fn data(&self) -> &[u8] {
        self.mmap.as_ref().map_or(&[], |m| &m[..])
    }

    /// Get the size of the mapped region.
    pub fn len(&self) -> usize {
        self.mmap.as_ref().map_or(0, |m| m.len())
    }

    /// Check if empty.
    pub fn is_empty(&self) -> bool {
        self.len() == 0
    }

    /// Get data as a string slice (if valid UTF-8).
    pub fn as_str(&self) -> Result<&str, std::str::Utf8Error> {
        std::str::from_utf8(self.data())
    }
}

// Mmap implements Drop, so cleanup is automatic

//=============================================================================
// TempFile - Self-deleting temporary file
//=============================================================================

/// A temporary file that is automatically deleted when dropped.
pub struct TempFile {
    handle: FileHandle,
    path: PathBuf,
    delete_on_drop: bool,
}

impl TempFile {
    /// Create a new temporary file with the given prefix.
    pub fn create(prefix: &str) -> Result<Self, FileError> {
        let temp_dir = std::env::temp_dir();

        // Generate random suffix
        let suffix: String = (0..16)
            .map(|_| format!("{:x}", rand::random::<u8>() % 16))
            .collect();

        let path = temp_dir.join(format!("{}_{}.tmp", prefix, suffix));
        let file = File::create(&path)?;

        Ok(Self {
            handle: FileHandle::new(file),
            path,
            delete_on_drop: true,
        })
    }

    /// Get a mutable reference to the file handle.
    pub fn handle(&mut self) -> &mut FileHandle {
        &mut self.handle
    }

    /// Get the path to the temporary file.
    pub fn path(&self) -> &Path {
        &self.path
    }

    /// Prevent the file from being deleted on drop.
    pub fn persist(mut self) -> PathBuf {
        self.delete_on_drop = false;
        std::mem::replace(&mut self.path, PathBuf::new())
    }
}

impl Drop for TempFile {
    fn drop(&mut self) {
        // Close the file first
        self.handle.take();

        // Then delete if needed
        if self.delete_on_drop && !self.path.as_os_str().is_empty() {
            let _ = std::fs::remove_file(&self.path);
        }
    }
}

//=============================================================================
// FileGuard - Ensure file cleanup even on panic
//=============================================================================

/// A guard that ensures file cleanup happens even if a panic occurs.
pub struct FileGuard<F: FnOnce()> {
    cleanup: Option<F>,
}

impl<F: FnOnce()> FileGuard<F> {
    /// Create a new file guard with the given cleanup function.
    pub fn new(cleanup: F) -> Self {
        Self {
            cleanup: Some(cleanup),
        }
    }

    /// Dismiss the guard, preventing cleanup from running.
    pub fn dismiss(mut self) {
        self.cleanup = None;
        std::mem::forget(self);
    }
}

impl<F: FnOnce()> Drop for FileGuard<F> {
    fn drop(&mut self) {
        if let Some(cleanup) = self.cleanup.take() {
            cleanup();
        }
    }
}

// Helper to use TempFile in tests without rand
mod rand {
    use std::time::{SystemTime, UNIX_EPOCH};

    static mut COUNTER: u32 = 0;

    pub fn random<T: From<u8>>() -> T {
        let time = SystemTime::now()
            .duration_since(UNIX_EPOCH)
            .unwrap()
            .as_nanos() as u64;
        unsafe {
            COUNTER = COUNTER.wrapping_add(1);
            T::from(((time ^ (COUNTER as u64)) % 256) as u8)
        }
    }
}
