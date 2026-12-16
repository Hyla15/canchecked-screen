// Unit tests for the small text rules (dashcore/text_util.h), the start of reading a JSON file
// (dashcore/json_doc.h), which the files of dashcore share, and the lines typed on a serial
// console (dashcore/line_reader.h).

#include <unity.h>

#include <string>

#include "dashcore/json_doc.h"
#include "dashcore/line_reader.h"
#include "dashcore/text_util.h"

using namespace dash;

void setUp() {}
void tearDown() {}

enum class Fruit : uint8_t { None, Apple, Pear, Plum };

const char* fruitName(Fruit f) {
    switch (f) {
        case Fruit::Apple: return "apple";
        case Fruit::Pear: return "pear";
        case Fruit::Plum: return "plum";
        case Fruit::None: break;
    }
    return "";
}

void test_equals_ignore_case() {
    TEST_ASSERT_TRUE(equalsIgnoreCase("Left", "lEFT"));
    TEST_ASSERT_TRUE(equalsIgnoreCase("", ""));
    TEST_ASSERT_FALSE(equalsIgnoreCase("left", "lef"));
    TEST_ASSERT_FALSE(equalsIgnoreCase("lef", "left"));
    TEST_ASSERT_FALSE(equalsIgnoreCase("left", "righ"));
}

void test_enum_from_name() {
    Fruit f = Fruit::None;
    TEST_ASSERT_TRUE(enumFromName("plum", fruitName, 1, 4, f));
    TEST_ASSERT_EQUAL_INT(int(Fruit::Plum), int(f));
    // Not found: the value stays as it was.
    TEST_ASSERT_FALSE(enumFromName("cherry", fruitName, 1, 4, f));
    TEST_ASSERT_FALSE(enumFromName(nullptr, fruitName, 1, 4, f));
    TEST_ASSERT_FALSE(enumFromName("Apple", fruitName, 1, 4, f));
    TEST_ASSERT_EQUAL_INT(int(Fruit::Plum), int(f));
    TEST_ASSERT_TRUE(enumFromName("Apple", fruitName, 1, 4, f, NameCase::Ignore));
    TEST_ASSERT_EQUAL_INT(int(Fruit::Apple), int(f));
}

void test_enum_from_name_only_tries_its_range() {
    Fruit f = Fruit::Pear;
    TEST_ASSERT_FALSE(enumFromName("", fruitName, 1, 4, f));  // the one without a name
    TEST_ASSERT_FALSE(enumFromName("plum", fruitName, 1, 3, f));
    TEST_ASSERT_EQUAL_INT(int(Fruit::Pear), int(f));
}

void test_hex_digit() {
    TEST_ASSERT_EQUAL_INT(0, hexDigit('0'));
    TEST_ASSERT_EQUAL_INT(9, hexDigit('9'));
    TEST_ASSERT_EQUAL_INT(10, hexDigit('a'));
    TEST_ASSERT_EQUAL_INT(15, hexDigit('F'));
    for (char c : {'g', 'G', '/', ':', '@', '`', ' ', '\0'}) TEST_ASSERT_EQUAL_INT(-1, hexDigit(c));
}

void test_parse_hex_color() {
    uint32_t rgb = 0x123456;
    for (const char* bad : {"", "#", "#12345", "#1234567", "123456", "#12345g", "red"}) {
        TEST_ASSERT_FALSE_MESSAGE(parseHexColor(bad, rgb), bad);
    }
    TEST_ASSERT_FALSE(parseHexColor(nullptr, rgb));
    TEST_ASSERT_EQUAL_HEX32(0x123456, rgb);  // left alone
    TEST_ASSERT_TRUE(parseHexColor("#FF4a1C", rgb));
    TEST_ASSERT_EQUAL_HEX32(0xFF4A1C, rgb);
}

void test_ascii_text_for_the_screen() {
    TEST_ASSERT_EQUAL_STRING("", asciiText("").c_str());
    TEST_ASSERT_EQUAL_STRING("Home 2.4 ~!", asciiText("Home 2.4 ~!").c_str());
    TEST_ASSERT_EQUAL_STRING("Sam's 'iPhone' \"15\"",
                             asciiText("Sam\xE2\x80\x99s \xE2\x80\x98iPhone\xE2\x80\x99 \xE2\x80\x9C" "15\xE2\x80\x9D").c_str());
    TEST_ASSERT_EQUAL_STRING("Caf? ?", asciiText("Caf\xC3\xA9 \xF0\x9F\x9A\x97").c_str());
    TEST_ASSERT_EQUAL_STRING("?a?", asciiText("\x01" "a\xE2\x80").c_str());  // control, cut off
}

