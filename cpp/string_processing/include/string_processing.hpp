#pragma once

#include <string>
#include <string_view>
#include <vector>
#include <optional>
#include <span>
#include <charconv>
#include <algorithm>
#include <unordered_map>
#include <unordered_set>
#include <functional>
#include <array>
#include <cstring>

namespace strproc {

//=============================================================================
// Zero-Copy String Views
//=============================================================================

/// Split a string_view into parts without allocation
class StringSplitter {
public:
    class Iterator {
    public:
        using iterator_category = std::forward_iterator_tag;
        using value_type = std::string_view;
        using difference_type = std::ptrdiff_t;
        using pointer = const std::string_view*;
        using reference = const std::string_view&;

        Iterator(std::string_view str, char delimiter, size_t pos)
            : str_(str), delimiter_(delimiter), pos_(pos) {
            if (pos_ < str_.size()) {
                find_next();
            }
        }

        std::string_view operator*() const { return current_; }
        const std::string_view* operator->() const { return &current_; }

        Iterator& operator++() {
            pos_ = end_pos_;
            if (pos_ < str_.size()) {
                ++pos_; // Skip delimiter
                find_next();
            }
            return *this;
        }

        Iterator operator++(int) {
            Iterator tmp = *this;
            ++(*this);
            return tmp;
        }

        bool operator==(const Iterator& other) const {
            return pos_ == other.pos_ && &str_ == &other.str_;
        }

        bool operator!=(const Iterator& other) const {
            return !(*this == other);
        }

    private:
        void find_next() {
            end_pos_ = str_.find(delimiter_, pos_);
            if (end_pos_ == std::string_view::npos) {
                end_pos_ = str_.size();
            }
            current_ = str_.substr(pos_, end_pos_ - pos_);
        }

        std::string_view str_;
        char delimiter_;
        size_t pos_;
        size_t end_pos_ = 0;
        std::string_view current_;
    };

    StringSplitter(std::string_view str, char delimiter)
        : str_(str), delimiter_(delimiter) {}

    Iterator begin() const { return Iterator(str_, delimiter_, 0); }
    Iterator end() const { return Iterator(str_, delimiter_, str_.size()); }

    // Collect into vector (allocates)
    std::vector<std::string_view> collect() const {
        std::vector<std::string_view> result;
        for (auto part : *this) {
            result.push_back(part);
        }
        return result;
    }

    // Count parts without allocation
    size_t count() const {
        size_t n = 0;
        for ([[maybe_unused]] auto _ : *this) {
            ++n;
        }
        return n;
    }

private:
    std::string_view str_;
    char delimiter_;
};

/// Zero-copy split
inline StringSplitter split(std::string_view str, char delimiter) {
    return StringSplitter(str, delimiter);
}

//=============================================================================
// Small String Optimization (SSO) Aware String
//=============================================================================

/// A string class that exposes SSO state for benchmarking
class SSOString {
public:
    static constexpr size_t SSO_CAPACITY = sizeof(std::string) - 1;

    SSOString() = default;

    explicit SSOString(std::string_view sv) : data_(sv) {}

    SSOString(const char* s) : data_(s) {}

    // Check if using SSO
    [[nodiscard]] bool is_sso() const {
        return data_.capacity() <= SSO_CAPACITY;
    }

    [[nodiscard]] std::string_view view() const {
        return data_;
    }

    [[nodiscard]] const std::string& str() const { return data_; }
    [[nodiscard]] std::string& str() { return data_; }

    [[nodiscard]] size_t size() const { return data_.size(); }
    [[nodiscard]] size_t capacity() const { return data_.capacity(); }

    void append(std::string_view sv) {
        data_.append(sv);
    }

    void clear() {
        data_.clear();
    }

private:
    std::string data_;
};

//=============================================================================
// Zero-Copy CSV Parser
//=============================================================================

class CSVParser {
public:
    struct Row {
        std::vector<std::string_view> fields;
    };

    explicit CSVParser(std::string_view data, char delimiter = ',')
        : data_(data), delimiter_(delimiter) {}

    class Iterator {
    public:
        Iterator(std::string_view data, char delimiter, size_t pos)
            : data_(data), delimiter_(delimiter), pos_(pos) {
            if (pos_ < data_.size()) {
                parse_row();
            }
        }

        const Row& operator*() const { return current_row_; }
        const Row* operator->() const { return &current_row_; }

        Iterator& operator++() {
            if (pos_ < data_.size()) {
                // Skip to next line
                auto newline = data_.find('\n', pos_);
                if (newline != std::string_view::npos) {
                    pos_ = newline + 1;
                    if (pos_ < data_.size()) {
                        parse_row();
                    } else {
                        current_row_.fields.clear();
                    }
                } else {
                    pos_ = data_.size();
                    current_row_.fields.clear();
                }
            }
            return *this;
        }

