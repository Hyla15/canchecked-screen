#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// What an upload costs the logs, which make way for it: nothing while it can still go wrong, no more than it needs, and
// never without saying so.
namespace dash {

// A file that goes to the storage while it arrives (one of a profile): how much has to be free before each piece. In
// steps, so that an upload that breaks off made room for what came, and not for all of it.
class PieceRoom {
public:
    static constexpr size_t kStep = 64 * 1024;

    // `total`: bytes of the file; `free`: of the storage now; `spare`: what stays free.
    PieceRoom(size_t total, size_t free, size_t spare) : left_(total), sure_(free > spare ? free - spare : 0), spare_(spare) {}

    // Before `n` more bytes are written: how many have to be free for that. 0: they are, as was seen before.
    size_t before(size_t n);

private:
    size_t left_;   // of the file
    size_t sure_;   // that can be written without asking again
    size_t spare_;
};

// "Log 3 was removed to make room."; "" when none was.
std::string logsGoneText(const std::vector<uint32_t>& gone);

// Two sentences, of which either can be empty.
std::string joined(const std::string& a, const std::string& b);

// What the user reads of an upload that did not work, after `why`: that nothing was changed, or which logs it cost.
std::string brokenUploadText(const std::string& why, const std::vector<uint32_t>& gone);

}  // namespace dash
