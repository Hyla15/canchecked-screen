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

// How long to wait after `failures` tries in a row that did not work (1: the first). A router that still has the
// dashboard on its list from before a restart often refuses the first try, or a few, and takes the next one: so those come
// quickly, when the network is there (`inRange`). After that, and when it is not, every kJoinAgainMs.
uint32_t joinAgainAfterMs(unsigned failures, bool inRange);

// Every try makes the radio listen on other channels, which can interrupt a phone on the
// dashboard's own Wi-Fi. So only while no phone is on it, except for the tries somebody is
// waiting for (`asked`): the first after a start, a change or a lost connection.
bool mayJoinNow(uint32_t nowMs, uint32_t nextTryMs, unsigned phones, bool asked);

// The channel for the own Wi-Fi to start on, when the home network was on `last`: that one, but not one that some phones
// do not look at (12 and up).
constexpr uint8_t ownWifiChannel(unsigned last) { return last >= 1 && last <= 11 ? uint8_t(last) : 1; }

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
