#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>

#include "viewport.h"

namespace dash {

// Shares the work of one task with a helper on the other core. The task that has the work never waits for
// the helper to begin: what the helper has not begun, it does itself. So with a helper that is busy, or
// without one, everything takes longer and gives the same.
//
// Pieces that run at the same time may not write to the same memory, unless they write the same.
class SharedWork {
public:
    virtual ~SharedWork() = default;

    // Calls piece(i, by) once for every i from 0 to `count`, some of them on the other core, and returns when
    // all are done. `by`: 0 for this task, 1 for the helper, so that each can have memory of its own. When a
    // piece shares work itself, all of that is done where it is, with `by` 0.
    template <class F>
    void each(size_t count, const F& piece) {
        if (sharing_.load()) {
            for (size_t i = 0; i < count; ++i) piece(i, 0);
            return;
        }
        run(count, [](const void* f, size_t i, int by) { (*static_cast<const F*>(f))(i, by); }, &piece);
    }

    // Something that the helper can do while this task goes on, up to finish(): that waits for it, or does
    // it when the helper has not begun. One at a time.
    void start(void (*job)(void*), void* of);
    bool finished() const { return state_.load() == Job::Done; }  // finish() would not wait, nor do it
    void finish();

    // What the helper does each time that it is woken.
    void help();

protected:
    virtual void wake() = 0;

private:
    using Piece = void (*)(const void* f, size_t i, int by);
    enum class Job : uint8_t { None, Waits, Runs, Done };

    void run(size_t count, Piece piece, const void* f);
    void take(int by);

    // each(): the helper only looks at these while it is inside, and it stays out unless open_ is true.
    Piece piece_ = nullptr;
    const void* f_ = nullptr;
    size_t count_ = 0;
    std::atomic<size_t> next_{0};
    std::atomic<bool> open_{false};
    std::atomic<bool> inside_{false};
    std::atomic<bool> sharing_{false};  // each() is not done yet

    void (*job_)(void*) = nullptr;
    void* of_ = nullptr;
    std::atomic<Job> state_{Job::None};
};

// The same with a helper or without one (nullptr).
template <class F>
void eachPiece(SharedWork* with, size_t count, const F& piece) {
    if (with != nullptr && count > 1) return with->each(count, piece);
    for (size_t i = 0; i < count; ++i) piece(i, 0);
}

// An area in bands of whole rows, for work that takes as long as there are pixels: about `kBandPixels` each,
// and a small one at once, as waking the helper takes a while too.
constexpr int kBandPixels = 2000;
inline int bandRows(const Rect& area) { return std::max(1, (kBandPixels + area.w / 2) / std::max<int>(1, area.w)); }
template <class F>
void eachBand(SharedWork* with, const Rect& area, const F& band) {
    const int rows = bandRows(area);
    eachPiece(with, size_t((area.h + rows - 1) / rows), [&](size_t i, int) {
        const int y = area.y + int(i) * rows;
        band(Rect{area.x, int16_t(y), area.w, int16_t(std::min(rows, area.bottom() - y))});
    });
}

}  // namespace dash
