//! Zero-Copy String Processing in Rust
//!
//! Demonstrates idiomatic Rust string handling using &str slices,
//! Cow (Copy-on-Write), and zero-copy parsing techniques.

use std::borrow::Cow;
use std::collections::HashSet;
use std::ops::Deref;

//=============================================================================
// Zero-Copy Split Iterator
//=============================================================================

/// An iterator that splits a string by a delimiter without allocation.
pub struct Split<'a> {
    remainder: Option<&'a str>,
    delimiter: char,
}

impl<'a> Split<'a> {
    /// Create a new split iterator.
    pub fn new(s: &'a str, delimiter: char) -> Self {
        Self {
            remainder: Some(s),
            delimiter,
        }
    }
}

impl<'a> Iterator for Split<'a> {
    type Item = &'a str;

    fn next(&mut self) -> Option<Self::Item> {
        let remainder = self.remainder?;

        match remainder.find(self.delimiter) {
            Some(pos) => {
                let part = &remainder[..pos];
                self.remainder = Some(&remainder[pos + self.delimiter.len_utf8()..]);
                Some(part)
            }
            None => {
                self.remainder = None;
                Some(remainder)
            }
        }
    }
}

/// Zero-copy split function.
pub fn split(s: &str, delimiter: char) -> Split<'_> {
    Split::new(s, delimiter)
}

//=============================================================================
// Cow-Based String Builder
//=============================================================================

/// A string that uses Cow to avoid allocation when possible.
#[derive(Debug, Clone)]
pub struct CowString<'a> {
    inner: Cow<'a, str>,
}

impl<'a> CowString<'a> {
    /// Create from a borrowed string (no allocation).
    pub fn borrowed(s: &'a str) -> Self {
        Self {
            inner: Cow::Borrowed(s),
        }
    }

    /// Create from an owned string.
    pub fn owned(s: String) -> Self {
        Self {
            inner: Cow::Owned(s),
        }
    }

    /// Check if this is borrowed (no allocation).
    pub fn is_borrowed(&self) -> bool {
        matches!(self.inner, Cow::Borrowed(_))
    }

    /// Append data, cloning if necessary.
    pub fn push_str(&mut self, s: &str) {
        self.inner.to_mut().push_str(s);
    }

    /// Convert to owned string.
    pub fn into_owned(self) -> String {
        self.inner.into_owned()
    }

    /// Get as string slice.
    pub fn as_str(&self) -> &str {
        &self.inner
    }
}

impl<'a> Deref for CowString<'a> {
    type Target = str;

    fn deref(&self) -> &Self::Target {
        &self.inner
    }
}

impl<'a> From<&'a str> for CowString<'a> {
    fn from(s: &'a str) -> Self {
        Self::borrowed(s)
    }
}

impl From<String> for CowString<'_> {
    fn from(s: String) -> Self {
        Self::owned(s)
    }
}

//=============================================================================
// Zero-Copy CSV Parser
//=============================================================================

/// A row in a CSV file, containing borrowed field slices.
#[derive(Debug, Clone)]
pub struct CsvRow<'a> {
    pub fields: Vec<&'a str>,
}

/// A zero-copy CSV parser.
pub struct CsvParser<'a> {
    data: &'a str,
    delimiter: char,
    position: usize,
}

impl<'a> CsvParser<'a> {
    /// Create a new CSV parser.
    pub fn new(data: &'a str, delimiter: char) -> Self {
        Self {
            data,
            delimiter,
            position: 0,
        }
    }

    /// Parse the next row.
    fn parse_row(&mut self) -> Option<CsvRow<'a>> {
        if self.position >= self.data.len() {
            return None;
        }

        let remaining = &self.data[self.position..];
        let line_end = remaining.find('\n').unwrap_or(remaining.len());
        let mut line = &remaining[..line_end];

        // Remove trailing \r
        if line.ends_with('\r') {
            line = &line[..line.len() - 1];
        }

        // Parse fields
        let fields: Vec<&'a str> = split(line, self.delimiter).collect();

        self.position += line_end + 1;

        Some(CsvRow { fields })
    }
}

impl<'a> Iterator for CsvParser<'a> {
    type Item = CsvRow<'a>;

    fn next(&mut self) -> Option<Self::Item> {
        self.parse_row()
    }
}

/// Create a CSV parser.
pub fn parse_csv(data: &str, delimiter: char) -> CsvParser<'_> {
    CsvParser::new(data, delimiter)
}

//=============================================================================
// String Interner
//=============================================================================

/// A string interner that stores unique strings and returns references.
#[derive(Default)]
pub struct StringInterner {
    storage: Vec<String>,
    lookup: HashSet<usize>, // Indices into storage
}

