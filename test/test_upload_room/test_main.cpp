// What an upload costs the logs (dashcore/upload_room.h): room for a file that goes to the storage while it arrives, and
// what is said when it goes wrong.

#include <unity.h>

#include <algorithm>
#include <string>
#include <vector>

#include <dashcore/upload_room.h>

using namespace dash;

namespace {

constexpr size_t kKB = 1024, kSpare = 64 * kKB, kPiece = 4 * kKB;

// Sends `sent` of `total` bytes to a storage with `free` bytes left and logs of `logSize` each. Returns how many logs went.
size_t logsLost(size_t total, size_t sent, size_t free, size_t logSize) {
    PieceRoom room(total, free, kSpare);
    size_t lost = 0;
    for (size_t at = 0; at < sent;) {
        const size_t n = std::min(kPiece, total - at);
        const size_t needed = room.before(n);
        while (free < needed) {
            free += logSize;
            ++lost;
        }
        TEST_ASSERT_TRUE_MESSAGE(free >= n + kSpare, "the reserve stays free");
        free -= n;
        at += n;
    }
    return lost;
}

}  // namespace

void setUp() {}
void tearDown() {}

void test_enough_room_costs_nothing() {
    TEST_ASSERT_EQUAL(0, logsLost(1000 * kKB, 1000 * kKB, 1000 * kKB + kSpare, 100 * kKB));
    TEST_ASSERT_EQUAL(0, logsLost(1, 1, 1 + kSpare, 100 * kKB));
    PieceRoom room(100 * kKB, 100 * kKB + kSpare, kSpare);
    for (int i = 0; i < 25; ++i) TEST_ASSERT_EQUAL(0, room.before(kPiece));
}

void test_a_broken_upload_costs_only_what_came() {
    // Nothing is free beside the reserve: all of it takes ten logs, the first piece one.
    TEST_ASSERT_EQUAL(10, logsLost(1000 * kKB, 1000 * kKB, kSpare, 100 * kKB));
    TEST_ASSERT_EQUAL(1, logsLost(1000 * kKB, kPiece, kSpare, 100 * kKB));
    TEST_ASSERT_EQUAL(0, logsLost(1000 * kKB, 0, kSpare, 100 * kKB));
    // What was free is used first.
    TEST_ASSERT_EQUAL(0, logsLost(1000 * kKB, 200 * kKB, 200 * kKB + kSpare, 100 * kKB));
}

void test_no_more_than_the_file_needs() {
    PieceRoom room(10 * kKB, 0, kSpare);
    TEST_ASSERT_EQUAL(10 * kKB + kSpare, room.before(kPiece));
    TEST_ASSERT_EQUAL(0, room.before(kPiece));
    TEST_ASSERT_EQUAL(0, room.before(2 * kKB));
    // In steps of 64 KB for a large one.
    PieceRoom large(1000 * kKB, 0, kSpare);
    TEST_ASSERT_EQUAL(PieceRoom::kStep + kSpare, large.before(kPiece));
    for (int i = 1; i < 16; ++i) TEST_ASSERT_EQUAL(0, large.before(kPiece));
    TEST_ASSERT_EQUAL(PieceRoom::kStep + kSpare, large.before(kPiece));
}

void test_the_message_is_true() {
    TEST_ASSERT_EQUAL_STRING("The upload broke off. Nothing was changed; try again.", brokenUploadText("The upload broke off.", {}).c_str());
    TEST_ASSERT_EQUAL_STRING("The upload broke off. Log 3 was removed to make room. Nothing else was changed; try again.",
                             brokenUploadText("The upload broke off.", {3}).c_str());
    TEST_ASSERT_EQUAL_STRING("", logsGoneText({}).c_str());
    TEST_ASSERT_EQUAL_STRING("Logs 3 and 4 were removed to make room.", logsGoneText({3, 4}).c_str());
    TEST_ASSERT_EQUAL_STRING("Logs 3, 4 and 9 were removed to make room.", logsGoneText({3, 4, 9}).c_str());
    TEST_ASSERT_EQUAL_STRING("6 logs were removed to make room.", logsGoneText({1, 2, 3, 4, 5, 6}).c_str());
    TEST_ASSERT_EQUAL_STRING("It is full.", joined("It is full.", logsGoneText({})).c_str());
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_enough_room_costs_nothing);
    RUN_TEST(test_a_broken_upload_costs_only_what_came);
    RUN_TEST(test_no_more_than_the_file_needs);
    RUN_TEST(test_the_message_is_true);
    return UNITY_END();
}
