#include "upload_room.h"

#include <algorithm>

namespace dash {

size_t PieceRoom::before(size_t n) {
    const size_t left = std::max(left_, n);
    left_ = left - n;
    if (n <= sure_) {
        sure_ -= n;
        return 0;
    }
    const size_t step = std::max(n, std::min(kStep, left));
    sure_ = step - n;
    return step + spare_;
}

std::string logsGoneText(const std::vector<uint32_t>& gone) {
    if (gone.empty()) return "";
    if (gone.size() == 1) return "Log " + std::to_string(gone[0]) + " was removed to make room.";
    if (gone.size() > 5) return std::to_string(gone.size()) + " logs were removed to make room.";
    std::string text = "Logs ";
    for (size_t i = 0; i < gone.size(); ++i) {
        if (i > 0) text += i + 1 == gone.size() ? " and " : ", ";
        text += std::to_string(gone[i]);
    }
    return text + " were removed to make room.";
}

std::string joined(const std::string& a, const std::string& b) { return a.empty() || b.empty() ? a + b : a + " " + b; }

std::string brokenUploadText(const std::string& why, const std::vector<uint32_t>& gone) {
    if (gone.empty()) return why + " Nothing was changed; try again.";
    return joined(why, logsGoneText(gone)) + " Nothing else was changed; try again.";
}

}  // namespace dash
