#include "file_handle.hpp"
#include <random>
#include <sstream>
#include <iomanip>

namespace raii {

//=============================================================================
// FileHandle implementation
//=============================================================================

std::expected<FileHandle, FileError> FileHandle::open_read(const std::filesystem::path& path) {
#ifdef _WIN32
    HANDLE h = CreateFileW(
        path.c_str(),
        GENERIC_READ,
        FILE_SHARE_READ,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr
    );
    if (h == INVALID_HANDLE_VALUE) {
        DWORD err = GetLastError();
        if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) {
            return std::unexpected(FileError::NotFound);
        }
        if (err == ERROR_ACCESS_DENIED) {
            return std::unexpected(FileError::PermissionDenied);
        }
        return std::unexpected(FileError::IoError);
    }
    return FileHandle(h);
#else
    int fd = ::open(path.c_str(), O_RDONLY);
    if (fd < 0) {
        if (errno == ENOENT) return std::unexpected(FileError::NotFound);
        if (errno == EACCES) return std::unexpected(FileError::PermissionDenied);
        return std::unexpected(FileError::IoError);
    }
    return FileHandle(fd);
#endif
}

std::expected<FileHandle, FileError> FileHandle::open_write(const std::filesystem::path& path) {
#ifdef _WIN32
    HANDLE h = CreateFileW(
        path.c_str(),
        GENERIC_WRITE,
        0,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr
    );
    if (h == INVALID_HANDLE_VALUE) {
        DWORD err = GetLastError();
        if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) {
            return std::unexpected(FileError::NotFound);
        }
        if (err == ERROR_ACCESS_DENIED) {
            return std::unexpected(FileError::PermissionDenied);
        }
        return std::unexpected(FileError::IoError);
    }
    return FileHandle(h);
#else
    int fd = ::open(path.c_str(), O_WRONLY);
    if (fd < 0) {
        if (errno == ENOENT) return std::unexpected(FileError::NotFound);
        if (errno == EACCES) return std::unexpected(FileError::PermissionDenied);
        return std::unexpected(FileError::IoError);
    }
    return FileHandle(fd);
#endif
}

std::expected<FileHandle, FileError> FileHandle::create(const std::filesystem::path& path) {
#ifdef _WIN32
    HANDLE h = CreateFileW(
        path.c_str(),
        GENERIC_READ | GENERIC_WRITE,
        0,
        nullptr,
        CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr
    );
    if (h == INVALID_HANDLE_VALUE) {
        DWORD err = GetLastError();
        if (err == ERROR_ACCESS_DENIED) {
            return std::unexpected(FileError::PermissionDenied);
        }
        return std::unexpected(FileError::IoError);
    }
    return FileHandle(h);
#else
    int fd = ::open(path.c_str(), O_RDWR | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) {
        if (errno == EACCES) return std::unexpected(FileError::PermissionDenied);
        return std::unexpected(FileError::IoError);
    }
    return FileHandle(fd);
#endif
}

std::expected<size_t, FileError> FileHandle::read(std::span<std::byte> buffer) {
    if (!is_valid()) return std::unexpected(FileError::IoError);

#ifdef _WIN32
    DWORD bytes_read = 0;
    if (!ReadFile(handle_, buffer.data(), static_cast<DWORD>(buffer.size()), &bytes_read, nullptr)) {
        return std::unexpected(FileError::IoError);
    }
    return static_cast<size_t>(bytes_read);
#else
    ssize_t result = ::read(handle_, buffer.data(), buffer.size());
    if (result < 0) {
        return std::unexpected(FileError::IoError);
    }
    return static_cast<size_t>(result);
#endif
}

std::expected<size_t, FileError> FileHandle::write(std::span<const std::byte> data) {
    if (!is_valid()) return std::unexpected(FileError::IoError);

#ifdef _WIN32
    DWORD bytes_written = 0;
    if (!WriteFile(handle_, data.data(), static_cast<DWORD>(data.size()), &bytes_written, nullptr)) {
        return std::unexpected(FileError::IoError);
    }
    return static_cast<size_t>(bytes_written);
#else
    ssize_t result = ::write(handle_, data.data(), data.size());
    if (result < 0) {
        return std::unexpected(FileError::IoError);
    }
    return static_cast<size_t>(result);
#endif
}