impl StringInterner {
    /// Create a new string interner.
    pub fn new() -> Self {
        Self::default()
    }

    /// Intern a string, returning a reference to the interned copy.
    pub fn intern(&mut self, s: &str) -> &str {
        // Check if already interned.
        if let Some(idx) = self
            .storage
            .iter()
            .enumerate()
            .find_map(|(idx, stored)| {
                if stored == s && self.lookup.contains(&idx) {
                    Some(idx)
                } else {
                    None
                }
            })
        {
            return &self.storage[idx];
        }

        // Add new string
        let idx = self.storage.len();
        self.storage.push(s.to_string());
        self.lookup.insert(idx);

        &self.storage[idx]
    }

    /// Get the number of interned strings.
    pub fn len(&self) -> usize {
        self.lookup.len()
    }

    /// Check if empty.
    pub fn is_empty(&self) -> bool {
        self.lookup.is_empty()
    }
}

//=============================================================================
// Zero-Copy Parsing Utilities
//=============================================================================

/// Trim whitespace from both ends without allocation.
pub fn trim(s: &str) -> &str {
    s.trim()
}

/// Check if string starts with prefix.
pub fn starts_with(s: &str, prefix: &str) -> bool {
    s.starts_with(prefix)
}

/// Check if string ends with suffix.
pub fn ends_with(s: &str, suffix: &str) -> bool {
    s.ends_with(suffix)
}

/// Parse an integer without allocation.
pub fn parse_int<T: std::str::FromStr>(s: &str) -> Option<T> {
    s.parse().ok()
}

/// Find all occurrences of a pattern.
pub fn find_all<'a>(haystack: &'a str, needle: &str) -> Vec<usize> {
    let mut positions = Vec::new();
    let mut start = 0;

    while let Some(pos) = haystack[start..].find(needle) {
        positions.push(start + pos);
        start += pos + needle.len();
    }

    positions
}

//=============================================================================
// JSON Path Accessor (Simplified)
//=============================================================================

/// A simple zero-copy JSON path accessor.
pub struct JsonPathAccessor<'a> {
    json: &'a str,
}

impl<'a> JsonPathAccessor<'a> {
    /// Create a new JSON path accessor.
    pub fn new(json: &'a str) -> Self {
        Self { json }
    }

    /// Get a string value at a path like "user.name".
    pub fn get_string(&self, path: &str) -> Option<&'a str> {
        let mut current = self.json;

        for key in path.split('.') {
            // Find the key
            let search_key = format!("\"{}\"", key);
            let key_pos = current.find(&search_key)?;

            // Find the colon
            let after_key = &current[key_pos + search_key.len()..];
            let colon_pos = after_key.find(':')?;

            // Get the value part
            let value_part = after_key[colon_pos + 1..].trim_start();
            current = value_part;
        }

        // Extract string value
        if current.starts_with('"') {
            let content = &current[1..];
            let end_quote = content.find('"')?;
            Some(&content[..end_quote])
        } else {
            None
        }
    }

    /// Get a number value at a path.
    pub fn get_number(&self, path: &str) -> Option<f64> {
        let mut current = self.json;

        for key in path.split('.') {
            let search_key = format!("\"{}\"", key);
            let key_pos = current.find(&search_key)?;

            let after_key = &current[key_pos + search_key.len()..];
            let colon_pos = after_key.find(':')?;

            let value_part = after_key[colon_pos + 1..].trim_start();
            current = value_part;
        }

        // Find the end of the number
        let end = current
            .find(|c: char| !c.is_ascii_digit() && c != '.' && c != '-' && c != '+' && c != 'e' && c != 'E')
            .unwrap_or(current.len());

        current[..end].parse().ok()
    }
}

//=============================================================================
// Zero-Copy Buffer
//=============================================================================

/// A buffer for building strings with zero-copy views.
#[derive(Default)]
pub struct ZeroCopyBuffer {
    data: Vec<u8>,
}

impl ZeroCopyBuffer {
    /// Create a new buffer with initial capacity.
    pub fn with_capacity(capacity: usize) -> Self {
        Self {
            data: Vec::with_capacity(capacity),
        }
    }

    /// Append data to the buffer.
    pub fn push_str(&mut self, s: &str) {
        self.data.extend_from_slice(s.as_bytes());
    }

    /// Get the buffer contents as a string slice.
    pub fn as_str(&self) -> &str {
        // SAFETY: We only push valid UTF-8 data
        unsafe { std::str::from_utf8_unchecked(&self.data) }
    }

    /// Clear the buffer.
    pub fn clear(&mut self) {
        self.data.clear();
    }

