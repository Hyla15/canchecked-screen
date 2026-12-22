// Native tests for the list of profiles (dashcore/profile_index.h), also when it is damaged.

#include <unity.h>

#include <string>

#include <dashcore/profile_index.h>

using namespace dash;

void setUp() {}
void tearDown() {}

namespace {

const std::vector<ProfileIndexEntry> kThere = {{"haltech", "Haltech"}, {"me442", "ME442 (MX-5 NB)"}, {"mine", "Mine"}};

ProfileIndex example() {
    ProfileIndex index;
    index.active = "mine";
    index.profiles = kThere;
    return index;
}

bool readable(const std::string& text, int* schemaOut = nullptr) {
    ProfileIndex index;
    std::string err;
    int schema = 0;
    const bool ok = parseProfileIndex(text, index, schema, err);
    TEST_ASSERT_EQUAL(ok, err.empty());
    if (schemaOut != nullptr) *schemaOut = schema;
    return ok;
}

std::string active(const std::string& damaged) { return activeBeforeDamage(damaged, kThere); }

}  // namespace

void test_write_and_read() {
    ProfileIndex index;
    std::string err;
    int schema = 0;
    TEST_ASSERT_TRUE(parseProfileIndex(serializeProfileIndex(example()), index, schema, err));
    TEST_ASSERT_EQUAL(kProfileIndexSchema, schema);
    TEST_ASSERT_EQUAL_STRING("mine", index.active.c_str());
    TEST_ASSERT_EQUAL(3, index.profiles.size());
    TEST_ASSERT_EQUAL_STRING("haltech", index.profiles[0].id.c_str());
    TEST_ASSERT_EQUAL_STRING("ME442 (MX-5 NB)", index.profiles[1].name.c_str());

    TEST_ASSERT_TRUE(parseProfileIndex(R"({"active":"a","profiles":[{"id":"a"},{"id":"../b"},{"name":"c"}]})", index, schema, err));
    TEST_ASSERT_EQUAL(1, index.profiles.size());
}

// Every way to be damaged, also the one that is still JSON.
void test_damage_is_seen() {
    const std::string good = serializeProfileIndex(example());
    for (size_t n = 0; n + 2 < good.size(); ++n) TEST_ASSERT_FALSE(readable(good.substr(0, n)));
    TEST_ASSERT_FALSE(readable(std::string(200, '\0')));
    TEST_ASSERT_FALSE(readable(std::string(200, '\xFF')));
    for (const char* text : {"null", "{}", "[]", "0", R"({"schema":1,"active":"mine"})", R"({"active":"mine","profiles":[]})",
                             R"({"active":"mine","profiles":{"id":"mine"}})"}) {
        TEST_ASSERT_FALSE_MESSAGE(readable(text), text);
    }
    // Of newer firmware, which may keep its profiles elsewhere: not damaged.
    int schema = 0;
    TEST_ASSERT_TRUE(readable(R"({"schema":2,"groups":[]})", &schema));
    TEST_ASSERT_EQUAL(2, schema);
}

void test_the_active_profile_is_found_back() {
    const std::string good = serializeProfileIndex(example());
    TEST_ASSERT_EQUAL_STRING("mine", active(good.substr(0, 40)).c_str());
    TEST_ASSERT_EQUAL_STRING("mine", active("{\"active\":\"mine\",\"prof").c_str());
    // Nothing to go by, or a profile that is not there (any more): never a guess, which could be
    // another ECU.
    for (const char* text : {"", "{\"schema\": 1, \"act", "\"active\"", "\"active\":", "\"active\": \"", "\"active\": \"mi",
                             "\"active\": 3", "{\"active\":\"gone\"}"}) {
        TEST_ASSERT_EQUAL_STRING_MESSAGE("", active(text).c_str(), text);
    }
    TEST_ASSERT_EQUAL_STRING("haltech", activeBeforeDamage("", {kThere.front()}).c_str());  // the only one
    TEST_ASSERT_EQUAL_STRING("", activeBeforeDamage("", {}).c_str());
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_write_and_read);
    RUN_TEST(test_damage_is_seen);
    RUN_TEST(test_the_active_profile_is_found_back);
    return UNITY_END();
}
