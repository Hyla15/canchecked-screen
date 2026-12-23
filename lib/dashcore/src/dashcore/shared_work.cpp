#include "shared_work.h"

namespace dash {

void SharedWork::take(int by) {
    for (size_t i; (i = next_.fetch_add(1)) < count_;) piece_(f_, i, by);
}

void SharedWork::run(size_t count, Piece piece, const void* f) {
    piece_ = piece;
    f_ = f;
    count_ = count;
    next_.store(0);
    sharing_.store(true);
    open_.store(true);
    wake();
    take(0);
    open_.store(false);
    while (inside_.load()) {}  // with its last piece
    sharing_.store(false);
}

void SharedWork::start(void (*job)(void*), void* of) {
    job_ = job;
    of_ = of;
    state_.store(Job::Waits);
    wake();
}

void SharedWork::finish() {
    Job waits = Job::Waits;
    if (state_.compare_exchange_strong(waits, Job::Runs)) job_(of_);
    else while (state_.load() == Job::Runs) {}
    state_.store(Job::None);
}

void SharedWork::help() {
    Job waits = Job::Waits;
    if (state_.compare_exchange_strong(waits, Job::Runs)) {
        job_(of_);
        state_.store(Job::Done);
    }
    // First inside, then the look whether it is open: the other task closes it first, and then looks whether
    // anybody is inside.
    inside_.store(true);
    if (open_.load()) take(1);
    inside_.store(false);
}

}  // namespace dash
