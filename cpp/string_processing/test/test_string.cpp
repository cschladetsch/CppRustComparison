#include "string_processing.hpp"
#include <cassert>
#include <iostream>

using namespace strproc;

void test_split() {
    std::cout << "Testing split..." << std::endl;

    auto parts = split("a,b,c,d", ',').collect();
    assert(parts.size() == 4);
    assert(parts[0] == "a");
    assert(parts[1] == "b");
    assert(parts[2] == "c");
    assert(parts[3] == "d");

    // Empty parts
    parts = split("a,,b", ',').collect();
    assert(parts.size() == 3);
    assert(parts[0] == "a");
    assert(parts[1] == "");
    assert(parts[2] == "b");

    // Count without allocation
    assert(split("1,2,3,4,5", ',').count() == 5);

    std::cout << "  Split: PASS" << std::endl;
}

void test_csv_parser() {
    std::cout << "Testing CSV parser..." << std::endl;

    std::string csv = "name,age,city\nJohn,30,NYC\nJane,25,LA\n";
    CSVParser parser(csv);

    std::vector<CSVParser::Row> rows;
    for (const auto& row : parser) {
        rows.push_back(row);
    }

    assert(rows.size() == 3);
    assert(rows[0].fields.size() == 3);
    assert(rows[0].fields[0] == "name");
    assert(rows[1].fields[0] == "John");
    assert(rows[1].fields[1] == "30");

    std::cout << "  CSV parser: PASS" << std::endl;
}

void test_sso_string() {
    std::cout << "Testing SSO string..." << std::endl;

    SSOString small("hi");
    SSOString large("this is a longer string that exceeds SSO capacity");

    assert(small.is_sso());
    assert(!large.is_sso());
    assert(small.view() == "hi");

    std::cout << "  SSO string: PASS" << std::endl;
}

void test_trim() {
    std::cout << "Testing trim..." << std::endl;

    assert(trim("  hello  ") == "hello");
    assert(trim("hello") == "hello");
    assert(trim("  ") == "");
    assert(trim("") == "");
    assert(trim("\t\n hello \t\n") == "hello");

    std::cout << "  Trim: PASS" << std::endl;
}

void test_parse_int() {
    std::cout << "Testing parse_int..." << std::endl;

    assert(parse_int<int>("123").value() == 123);
    assert(parse_int<int>("-456").value() == -456);
    assert(!parse_int<int>("abc").has_value());
    assert(!parse_int<int>("12abc").has_value());

    std::cout << "  Parse int: PASS" << std::endl;
}

void test_starts_ends_with() {
    std::cout << "Testing starts_with/ends_with..." << std::endl;

    assert(starts_with("hello world", "hello"));
    assert(!starts_with("hello world", "world"));
    assert(ends_with("hello world", "world"));
    assert(!ends_with("hello world", "hello"));

    std::cout << "  Starts/ends with: PASS" << std::endl;
}

void test_find_all() {
    std::cout << "Testing find_all..." << std::endl;

    auto positions = find_all("the quick brown fox the lazy the", "the");
    assert(positions.size() == 3);
    assert(positions[0] == 0);
    assert(positions[1] == 20);
    assert(positions[2] == 29);

    positions = find_all("aaaa", "aa");
    assert(positions.size() == 2);

    std::cout << "  Find all: PASS" << std::endl;
}

void test_string_interner() {
    std::cout << "Testing string interner..." << std::endl;

    StringInterner interner;

    auto v1 = interner.intern("hello");
    auto v2 = interner.intern("world");
    auto v3 = interner.intern("hello"); // Should reuse

    assert(v1 == "hello");
    assert(v2 == "world");
    assert(v1.data() == v3.data()); // Same pointer
    assert(interner.size() == 2);

    std::cout << "  String interner: PASS" << std::endl;
}

void test_zero_copy_buffer() {
    std::cout << "Testing zero-copy buffer..." << std::endl;

    ZeroCopyBuffer buffer;
    buffer.append("Hello");
    buffer.append(", ");
    buffer.append("World!");

    assert(buffer.view() == "Hello, World!");
    assert(buffer.size() == 13);

    buffer.clear();
    assert(buffer.size() == 0);

    std::cout << "  Zero-copy buffer: PASS" << std::endl;
}

void test_json_path() {
    std::cout << "Testing JSON path accessor..." << std::endl;

    std::string json = R"({
        "user": {
            "name": "John",
            "age": 30
        },
        "active": true
    })";

    JSONPathAccessor accessor(json);

    auto name = accessor.get_string("user.name");
    assert(name.has_value());
    assert(*name == "John");

    auto age = accessor.get_number("user.age");
    assert(age.has_value());
    assert(*age == 30.0);

    auto missing = accessor.get_string("user.email");
    assert(!missing.has_value());

    std::cout << "  JSON path: PASS" << std::endl;
}

void test_fast_compare() {
    std::cout << "Testing fast compare..." << std::endl;

    assert(fast_compare("abc", "abc") == 0);
    assert(fast_compare("abc", "abd") < 0);
    assert(fast_compare("abd", "abc") > 0);
    assert(fast_compare("ab", "abc") < 0);
    assert(fast_compare("abc", "ab") > 0);

    // Test with longer strings
    std::string a(1000, 'a');
    std::string b = a;
    assert(fast_compare(a, b) == 0);

    b.back() = 'b';
    assert(fast_compare(a, b) < 0);

    std::cout << "  Fast compare: PASS" << std::endl;
}

int main() {
    std::cout << "=== String Processing Tests ===" << std::endl;

    test_split();
    test_csv_parser();
    test_sso_string();
    test_trim();
    test_parse_int();
    test_starts_ends_with();
    test_find_all();
    test_string_interner();
    test_zero_copy_buffer();
    test_json_path();
    test_fast_compare();

    std::cout << "\n=== All tests passed! ===" << std::endl;
    return 0;
}
