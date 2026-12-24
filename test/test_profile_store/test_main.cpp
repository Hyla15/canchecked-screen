// The profiles as they are stored (src/storage/profile_store.cpp, the board's own file) on a storage in memory, with the power
// that goes at any change, and with a change that does not work at the start after it. A profile is the old one or the new one,
// never half of each: a wrong value looks as real as a right one.

#include <unity.h>

#include <random>

#include "../../src/storage/profile_store.cpp"
#include "../support/board/fake_storage.h"

void setUp() { board::storage = board::Storage{}; }
void tearDown() {}

namespace {

constexpr const char* kFiles[] = {"source.dbc", "signals.json", "mapping.json", "profile.json"};

// Every file says of which version it is.
std::string content(const std::string& id, const std::string& file, int version) {
    const std::string v = R"("version":)" + std::to_string(version);
    if (file == "source.dbc") return v;
    if (file == "signals.json") return R"({"schema":1,)" + v + R"(,"messages":[]})";
    if (file == "mapping.json") return R"({"schema":1,)" + v + R"(,"channels":{}})";
    return R"({"schema":1,"id":")" + id + R"(","name":")" + id + R"(",)" + v + R"(,"can":{"bitrate":500000,"bitrateMode":"auto"}})";
}

int versionOf(const std::string& id, const char* file) {  // -1: not there; 0: a built-in one
    const auto it = board::storage.files.find(profiles::filePath(id, file));
    if (it == board::storage.files.end()) return -1;
    const size_t at = it->second.find("\"version\":");
    return at == std::string::npos ? 0 : std::atoi(it->second.c_str() + at + 10);
}

void upload(const std::string& id, int version) {
    std::string err;
    profiles::prepareStaging(id, err);
    for (const char* file : kFiles) storage::writeFileAtomic(profiles::stagedPath(id, file).c_str(), content(id, file, version));
}

struct Round {
    std::string what;  // what was done, for the message
    int cuts = 0;
};

// One dashboard: profiles uploaded, replaced and removed, with the power going at random.
void live(unsigned seed, bool refusals, Round& round) {
    std::mt19937 r(seed);
    board::storage = board::Storage{};
    std::string log, err;
    TEST_ASSERT_TRUE(profiles::ensureSeeded(log));
    std::map<std::string, int> now{{"me442", 0}, {"emu_black", 0}};
    round.what = "seed " + std::to_string(seed) + ":";
    for (int version = 1; version <= 12; ++version) {
        const std::string id = r() % 3 == 0 ? "me442" : (r() % 2 ? "mine" : "other");
        const int before = now.count(id) ? now[id] : -1;
        const bool removing = r() % 5 == 0 && id != "me442" && before >= 0;
        round.what += (removing ? " remove " : " ") + id + (removing ? "" : " " + std::to_string(version));
        board::storage.cutAfter = r() % 2 ? long(r() % 45) : -1;
        bool cut = false;
        try {
            if (removing) {
                profiles::remove(id, err);
            } else {
                upload(id, version);
                profiles::CommitResult result;
                TEST_ASSERT_TRUE_MESSAGE(profiles::commit(id, {std::begin(kFiles), std::end(kFiles)}, result, err), (round.what + ": " + err).c_str());
            }
        } catch (const board::PowerCut&) {
            cut = true;
            ++round.cuts;
            round.what += " CUT";
        }
        // The starts after it: the power may go again, and a change may not work.
        for (int start = 0; cut && start < 3; ++start) {
            board::storage.cutAfter = start < 2 && r() % 2 ? long(r() % 12) : -1;
            board::storage.refuseAfter = refusals && start == 0 ? long(r() % 8) : -1;
            try {
                profiles::ensureSeeded(log);
            } catch (const board::PowerCut&) {
                round.what += " CUT AGAIN";
            }
        }
        board::storage.cutAfter = board::storage.refuseAfter = -1;

        profiles::Index index;
        TEST_ASSERT_TRUE_MESSAGE(profiles::readIndex(index, err), round.what.c_str());
        const bool there = std::any_of(index.profiles.begin(), index.profiles.end(), [&](const profiles::IndexEntry& e) { return e.id == id; });
        const int v = versionOf(id, "profile.json");
        if (there) {
            TEST_ASSERT_EQUAL_MESSAGE(v, versionOf(id, "signals.json"), round.what.c_str());
            TEST_ASSERT_EQUAL_MESSAGE(v, versionOf(id, "mapping.json"), round.what.c_str());
            TEST_ASSERT_TRUE_MESSAGE(versionOf(id, "source.dbc") == v || v == 0, round.what.c_str());
            TEST_ASSERT_TRUE_MESSAGE(v == before || v == version, round.what.c_str());
            now[id] = v;
        } else {
            TEST_ASSERT_TRUE_MESSAGE(removing || before < 0, (round.what + ": lost").c_str());
            now.erase(id);
        }
        dash::ProfileRuntime runtime;
        bool fromSeed = false;
        TEST_ASSERT_TRUE_MESSAGE(profiles::loadActive({}, 64, runtime, fromSeed, err) && !fromSeed, (round.what + ": " + err).c_str());
    }
}

}  // namespace

void test_the_power_goes_at_any_moment() {
    int cuts = 0;
    for (unsigned seed = 0; seed < 400; ++seed) {
        Round round;
        live(seed, false, round);
        cuts += round.cuts;
    }
    TEST_ASSERT_GREATER_THAN(800, cuts);
}

// What a start could not finish is finished by the next one: the staged files stay until then.
void test_the_start_after_it_cannot_change_something() {
    for (unsigned seed = 0; seed < 800; ++seed) {
        Round round;
        live(seed, true, round);
    }
}

