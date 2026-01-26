#pragma once

#include <cstdio>
#include <string>
#include <string_view>
#include <optional>
#include <span>
#include <system_error>
#include <expected>
#include <filesystem>

#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/stat.h>
#endif

namespace raii {

//=============================================================================
// FileError - Strongly-typed file operation errors
//=============================================================================
enum class FileError {
    NotFound,
    PermissionDenied,
    AlreadyExists,
    InvalidPath,
    IoError,
    WouldBlock,
    OutOfMemory,
    Unknown
};

[[nodiscard]] inline std::string to_string(FileError err) {
    switch (err) {
        case FileError::NotFound: return "File not found";
        case FileError::PermissionDenied: return "Permission denied";
        case FileError::AlreadyExists: return "File already exists";
        case FileError::InvalidPath: return "Invalid path";
        case FileError::IoError: return "I/O error";
        case FileError::WouldBlock: return "Operation would block";
        case FileError::OutOfMemory: return "Out of memory";
        case FileError::Unknown: return "Unknown error";
    }
    return "Unknown error";
}

//=============================================================================
// FileHandle - RAII wrapper for file descriptors/handles
//=============================================================================
class FileHandle {
public:
#ifdef _WIN32
    using NativeHandle = HANDLE;
    static constexpr NativeHandle InvalidHandle = INVALID_HANDLE_VALUE;
#else
    using NativeHandle = int;
    static constexpr NativeHandle InvalidHandle = -1;
#endif

    FileHandle() noexcept : handle_(InvalidHandle) {}

    explicit FileHandle(NativeHandle handle) noexcept : handle_(handle) {}

    FileHandle(FileHandle&& other) noexcept : handle_(other.handle_) {
        other.handle_ = InvalidHandle;
    }

    FileHandle& operator=(FileHandle&& other) noexcept {
        if (this != &other) {
            close();
            handle_ = other.handle_;
            other.handle_ = InvalidHandle;
        }
        return *this;
    }

    FileHandle(const FileHandle&) = delete;
    FileHandle& operator=(const FileHandle&) = delete;

    ~FileHandle() { close(); }

    void close() noexcept {
        if (handle_ != InvalidHandle) {
#ifdef _WIN32
            CloseHandle(handle_);
#else
            ::close(handle_);
#endif
            handle_ = InvalidHandle;
        }
    }

    [[nodiscard]] NativeHandle get() const noexcept { return handle_; }
    [[nodiscard]] NativeHandle release() noexcept {
        auto h = handle_;
        handle_ = InvalidHandle;
        return h;
    }

    [[nodiscard]] explicit operator bool() const noexcept {
        return handle_ != InvalidHandle;
    }

    [[nodiscard]] bool is_valid() const noexcept {
        return handle_ != InvalidHandle;
    }

    // Static factory methods
    [[nodiscard]] static std::expected<FileHandle, FileError> open_read(const std::filesystem::path& path);
    [[nodiscard]] static std::expected<FileHandle, FileError> open_write(const std::filesystem::path& path);
    [[nodiscard]] static std::expected<FileHandle, FileError> create(const std::filesystem::path& path);

    // I/O operations
    [[nodiscard]] std::expected<size_t, FileError> read(std::span<std::byte> buffer);
    [[nodiscard]] std::expected<size_t, FileError> write(std::span<const std::byte> data);
    [[nodiscard]] std::expected<size_t, FileError> size() const;

private:
    NativeHandle handle_;
};

//=============================================================================
// MappedFile - Memory-mapped file with RAII
//=============================================================================
class MappedFile {
public:
    MappedFile() noexcept = default;

    MappedFile(MappedFile&& other) noexcept
        : data_(other.data_)
        , size_(other.size_)
#ifdef _WIN32
        , mapping_(other.mapping_)
#endif
        , handle_(std::move(other.handle_))
    {
        other.data_ = nullptr;
        other.size_ = 0;
#ifdef _WIN32
        other.mapping_ = nullptr;
#endif
    }

    MappedFile& operator=(MappedFile&& other) noexcept;

    MappedFile(const MappedFile&) = delete;
    MappedFile& operator=(const MappedFile&) = delete;

    ~MappedFile();

    [[nodiscard]] static std::expected<MappedFile, FileError> open(const std::filesystem::path& path);

    [[nodiscard]] const std::byte* data() const noexcept { return data_; }
    [[nodiscard]] size_t size() const noexcept { return size_; }
    [[nodiscard]] std::span<const std::byte> span() const noexcept {
        return {data_, size_};
    }
    [[nodiscard]] std::string_view as_string_view() const noexcept {
        return {reinterpret_cast<const char*>(data_), size_};
    }

    [[nodiscard]] explicit operator bool() const noexcept {
        return data_ != nullptr;
    }

private:
    const std::byte* data_ = nullptr;
    size_t size_ = 0;
#ifdef _WIN32
    HANDLE mapping_ = nullptr;
#endif
    FileHandle handle_;
};

//=============================================================================
// TempFile - Self-deleting temporary file
//=============================================================================
class TempFile {
public:
    TempFile() = default;

    TempFile(TempFile&& other) noexcept
        : handle_(std::move(other.handle_))
        , path_(std::move(other.path_))
        , delete_on_close_(other.delete_on_close_)
    {
        other.delete_on_close_ = false;
    }

    TempFile& operator=(TempFile&& other) noexcept {
        if (this != &other) {
            cleanup();
            handle_ = std::move(other.handle_);
            path_ = std::move(other.path_);
            delete_on_close_ = other.delete_on_close_;
            other.delete_on_close_ = false;
        }
        return *this;
    }

    TempFile(const TempFile&) = delete;
    TempFile& operator=(const TempFile&) = delete;

    ~TempFile() { cleanup(); }

    [[nodiscard]] static std::expected<TempFile, FileError> create(std::string_view prefix = "tmp");

    [[nodiscard]] FileHandle& handle() noexcept { return handle_; }
    [[nodiscard]] const std::filesystem::path& path() const noexcept { return path_; }

    // Keep the file after TempFile is destroyed
    void persist() noexcept { delete_on_close_ = false; }

private:
    void cleanup();

    FileHandle handle_;
    std::filesystem::path path_;
    bool delete_on_close_ = true;
};

} // namespace raii
