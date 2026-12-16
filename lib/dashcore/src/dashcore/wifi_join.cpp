#include "wifi_join.h"

#include "ms_time.h"
#include "text_util.h"

namespace dash {
namespace {

// Short enough for the strip; nullptr for what is not worth one.
const char* onScreen(JoinProblem why) {
    switch (why) {
        case JoinProblem::NotFound: return "Network not found";
        case JoinProblem::Login: return nullptr;
        case JoinProblem::Password: return "Check the password";
        case JoinProblem::NoAnswer: return "No answer";
        case JoinProblem::SameAddresses: return "Also uses 192.168.4.x";
        case JoinProblem::Other: return "Could not connect";
    }
    return nullptr;
}

}  // namespace

bool mayJoinNow(uint32_t nowMs, uint32_t nextTryMs, unsigned phones, bool asked) {
    return msReached(nowMs, nextTryMs) && (phones == 0 || asked);
}

const WifiNetwork* chooseNetwork(const std::vector<WifiNetwork>& known, const std::vector<SeenNetwork>& seen,
                                 const std::string& failed) {
    const WifiNetwork* best = nullptr;
    const WifiNetwork* again = nullptr;
    int bestRssi = 0;
    for (const WifiNetwork& n : known) {
        for (const SeenNetwork& s : seen) {
            if (s.ssid != n.ssid) continue;
            if (n.ssid == failed) {
                again = &n;
            } else if (best == nullptr || s.rssi > bestRssi) {
                best = &n;
                bestRssi = s.rssi;
            }
        }
    }
    return best != nullptr ? best : again;
}

void JoinNotice::restart() {
    shown_ = false;
    said_ = 0;
}

void JoinNotice::joined(const std::string& ssid, const std::string& ip, uint32_t nowMs) {
    show("http://" + ip + "/", ssid, false, nowMs);
    said_ = ~0u;
}

void JoinNotice::failed(const std::string& ssid, JoinProblem why, uint32_t nowMs) {
    const uint32_t bit = 1u << unsigned(why);
    const char* text = onScreen(why);
    if (text == nullptr || (said_ & bit) != 0) return;
    said_ |= bit;
    show(text, ssid, true, nowMs);
}

void JoinNotice::show(const std::string& top, const std::string& ssid, bool problem, uint32_t nowMs) {
    shown_ = true;
    sinceMs_ = nowMs;
    top_ = top;
    bottom_ = asciiText(ssid);
    problem_ = problem;
}

bool JoinNotice::visible(uint32_t nowMs) const { return shown_ && !msElapsed(nowMs, sinceMs_, kShowMs); }

}  // namespace dash
