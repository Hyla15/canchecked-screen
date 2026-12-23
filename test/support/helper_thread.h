#pragma once

#include <condition_variable>
#include <mutex>
#include <thread>

#include "dashcore/shared_work.h"

// The other core, as a thread: sleeps until it is woken, as the task on the dashboard does.
class HelperThread : public dash::SharedWork {
public:
    HelperThread() : thread_([this] { run(); }) {}
    ~HelperThread() override {
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            stop_ = true;
        }
        woken_.notify_one();
        thread_.join();
    }

private:
    void wake() override {
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            due_ = true;
        }
        woken_.notify_one();
    }
    void run() {
        for (;;) {
            {
                std::unique_lock<std::mutex> lock(mutex_);
                woken_.wait(lock, [this] { return due_ || stop_; });
                if (stop_) return;
                due_ = false;
            }
            help();
        }
    }

    std::mutex mutex_;
    std::condition_variable woken_;
    bool due_ = false, stop_ = false;
    std::thread thread_;
};
