// How much of the storage is in use (dashcore/storage_count.h): what LittleFS counts twice, and what is remembered.

#include <unity.h>

#include <dashcore/storage_count.h>

using namespace dash;

namespace {
constexpr size_t kBlock = 4096;
size_t kb(size_t bytes) { return littleFsBytes(bytes, kBlock) / 1024; }
}  // namespace

void setUp() {}
void tearDown() {}

// As the board counted them: two pictures of the user, and one of the bench.
void test_what_a_file_takes() {
    TEST_ASSERT_EQUAL_UINT(776, kb(792858));
    TEST_ASSERT_EQUAL_UINT(1084, kb(1105302));
    TEST_ASSERT_EQUAL_UINT(2044, kb(2085712));
    TEST_ASSERT_EQUAL_UINT(0, kb(0));
    TEST_ASSERT_EQUAL_UINT(4, kb(1));
    TEST_ASSERT_EQUAL_UINT(4, kb(4096));
    TEST_ASSERT_EQUAL_UINT(8, kb(4097));
    TEST_ASSERT_EQUAL_UINT(8, kb(4096 + 4092));  // the second block has one pointer
    TEST_ASSERT_EQUAL_UINT(12, kb(4096 + 4093));
}

uint32_t open(OpenReads& r, const char* path, size_t bytes) {
    r.opening();
    TEST_ASSERT_FALSE(r.steady());
    const uint32_t n = r.opened(path, bytes);
    TEST_ASSERT_TRUE(r.steady());
    return n;
}

void test_one_reader_is_counted_well() {
    OpenReads r;
    const uint32_t a = open(r, "/bg/1.anim", 792858), b = open(r, "/bg/2.anim", 1353594);
    TEST_ASSERT_EQUAL_UINT(0, r.countedTwice(kBlock));
    r.closed(a);
    r.closed(b);
    TEST_ASSERT_EQUAL_UINT(0, r.countedTwice(kBlock));
}

// The screen reads it, and the page asks for the list of pictures: until the screen lets go.
void test_opened_again_meanwhile() {
    OpenReads r;
    const uint32_t screen = open(r, "/bg/1.anim", 792858);
    r.closed(open(r, "/bg/1.anim", 792858));
    r.closed(open(r, "/bg/6.anim", 1105302));
    TEST_ASSERT_EQUAL_UINT(776 * 1024, r.countedTwice(kBlock));
    r.closed(open(r, "/bg/1.anim", 792858));  // not a third time
    TEST_ASSERT_EQUAL_UINT(776 * 1024, r.countedTwice(kBlock));
    r.closed(screen);
    TEST_ASSERT_EQUAL_UINT(0, r.countedTwice(kBlock));
}

// LittleFS never says that more is in use than there is, so in a storage that is nearly full it is not clear how much it is.
void test_nearly_full() {
    constexpr size_t kTotal = 10000 * 1024;
    OpenReads r;
    size_t used = kTotal;
    TEST_ASSERT_TRUE(r.putRight(used, kTotal, kBlock));  // nothing is counted twice: it is full
    TEST_ASSERT_EQUAL_UINT(kTotal, used);
    const uint32_t screen = open(r, "/bg/1.anim", 792858);
    r.closed(open(r, "/bg/1.anim", 792858));
    TEST_ASSERT_FALSE(r.putRight(used, kTotal, kBlock));
    used = kTotal - 4096;
    TEST_ASSERT_TRUE(r.putRight(used, kTotal, kBlock));
    TEST_ASSERT_EQUAL_UINT(kTotal - 4096 - 776 * 1024, used);
    r.closed(screen);

    KnownUse k;
    TEST_ASSERT_FALSE(k.last(used));
    k.found(k.begin(), 7000, 5);
    k.changed();
    TEST_ASSERT_TRUE(k.last(used));
    TEST_ASSERT_EQUAL_UINT(7000, used);
}

// A slow phone downloads it while the screen opens and closes it: from the closing on, until the phone is done.
void test_the_first_one_stays_open() {
    OpenReads r;
    const uint32_t phone = open(r, "/bg/1.anim", 792858);
    const uint32_t screen = open(r, "/bg/1.anim", 792858);
    TEST_ASSERT_EQUAL_UINT(0, r.countedTwice(kBlock));  // both open: it is still counted well
    r.closed(screen);
    TEST_ASSERT_EQUAL_UINT(776 * 1024, r.countedTwice(kBlock));
    r.closed(phone);
    r.closed(phone);  // once is enough
    TEST_ASSERT_EQUAL_UINT(0, r.countedTwice(kBlock));
}

void test_a_small_file_is_not_counted_apart() {
    OpenReads r;
    const uint32_t a = open(r, "/config/device.json", 575);
    r.closed(open(r, "/config/device.json", 575));
    TEST_ASSERT_EQUAL_UINT(0, r.countedTwice(kBlock));
    r.closed(a);
}

// A count during which something was opened or closed is no good.
void test_a_count_that_was_disturbed() {
    OpenReads r;
    uint32_t v = r.version();
    r.opening();
    r.notOpened();  // it was not there
    TEST_ASSERT_TRUE(r.steady());
    TEST_ASSERT_TRUE(v != r.version());
    const uint32_t a = open(r, "/bg/1.anim", 792858);
    v = r.version();
    r.closed(a);
    TEST_ASSERT_TRUE(v != r.version());
}

void test_known_until_something_changes() {
    KnownUse k;
    size_t used = 0;
    TEST_ASSERT_FALSE(k.known(0, 60000, used));
    k.found(k.begin(), 0, 1000);  // an empty storage is known as well
    TEST_ASSERT_TRUE(k.known(1000, 60000, used));
    TEST_ASSERT_EQUAL_UINT(0, used);
    k.found(k.begin(), 5000, 2000);
    TEST_ASSERT_TRUE(k.known(61999, 60000, used));
    TEST_ASSERT_EQUAL_UINT(5000, used);
    TEST_ASSERT_FALSE(k.known(62000, 60000, used));
    k.changed();
    TEST_ASSERT_FALSE(k.known(2001, 60000, used));
}

// A task that began to count before a picture was removed is done after the one that counted without it.
void test_an_older_count_does_not_win() {
    KnownUse k;
    size_t used = 0;
    const uint32_t slow = k.begin();
    k.changed();
    k.found(slow, 9000, 100);  // and nobody counted since: not good either
    TEST_ASSERT_FALSE(k.known(100, 60000, used));
    k.found(k.begin(), 5000, 200);
    k.found(slow, 9000, 300);
    TEST_ASSERT_TRUE(k.known(300, 60000, used));
    TEST_ASSERT_EQUAL_UINT(5000, used);
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_what_a_file_takes);
    RUN_TEST(test_one_reader_is_counted_well);
    RUN_TEST(test_opened_again_meanwhile);
    RUN_TEST(test_the_first_one_stays_open);
    RUN_TEST(test_nearly_full);
    RUN_TEST(test_a_small_file_is_not_counted_apart);
    RUN_TEST(test_a_count_that_was_disturbed);
    RUN_TEST(test_known_until_something_changes);
    RUN_TEST(test_an_older_count_does_not_win);
    return UNITY_END();
}
