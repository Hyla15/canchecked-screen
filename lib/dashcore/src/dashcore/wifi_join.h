#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "wifi_config.h"

// Joining a home network or phone hotspot: which one of the saved networks, and when to try
// again. The radio itself is in src/net/wifi_manager.
namespace dash {

// A phone shows its hotspot to new devices only for a short time: often enough to be seen then.
constexpr uint32_t kJoinAgainMs = 20000;

// Every try makes the radio listen on other channels, which can interrupt a phone on the
// dashboard's own Wi-Fi. So only while no phone is on it, except for the tries somebody is
// waiting for (`asked`): the first after a start, a change or a lost connection.
bool mayJoinNow(uint32_t nowMs, uint32_t nextTryMs, unsigned phones, bool asked);

// A network the radio sees.
struct SeenNetwork {
    std::string ssid;
    int8_t rssi = 0;
};

// Which of `known` to join: the strongest one in `seen`. Not `failed` (the name of the one that
// did not work the last time, "" for none) while there is another. nullptr: none is in range.
const WifiNetwork* chooseNetwork(const std::vector<WifiNetwork>& known, const std::vector<SeenNetwork>& seen,
                                 const std::string& failed);

}  // namespace dash