    /// Get the current length.
    pub fn len(&self) -> usize {
        self.data.len()
    }

    /// Check if empty.
    pub fn is_empty(&self) -> bool {
        self.data.is_empty()
    }

    /// Get the capacity.
    pub fn capacity(&self) -> usize {
        self.data.capacity()
    }
}

//=============================================================================
// Cache-Efficient String Comparison
//=============================================================================

/// Compare strings with early termination.
pub fn fast_compare(a: &str, b: &str) -> std::cmp::Ordering {
    let a_bytes = a.as_bytes();
    let b_bytes = b.as_bytes();
    let min_len = a_bytes.len().min(b_bytes.len());

    // Compare in chunks for better cache usage
    const CHUNK_SIZE: usize = std::mem::size_of::<usize>();

    let mut i = 0;

    // Compare chunks
    while i + CHUNK_SIZE <= min_len {
        let chunk_a = &a_bytes[i..i + CHUNK_SIZE];
        let chunk_b = &b_bytes[i..i + CHUNK_SIZE];

        if chunk_a != chunk_b {
            // Mismatch in this chunk, compare byte by byte
            for j in 0..CHUNK_SIZE {
                match chunk_a[j].cmp(&chunk_b[j]) {
                    std::cmp::Ordering::Equal => continue,
                    other => return other,
                }
            }
        }

        i += CHUNK_SIZE;
    }

    // Compare remaining bytes
    while i < min_len {
        match a_bytes[i].cmp(&b_bytes[i]) {
            std::cmp::Ordering::Equal => i += 1,
            other => return other,
        }
    }

    // Equal up to min_len, longer one is greater
    a_bytes.len().cmp(&b_bytes.len())
}

//=============================================================================
// Tests
//=============================================================================

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn test_split() {
        let parts: Vec<_> = split("a,b,c,d", ',').collect();
        assert_eq!(parts, vec!["a", "b", "c", "d"]);

        let parts: Vec<_> = split("a,,b", ',').collect();
        assert_eq!(parts, vec!["a", "", "b"]);
    }

    #[test]
    fn test_cow_string() {
        let borrowed = CowString::borrowed("hello");
        assert!(borrowed.is_borrowed());

        let mut cow = CowString::borrowed("hello");
        cow.push_str(" world");
        assert!(!cow.is_borrowed());
        assert_eq!(cow.as_str(), "hello world");
    }

    #[test]
    fn test_csv_parser() {
        let csv = "name,age,city\nJohn,30,NYC\nJane,25,LA\n";
        let rows: Vec<_> = parse_csv(csv, ',').collect();

        assert_eq!(rows.len(), 3);
        assert_eq!(rows[0].fields, vec!["name", "age", "city"]);
        assert_eq!(rows[1].fields, vec!["John", "30", "NYC"]);
    }

    #[test]
    fn test_string_interner() {
        let mut interner = StringInterner::new();

        let s1 = interner.intern("hello");
        let s2 = interner.intern("world");
        let s3 = interner.intern("hello");

        assert_eq!(s1, "hello");
        assert_eq!(s2, "world");
        assert_eq!(s1, s3);
        assert_eq!(interner.len(), 2);
    }

    #[test]
    fn test_trim() {
        assert_eq!(trim("  hello  "), "hello");
        assert_eq!(trim("hello"), "hello");
    }

    #[test]
    fn test_find_all() {
        let positions = find_all("the quick brown fox the lazy the", "the");
        assert_eq!(positions, vec![0, 20, 29]);
    }

    #[test]
    fn test_json_path() {
        let json = r#"{"user": {"name": "John", "age": 30}}"#;
        let accessor = JsonPathAccessor::new(json);

        assert_eq!(accessor.get_string("user.name"), Some("John"));
        assert_eq!(accessor.get_number("user.age"), Some(30.0));
    }

    #[test]
    fn test_fast_compare() {
        use std::cmp::Ordering;

        assert_eq!(fast_compare("abc", "abc"), Ordering::Equal);
        assert_eq!(fast_compare("abc", "abd"), Ordering::Less);
        assert_eq!(fast_compare("abd", "abc"), Ordering::Greater);
        assert_eq!(fast_compare("ab", "abc"), Ordering::Less);
    }

    #[test]
    fn test_zero_copy_buffer() {
        let mut buffer = ZeroCopyBuffer::with_capacity(100);
        buffer.push_str("Hello");
        buffer.push_str(", ");
        buffer.push_str("World!");

        assert_eq!(buffer.as_str(), "Hello, World!");
        assert_eq!(buffer.len(), 13);

        buffer.clear();
        assert!(buffer.is_empty());
    }
}
