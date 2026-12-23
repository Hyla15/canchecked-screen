#include "wifi_join.h"

#include "ms_time.h"

namespace dash {

uint32_t joinAgainAfterMs(unsigned failures, bool inRange) {
    constexpr uint32_t kQuickMs[] = {500, 1500, 4000, 8000};
    if (!inRange || failures == 0 || failures > sizeof kQuickMs / sizeof kQuickMs[0]) return kJoinAgainMs;
    return kQuickMs[failures - 1];
}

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

}  // namespace dash