std::expected<size_t, FileError> FileHandle::size() const {
    if (!is_valid()) return std::unexpected(FileError::IoError);

#ifdef _WIN32
    LARGE_INTEGER size;
    if (!GetFileSizeEx(handle_, &size)) {
        return std::unexpected(FileError::IoError);
    }
    return static_cast<size_t>(size.QuadPart);
#else
    struct stat st;
    if (fstat(handle_, &st) < 0) {
        return std::unexpected(FileError::IoError);
    }
    return static_cast<size_t>(st.st_size);
#endif
}

//=============================================================================
// MappedFile implementation
//=============================================================================

MappedFile& MappedFile::operator=(MappedFile&& other) noexcept {
    if (this != &other) {
        // Clean up current mapping
        this->~MappedFile();

        data_ = other.data_;
        size_ = other.size_;
#ifdef _WIN32
        mapping_ = other.mapping_;
        other.mapping_ = nullptr;
#endif
        handle_ = std::move(other.handle_);

        other.data_ = nullptr;
        other.size_ = 0;
    }
    return *this;
}

MappedFile::~MappedFile() {
    if (data_) {
#ifdef _WIN32
        UnmapViewOfFile(data_);
        if (mapping_) {
            CloseHandle(mapping_);
        }
#else
        munmap(const_cast<std::byte*>(data_), size_);
#endif
    }
}

std::expected<MappedFile, FileError> MappedFile::open(const std::filesystem::path& path) {
    auto handle_result = FileHandle::open_read(path);
    if (!handle_result) {
        return std::unexpected(handle_result.error());
    }

    auto size_result = handle_result->size();
    if (!size_result) {
        return std::unexpected(size_result.error());
    }

    if (*size_result == 0) {
        // Empty file - return empty mapping
        MappedFile mf;
        mf.handle_ = std::move(*handle_result);
        return mf;
    }

    MappedFile mf;
    mf.size_ = *size_result;

#ifdef _WIN32
    mf.mapping_ = CreateFileMappingW(
        handle_result->get(),
        nullptr,
        PAGE_READONLY,
        0, 0,
        nullptr
    );
    if (!mf.mapping_) {
        return std::unexpected(FileError::IoError);
    }

    mf.data_ = static_cast<const std::byte*>(
        MapViewOfFile(mf.mapping_, FILE_MAP_READ, 0, 0, 0)
    );
    if (!mf.data_) {
        CloseHandle(mf.mapping_);
        return std::unexpected(FileError::IoError);
    }
#else
    void* ptr = mmap(nullptr, mf.size_, PROT_READ, MAP_PRIVATE,
                     handle_result->get(), 0);
    if (ptr == MAP_FAILED) {
        return std::unexpected(FileError::IoError);
    }
    mf.data_ = static_cast<const std::byte*>(ptr);
#endif

    mf.handle_ = std::move(*handle_result);
    return mf;
}

//=============================================================================
// TempFile implementation
//=============================================================================

std::expected<TempFile, FileError> TempFile::create(std::string_view prefix) {
    std::filesystem::path temp_dir = std::filesystem::temp_directory_path();

    // Generate random suffix
    std::random_device rd;
    std::mt19937 gen(rd());
    std::uniform_int_distribution<> dis(0, 15);

    std::stringstream ss;
    ss << prefix << "_";
    for (int i = 0; i < 16; ++i) {
        ss << std::hex << dis(gen);
    }
    ss << ".tmp";

    std::filesystem::path temp_path = temp_dir / ss.str();

    auto handle_result = FileHandle::create(temp_path);
    if (!handle_result) {
        return std::unexpected(handle_result.error());
    }

    TempFile tf;
    tf.handle_ = std::move(*handle_result);
    tf.path_ = std::move(temp_path);
    tf.delete_on_close_ = true;

    return tf;
}

void TempFile::cleanup() {
    handle_.close();
    if (delete_on_close_ && !path_.empty()) {
        std::error_code ec;
        std::filesystem::remove(path_, ec);
        // Ignore errors on cleanup
    }
}

} // namespace raii
