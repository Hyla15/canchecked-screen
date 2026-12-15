// Unit tests for dashcore/seed_record.h: which built-in profiles a dashboard gets, once.

#include <unity.h>

#include "dashcore/seed_record.h"

using namespace dash;

void setUp() {}
void tearDown() {}

namespace {
const std::vector<std::string> kSeeds = {"me442", "emu_black", "haltech"};
}

void test_an_older_dashboard_gets_the_new_seeds_once() {
    // A dashboard from before the record: me442 is in the list (the user's own copy).
    const auto steps = planSeeds(kSeeds, {"me442"}, {});
    TEST_ASSERT_EQUAL(3, int(steps.size()));
    TEST_ASSERT_EQUAL_STRING("me442", steps[0].id.c_str());
    TEST_ASSERT_FALSE(steps[0].write);  // never overwritten
    TEST_ASSERT_TRUE(steps[1].write);
    TEST_ASSERT_TRUE(steps[2].write);
    // Next start: all offered, nothing to do.
    TEST_ASSERT_EQUAL(0, int(planSeeds(kSeeds, {"me442", "emu_black", "haltech"}, kSeeds).size()));
}

void test_a_deleted_seed_stays_deleted() {
    TEST_ASSERT_EQUAL(0, int(planSeeds(kSeeds, {"me442"}, kSeeds).size()));
}

void test_a_profile_with_the_seed_id_is_kept() {
    // The user uploaded a DBC and named the profile "Haltech": id haltech is taken.
    const auto steps = planSeeds(kSeeds, {"me442", "haltech"}, {"me442"});
    TEST_ASSERT_EQUAL(2, int(steps.size()));
    TEST_ASSERT_TRUE(steps[0].write);   // emu_black
    TEST_ASSERT_FALSE(steps[1].write);  // haltech: only recorded
}

void test_a_later_firmware_with_one_more_seed() {
    const std::vector<std::string> more = {"me442", "emu_black", "haltech", "link"};
    const auto steps = planSeeds(more, {"me442"}, kSeeds);
    TEST_ASSERT_EQUAL(1, int(steps.size()));
    TEST_ASSERT_EQUAL_STRING("link", steps[0].id.c_str());
    TEST_ASSERT_TRUE(steps[0].write);
}

void test_duplicate_seed_ids_are_planned_once() {
    TEST_ASSERT_EQUAL(1, int(planSeeds({"me442", "me442"}, {}, {}).size()));
}

void test_record_round_trip() {
    const std::string text = serializeSeedRecord({"me442", "emu_black", "me442", "haltech"});
    TEST_ASSERT_EQUAL_STRING("{\"offered\":[\"me442\",\"emu_black\",\"haltech\"]}\n", text.c_str());
    std::vector<std::string> back;
    TEST_ASSERT_TRUE(parseSeedRecord(text, back));
    TEST_ASSERT_EQUAL(3, int(back.size()));
    TEST_ASSERT_EQUAL_STRING("haltech", back[2].c_str());
}

void test_record_that_is_not_one() {
    std::vector<std::string> out = {"x"};
    TEST_ASSERT_FALSE(parseSeedRecord("", out));
    TEST_ASSERT_EQUAL(0, int(out.size()));
    TEST_ASSERT_FALSE(parseSeedRecord("{\"offered\": 3}", out));
    TEST_ASSERT_FALSE(parseSeedRecord("[1,2]", out));
    // Invalid ids and duplicates are skipped, the rest is kept.
    TEST_ASSERT_TRUE(parseSeedRecord("{\"offered\":[\"me442\",\"../x\",\"\",7,\"me442\",\"haltech\"]}", out));
    TEST_ASSERT_EQUAL(2, int(out.size()));
    TEST_ASSERT_EQUAL_STRING("me442", out[0].c_str());
    TEST_ASSERT_EQUAL_STRING("haltech", out[1].c_str());
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_an_older_dashboard_gets_the_new_seeds_once);
    RUN_TEST(test_a_deleted_seed_stays_deleted);
    RUN_TEST(test_a_profile_with_the_seed_id_is_kept);
    RUN_TEST(test_a_later_firmware_with_one_more_seed);
    RUN_TEST(test_duplicate_seed_ids_are_planned_once);
    RUN_TEST(test_record_round_trip);
    RUN_TEST(test_record_that_is_not_one);
    return UNITY_END();
}