void test_cut_utf8() {
    std::string s = "oil";
    cutUtf8(s, 3);  // fits
    TEST_ASSERT_EQUAL_STRING("oil", s.c_str());
    cutUtf8(s, 2);
    TEST_ASSERT_EQUAL_STRING("oi", s.c_str());

    const std::string degrees = "9\xC2\xB0\xE2\x82\xAC";  // 9, a degree sign (2 bytes), a euro sign (3)
    const size_t kept[] = {0, 1, 1, 3, 3, 3, 6};
    for (size_t max = 0; max <= 6; ++max) {
        s = degrees;
        cutUtf8(s, max);
        TEST_ASSERT_EQUAL_UINT32(kept[max], s.size());
    }
}

void test_parse_json_object() {
    JsonDocument doc;
    std::string err;
    const std::string good = "{\"a\":1}", list = "[1]", broken = "{\"a\":";
    TEST_ASSERT_TRUE(parseJsonObject(doc, good.data(), good.size(), "x.json", err));
    TEST_ASSERT_EQUAL_INT(1, doc["a"].as<int>());
    TEST_ASSERT_EQUAL_STRING("", err.c_str());
    TEST_ASSERT_FALSE(parseJsonObject(doc, list.data(), list.size(), "x.json", err));
    TEST_ASSERT_EQUAL_STRING("x.json: not a JSON object", err.c_str());
    TEST_ASSERT_FALSE(parseJsonObject(doc, broken.data(), broken.size(), "x.json", err));
    TEST_ASSERT_EQUAL_STRING("x.json: IncompleteInput", err.c_str());
}

void test_parse_json_file_checks_the_schema() {
    JsonDocument doc;
    std::string err;
    for (const std::string& ok : {std::string("{}"), std::string("{\"schema\":1}"), std::string("{\"schema\":2}")}) {
        TEST_ASSERT_TRUE_MESSAGE(parseJsonFile(doc, ok.data(), ok.size(), "x.json", 2, err), ok.c_str());
    }
    const std::string newer = "{\"schema\":3}";
    TEST_ASSERT_FALSE(parseJsonFile(doc, newer.data(), newer.size(), "x.json", 2, err));
    TEST_ASSERT_EQUAL_STRING("x.json was written by newer firmware (schema 3)", err.c_str());
}

// Types `text`; the lines that came out, each followed by "|".
template <size_t N>
std::string typed(LineReader<N>& reader, const char* text) {
    std::string out;
    for (const char* p = text; *p != '\0'; ++p) {
        if (const char* line = reader.feed(static_cast<unsigned char>(*p))) out += std::string(line) + "|";
    }
    return out;
}

void test_line_reader_gives_whole_lines() {
    LineReader<16> reader;
    TEST_ASSERT_EQUAL_STRING("", typed(reader, "sta").c_str());
    TEST_ASSERT_EQUAL_STRING("status|page 2|", typed(reader, "tus\npage 2\r").c_str());
    // CR LF is one end of line, and an empty line is none.
    TEST_ASSERT_EQUAL_STRING("a|b|", typed(reader, "a\r\n\r\n\nb\r\n").c_str());
}

void test_line_reader_backspace_and_control_characters() {
    LineReader<16> reader;
    TEST_ASSERT_EQUAL_STRING("help|", typed(reader, "hex\x08lp\n").c_str());
    TEST_ASSERT_EQUAL_STRING("a|", typed(reader, "\x7F\x7F" "a\n").c_str());  // nothing to take back
    TEST_ASSERT_EQUAL_STRING("ab|", typed(reader, "a\t\x1B" "b\n").c_str());
    TEST_ASSERT_NULL(reader.feed(-1));  // nothing to read
    TEST_ASSERT_EQUAL_STRING("c|", typed(reader, "c\n").c_str());
}

void test_line_reader_drops_what_does_not_fit() {
    LineReader<5> reader;
    TEST_ASSERT_EQUAL_STRING("abcd|", typed(reader, "abcdefgh\n").c_str());
    TEST_ASSERT_EQUAL_STRING("xy|", typed(reader, "xy\n").c_str());  // the next line starts afresh
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_equals_ignore_case);
    RUN_TEST(test_enum_from_name);
    RUN_TEST(test_enum_from_name_only_tries_its_range);
    RUN_TEST(test_hex_digit);
    RUN_TEST(test_parse_hex_color);
    RUN_TEST(test_cut_utf8);
    RUN_TEST(test_ascii_text_for_the_screen);
    RUN_TEST(test_parse_json_object);
    RUN_TEST(test_parse_json_file_checks_the_schema);
    RUN_TEST(test_line_reader_gives_whole_lines);
    RUN_TEST(test_line_reader_backspace_and_control_characters);
    RUN_TEST(test_line_reader_drops_what_does_not_fit);
    return UNITY_END();
}
