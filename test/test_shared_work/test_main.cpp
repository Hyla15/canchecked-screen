// Work that two cores share (dashcore/shared_work.h): every piece is done once, by one of them, and all of it
// is done when each() or finish() returns, whether the helper is quick, late or never comes.

#include <unity.h>

#include <atomic>
#include <chrono>
#include <vector>

#include "../support/helper_thread.h"

using namespace dash;

void setUp() {}
void tearDown() {}

namespace {

// A helper that never comes.
class NoHelp : public SharedWork {
    void wake() override {}
};

// One that has done its part before each() has begun with its own.
class AtOnce : public SharedWork {
    void wake() override { help(); }
};

// Counts how often each piece was done, and by whom.
void checkEach(SharedWork* with, size_t count, int (&by)[2]) {
    std::vector<int> times(count, 0);  // no lock: a piece has its own
    std::atomic<int> done[2]{{0}, {0}};
    eachPiece(with, count, [&](size_t i, int who) {
        ++times[i];
        done[who].fetch_add(1);
    });
    for (size_t i = 0; i < count; ++i) TEST_ASSERT_EQUAL(1, times[i]);
    for (int i = 0; i < 2; ++i) by[i] += done[i].load();
}

}  // namespace

void test_every_piece_once() {
    NoHelp never;
    AtOnce first;
    HelperThread thread;
    for (SharedWork* with : {static_cast<SharedWork*>(nullptr), static_cast<SharedWork*>(&never), static_cast<SharedWork*>(&first),
                             static_cast<SharedWork*>(&thread)}) {
        int by[2] = {};
        int total = 0;
        for (int round = 0; round < 3000; ++round) {
            const size_t count = size_t(round % 9);
            checkEach(with, count, by);
            total += int(count);
        }
        TEST_ASSERT_EQUAL(total, by[0] + by[1]);
        if (with == nullptr || with == &never) TEST_ASSERT_EQUAL(0, by[1]);
        if (with == &first) TEST_ASSERT_TRUE(by[1] > by[0]);  // all but the single ones, which wake nobody
    }
}

void test_a_job_is_done_when_it_is_asked_for() {
    NoHelp never;
    AtOnce first;
    HelperThread thread;
    for (SharedWork* with : {static_cast<SharedWork*>(&never), static_cast<SharedWork*>(&first), static_cast<SharedWork*>(&thread)}) {
        for (int round = 0; round < 2000; ++round) {
            int done = 0;  // no lock: finish() waits for it
            with->start([](void* n) { ++*static_cast<int*>(n); }, &done);
            // Meanwhile other work is shared, before the helper has the job or while it is busy with it.
            int by[2] = {};
            if (round % 2) checkEach(with, 6, by);
            with->finish();
            TEST_ASSERT_EQUAL(1, done);
        }
        with->finish();  // nothing was started: nothing happens
    }
}

// What was written by the helper is there after each().
void test_it_waits_for_the_last_piece() {
    HelperThread thread;
    for (int round = 0; round < 40; ++round) {
        int slow[2] = {};
        thread.each(2, [&](size_t i, int) {
            const auto until = std::chrono::steady_clock::now() + std::chrono::microseconds(i == 0 ? 50 : 500);
            while (std::chrono::steady_clock::now() < until) {}
            slow[i] = 7;
        });
        TEST_ASSERT_EQUAL(7, slow[0]);
        TEST_ASSERT_EQUAL(7, slow[1]);
    }
}

// A piece that shares work again does all of that itself.
void test_a_piece_of_a_piece() {
    AtOnce first;
    HelperThread thread;
    for (SharedWork* with : {static_cast<SharedWork*>(&first), static_cast<SharedWork*>(&thread)}) {
        for (int round = 0; round < 1000; ++round) {
            int times[5][7] = {};
            with->each(5, [&](size_t i, int) {
                with->each(7, [&, i](size_t j, int by) {
                    TEST_ASSERT_EQUAL(0, by);
                    ++times[i][j];
                });
            });
            for (const auto& row : times) {
                for (const int n : row) TEST_ASSERT_EQUAL(1, n);
            }
        }
    }
}

void test_bands_cover_an_area_once() {
    for (const Rect& area : {Rect{0, 0, 466, 466}, Rect{10, 20, 466, 16}, Rect{3, 5, 1, 300}, Rect{0, 7, 8, 8}, Rect{4, 4, 0, 10}, Rect{4, 4, 10, 0}}) {
        int y = area.y, bands = 0;
        eachBand(nullptr, area, [&](const Rect& band) {
            TEST_ASSERT_EQUAL(area.x, band.x);
            TEST_ASSERT_EQUAL(area.w, band.w);
            TEST_ASSERT_EQUAL(y, band.y);
            TEST_ASSERT_TRUE(band.h > 0);
            y = band.bottom();
            ++bands;
        });
        TEST_ASSERT_EQUAL(area.bottom(), y);
        if (size_t(area.w) * area.h <= size_t(kBandPixels)) TEST_ASSERT_TRUE(bands <= 1);
    }
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_every_piece_once);
    RUN_TEST(test_a_job_is_done_when_it_is_asked_for);
    RUN_TEST(test_it_waits_for_the_last_piece);
    RUN_TEST(test_a_piece_of_a_piece);
    RUN_TEST(test_bands_cover_an_area_once);
    return UNITY_END();
}