        bool operator==(const Iterator& other) const {
            return pos_ == other.pos_;
        }

        bool operator!=(const Iterator& other) const {
            return !(*this == other);
        }

    private:
        void parse_row() {
            current_row_.fields.clear();

            size_t line_end = data_.find('\n', pos_);
            if (line_end == std::string_view::npos) {
                line_end = data_.size();
            }

            std::string_view line = data_.substr(pos_, line_end - pos_);

            // Remove trailing \r if present
            if (!line.empty() && line.back() == '\r') {
                line.remove_suffix(1);
            }

            // Parse fields
            size_t field_start = 0;
            while (field_start <= line.size()) {
                size_t field_end = line.find(delimiter_, field_start);
                if (field_end == std::string_view::npos) {
                    field_end = line.size();
                }

                current_row_.fields.push_back(
                    line.substr(field_start, field_end - field_start));

                field_start = field_end + 1;
            }
        }

        std::string_view data_;
        char delimiter_;
        size_t pos_;
        Row current_row_;
    };

    Iterator begin() const { return Iterator(data_, delimiter_, 0); }
    Iterator end() const { return Iterator(data_, delimiter_, data_.size()); }

private:
    std::string_view data_;
    char delimiter_;
};

//=============================================================================
// Zero-Copy JSON Path Accessor
//=============================================================================

class JSONPathAccessor {
public:
    explicit JSONPathAccessor(std::string_view json) : json_(json) {}

    // Get a string value at a simple path like "user.name"
    // This is a simplified implementation - real JSON parsing is more complex
    [[nodiscard]] std::optional<std::string_view> get_string(std::string_view path) const {
        std::string_view current = json_;

        for (auto key : split(path, '.')) {
            // Find the key
            std::string search_key = "\"";
            search_key += key;
            search_key += "\"";

            auto key_pos = current.find(search_key);
            if (key_pos == std::string_view::npos) {
                return std::nullopt;
            }

            // Find the colon after the key
            auto colon_pos = current.find(':', key_pos);
            if (colon_pos == std::string_view::npos) {
                return std::nullopt;
            }

            // Skip whitespace
            size_t value_start = colon_pos + 1;
            while (value_start < current.size() &&
                   std::isspace(static_cast<unsigned char>(current[value_start]))) {
                ++value_start;
            }

            current = current.substr(value_start);
        }

        // Extract string value
        if (!current.empty() && current[0] == '"') {
            current.remove_prefix(1);
            auto end_quote = current.find('"');
            if (end_quote != std::string_view::npos) {
                return current.substr(0, end_quote);
            }
        }

        return std::nullopt;
    }

    // Get a numeric value
    [[nodiscard]] std::optional<double> get_number(std::string_view path) const {
        std::string_view current = json_;

        for (auto key : split(path, '.')) {
            std::string search_key = "\"";
            search_key += key;
            search_key += "\"";

            auto key_pos = current.find(search_key);
            if (key_pos == std::string_view::npos) {
                return std::nullopt;
            }

            auto colon_pos = current.find(':', key_pos);
            if (colon_pos == std::string_view::npos) {
                return std::nullopt;
            }

            size_t value_start = colon_pos + 1;
            while (value_start < current.size() &&
                   std::isspace(static_cast<unsigned char>(current[value_start]))) {
                ++value_start;
            }

            current = current.substr(value_start);
        }

        // Parse number
        double value;
        auto [ptr, ec] = std::from_chars(current.data(), current.data() + current.size(), value);
        if (ec == std::errc()) {
            return value;
        }

        return std::nullopt;
    }

private:
    std::string_view json_;
};

//=============================================================================
// String Interning Pool
//=============================================================================

class StringInterner {
public:
    // Intern a string, returning a view to the interned copy
    [[nodiscard]] std::string_view intern(std::string_view str) {
        auto it = pool_.find(str);
        if (it != pool_.end()) {
            return *it;
        }

        // Allocate and store
        auto& stored = storage_.emplace_back(str);
        pool_.insert(std::string_view(stored));
        return stored;
    }

    [[nodiscard]] size_t size() const { return pool_.size(); }

    [[nodiscard]] bool contains(std::string_view str) const {
        return pool_.find(str) != pool_.end();
    }

private:
    struct StringViewHash {
        using is_transparent = void;
        size_t operator()(std::string_view sv) const {
            return std::hash<std::string_view>{}(sv);
        }
    };

