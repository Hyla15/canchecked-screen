#pragma once

#include <cstddef>

namespace dash {

// Collects the characters typed on a serial console into lines: backspace takes one back,
// other control characters are ignored, and what does not fit in `N` is dropped. Used by the
// consoles of the dashboard and of the simulator.
template <size_t N>
class LineReader {
public:
    // The next character. The finished line at CR or LF (never an empty one; valid, and free to
    // be cut up, until the next call), otherwise nullptr.
    char* feed(int ch) {
        if (ch == '\r' || ch == '\n') {
            if (len_ == 0) return nullptr;
            line_[len_] = '\0';
            len_ = 0;
            return line_;
        }
        if (ch == 0x08 || ch == 0x7F) {
            if (len_ > 0) --len_;
        } else if (len_ < N - 1 && ch >= 0x20) {
            line_[len_++] = char(ch);
        }
        return nullptr;
    }

private:
    char line_[N];
    size_t len_ = 0;
};

}  // namespace dash