// A look at the storage can fail for a moment, or for a whole start (no memory, too many files open). That is no storage without
// profiles: nothing is made again or removed because of it, and the start after it has everything as it was.
void test_looks_that_fail_lose_no_profile() {
    for (const long looks : {1L, 2L, 5L, 100000L}) {
        for (long after = 0; after < 60; ++after) {
            board::storage = board::Storage{};
            std::string log, err;
            profiles::ensureSeeded(log);
            profiles::CommitResult result;
            for (const char* id : {"mine", "me442"}) {
                upload(id, 7);
                TEST_ASSERT_TRUE(profiles::commit(id, {std::begin(kFiles), std::end(kFiles)}, result, err));
            }
            TEST_ASSERT_TRUE(profiles::setActive("mine", err));
            const auto before = board::storage.files;
            const std::string what = std::to_string(looks) + " looks from number " + std::to_string(after) + " on";

            board::storage.blindAfter = after;
            board::storage.blindFor = looks;
            profiles::ensureSeeded(log);
            board::storage.blindAfter = -1;
            profiles::ensureSeeded(log);
            profiles::Index index;
            TEST_ASSERT_TRUE_MESSAGE(profiles::readIndex(index, err), what.c_str());
            TEST_ASSERT_EQUAL_STRING_MESSAGE("mine", index.active.c_str(), what.c_str());
            TEST_ASSERT_EQUAL_MESSAGE(3, index.profiles.size(), what.c_str());
            for (const char* id : {"mine", "me442"}) {
                for (const char* file : kFiles) {
                    const std::string path = profiles::filePath(id, file);
                    TEST_ASSERT_TRUE_MESSAGE(before.at(path) == board::storage.files[path], (what + ": " + path).c_str());
                }
            }
        }
    }
}

// The same at the start after the power went in the middle of a commit: the profile is the old one or the new one, also when what
// was left of the commit could not be read for a moment.
void test_a_commit_that_stopped_and_looks_that_fail() {
    int stopped = 0;
    for (long cut = 0; cut < 40; ++cut) {
        for (long after = 0; after < 40; ++after) {
            for (const long looks : {1L, 4L, 100000L}) {
                board::storage = board::Storage{};
                std::string log, err;
                profiles::ensureSeeded(log);
                profiles::CommitResult result;
                const std::string id = cut % 2 ? "mine" : "me442";
                upload(id, 1);
                TEST_ASSERT_TRUE(profiles::commit(id, {std::begin(kFiles), std::end(kFiles)}, result, err));
                upload(id, 2);
                board::storage.cutAfter = cut / 2;
                try {
                    profiles::commit(id, {std::begin(kFiles), std::end(kFiles)}, result, err);
                } catch (const board::PowerCut&) {
                    ++stopped;
                }
                board::storage.cutAfter = -1;
                board::storage.blindAfter = after;
                board::storage.blindFor = looks;
                profiles::ensureSeeded(log);
                board::storage.blindAfter = -1;
                profiles::ensureSeeded(log);
                const std::string what = id + ", cut at " + std::to_string(cut / 2) + ", " + std::to_string(looks) + " looks from number " + std::to_string(after) + " on";
                const int v = versionOf(id, "profile.json");
                TEST_ASSERT_TRUE_MESSAGE(v == 1 || v == 2, what.c_str());
                for (const char* file : kFiles) TEST_ASSERT_EQUAL_MESSAGE(v, versionOf(id, file), (what + ": " + file).c_str());
            }
        }
    }
    TEST_ASSERT_GREATER_THAN(1000, stopped);
}

// Without its list, and with one file of a built-in profile gone: that file comes back, and what the user changed in the others stays.
void test_a_list_that_is_made_again_keeps_changes() {
    std::string log, err;
    profiles::ensureSeeded(log);
    const std::string mapping = profiles::filePath("me442", "mapping.json"), signals = profiles::filePath("me442", "signals.json");
    const std::string signalsBefore = board::storage.files[signals];
    board::storage.files[mapping] = content("me442", "mapping.json", 5);
    board::storage.files.erase(signals);
    board::storage.files.erase("/profiles/index.json");
    profiles::ensureSeeded(log);
    TEST_ASSERT_EQUAL(5, versionOf("me442", "mapping.json"));
    TEST_ASSERT_TRUE(board::storage.files[signals] == signalsBefore);
}

// A look that fails once does not give the built-in copy instead of the user's own version.
void test_the_profile_in_use_is_tried_more_than_once() {
    std::string log, err;
    profiles::ensureSeeded(log);
    profiles::CommitResult result;
    upload("me442", 3);
    TEST_ASSERT_TRUE(profiles::commit("me442", {std::begin(kFiles), std::end(kFiles)}, result, err));
    TEST_ASSERT_TRUE(profiles::setActive("me442", err));
    for (long after = 0; after < 20; ++after) {
        board::storage.blindAfter = after;
        board::storage.blindFor = 1;
        dash::ProfileRuntime runtime;
        bool fromSeed = false;
        TEST_ASSERT_TRUE_MESSAGE(profiles::loadActive({}, 64, runtime, fromSeed, err), err.c_str());
        TEST_ASSERT_FALSE_MESSAGE(fromSeed, ("a look that failed: number " + std::to_string(after)).c_str());
        board::storage.blindAfter = -1;
    }
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_the_power_goes_at_any_moment);
    RUN_TEST(test_the_start_after_it_cannot_change_something);
    RUN_TEST(test_looks_that_fail_lose_no_profile);
    RUN_TEST(test_a_commit_that_stopped_and_looks_that_fail);
    RUN_TEST(test_a_list_that_is_made_again_keeps_changes);
    RUN_TEST(test_the_profile_in_use_is_tried_more_than_once);
    return UNITY_END();
}