    struct StringViewEqual {
        using is_transparent = void;
        bool operator()(std::string_view a, std::string_view b) const {
            return a == b;
        }
    };

    std::vector<std::string> storage_;
    std::unordered_set<std::string_view, StringViewHash, StringViewEqual> pool_;
};

//=============================================================================
// Buffer for Zero-Copy Writes
//=============================================================================

class ZeroCopyBuffer {
public:
    explicit ZeroCopyBuffer(size_t initial_capacity = 4096)
        : buffer_(initial_capacity) {}

    // Reserve space and return a span to write into
    [[nodiscard]] std::span<char> reserve(size_t len) {
        if (pos_ + len > buffer_.size()) {
            buffer_.resize(std::max(buffer_.size() * 2, pos_ + len));
        }
        auto span = std::span<char>(buffer_.data() + pos_, len);
        pos_ += len;
        return span;
    }

    // Append data
    void append(std::string_view data) {
        auto span = reserve(data.size());
        std::memcpy(span.data(), data.data(), data.size());
    }

    // Get current content as string_view
    [[nodiscard]] std::string_view view() const {
        return std::string_view(buffer_.data(), pos_);
    }

    // Clear buffer
    void clear() {
        pos_ = 0;
    }

    [[nodiscard]] size_t size() const { return pos_; }
    [[nodiscard]] size_t capacity() const { return buffer_.size(); }

private:
    std::vector<char> buffer_;
    size_t pos_ = 0;
};

//=============================================================================
// Parsing Utilities
//=============================================================================

// Parse integer without allocation
template<typename T>
[[nodiscard]] std::optional<T> parse_int(std::string_view str) {
    T value;
    auto [ptr, ec] = std::from_chars(str.data(), str.data() + str.size(), value);
    if (ec == std::errc() && ptr == str.data() + str.size()) {
        return value;
    }
    return std::nullopt;
}

// Trim whitespace without allocation
[[nodiscard]] inline std::string_view trim(std::string_view str) {
    while (!str.empty() && std::isspace(static_cast<unsigned char>(str.front()))) {
        str.remove_prefix(1);
    }
    while (!str.empty() && std::isspace(static_cast<unsigned char>(str.back()))) {
        str.remove_suffix(1);
    }
    return str;
}

// Check prefix without allocation
[[nodiscard]] inline bool starts_with(std::string_view str, std::string_view prefix) {
    return str.size() >= prefix.size() &&
           str.substr(0, prefix.size()) == prefix;
}

// Check suffix without allocation
[[nodiscard]] inline bool ends_with(std::string_view str, std::string_view suffix) {
    return str.size() >= suffix.size() &&
           str.substr(str.size() - suffix.size()) == suffix;
}

// Find all occurrences without allocation
inline std::vector<size_t> find_all(std::string_view haystack, std::string_view needle) {
    std::vector<size_t> positions;
    size_t pos = 0;
    while ((pos = haystack.find(needle, pos)) != std::string_view::npos) {
        positions.push_back(pos);
        pos += needle.size();
    }
    return positions;
}

//=============================================================================
// Cache-Efficient String Comparison
//=============================================================================

// Compare strings with early termination for common prefixes
[[nodiscard]] inline int fast_compare(std::string_view a, std::string_view b) {
    size_t min_len = std::min(a.size(), b.size());

    // Compare in chunks for better cache usage
    constexpr size_t CHUNK_SIZE = sizeof(size_t);

    const char* pa = a.data();
    const char* pb = b.data();

    // Compare chunks
    while (min_len >= CHUNK_SIZE) {
        size_t chunk_a, chunk_b;
        std::memcpy(&chunk_a, pa, CHUNK_SIZE);
        std::memcpy(&chunk_b, pb, CHUNK_SIZE);

        if (chunk_a != chunk_b) {
            // Mismatch in this chunk, compare byte by byte
            for (size_t i = 0; i < CHUNK_SIZE; ++i) {
                if (pa[i] != pb[i]) {
                    return static_cast<unsigned char>(pa[i]) -
                           static_cast<unsigned char>(pb[i]);
                }
            }
        }

        pa += CHUNK_SIZE;
        pb += CHUNK_SIZE;
        min_len -= CHUNK_SIZE;
    }

    // Compare remaining bytes
    while (min_len > 0) {
        if (*pa != *pb) {
            return static_cast<unsigned char>(*pa) -
                   static_cast<unsigned char>(*pb);
        }
        ++pa;
        ++pb;
        --min_len;
    }

    // Strings are equal up to min_len, longer one is greater
    return static_cast<int>(a.size()) - static_cast<int>(b.size());
}

} // namespace strproc
