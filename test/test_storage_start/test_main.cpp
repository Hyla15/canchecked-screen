// Unit tests for dashcore/storage_start.h: when the dashboard may format its storage by itself.

#include <unity.h>

#include <cstring>
#include <vector>

#include "dashcore/storage_start.h"

using namespace dash;

void setUp() {}
void tearDown() {}

namespace {

StorageStart start(bool opens, bool openedBefore, bool hasFileSystem) {
    StorageSigns s;
    s.opens = opens;
    s.openedBefore = openedBefore;
    s.hasFileSystem = hasFileSystem;
    return storageStart(s);
}

#define START(expected, ...) TEST_ASSERT_EQUAL(int(StorageStart::expected), int(start(__VA_ARGS__)))

// The first bytes of a block as LittleFS 2 writes them: revision, tag, name, then the next tag.
std::vector<uint8_t> littleFsBlock() {
    std::vector<uint8_t> b = {1, 0, 0, 0, 0xF0, 0x0F, 0xFF, 0xF7};
    for (const char c : {'l', 'i', 't', 't', 'l', 'e', 'f', 's'}) b.push_back(uint8_t(c));
    b.resize(kLittleFsBlockBytes, 0xFF);
    return b;
}

}  // namespace

void test_a_storage_that_opens_is_used() {
    for (const bool before : {false, true}) {
        for (const bool fileSystem : {false, true}) START(Ready, true, before, fileSystem);
    }
}

void test_only_a_new_board_is_formatted() {
    START(New, false, false, false);
    START(Damaged, false, true, false);   // its first blocks are gone, but it was there
    START(Damaged, false, false, true);   // from before the note, or the note is gone
    START(Damaged, false, true, true);
}

void test_the_start_of_littlefs() {
    const std::vector<uint8_t> b = littleFsBlock();
    TEST_ASSERT_TRUE(isLittleFsStart(b.data(), b.size()));
    TEST_ASSERT_TRUE(isLittleFsStart(b.data(), kLittleFsStartBytes));
    TEST_ASSERT_FALSE(isLittleFsStart(b.data(), kLittleFsStartBytes - 1));
}

void test_what_another_firmware_left_is_no_littlefs() {
    std::vector<uint8_t> b(kLittleFsStartBytes, 0xFF);  // erased
    TEST_ASSERT_FALSE(isLittleFsStart(b.data(), b.size()));
    b.assign(b.size(), 0);
    TEST_ASSERT_FALSE(isLittleFsStart(b.data(), b.size()));
    b.assign(b.size(), 0xE9);  // code
    TEST_ASSERT_FALSE(isLittleFsStart(b.data(), b.size()));
    // The name in another place: a program that has it as a text.
    std::memcpy(b.data(), "littlefs", 8);
    TEST_ASSERT_FALSE(isLittleFsStart(b.data(), b.size()));
}

void test_the_names_for_the_page() {
    TEST_ASSERT_EQUAL_STRING("ok", storageStartName(StorageStart::Ready));
    TEST_ASSERT_EQUAL_STRING("new", storageStartName(StorageStart::New));
    TEST_ASSERT_EQUAL_STRING("error", storageStartName(StorageStart::Damaged));
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_a_storage_that_opens_is_used);
    RUN_TEST(test_only_a_new_board_is_formatted);
    RUN_TEST(test_the_start_of_littlefs);
    RUN_TEST(test_what_another_firmware_left_is_no_littlefs);
    RUN_TEST(test_the_names_for_the_page);
    return UNITY_END();
}
