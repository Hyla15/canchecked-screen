#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "wifi_config.h"

// Joining a home network or phone hotspot: which one of the saved networks, when to try again,
// and what the screen says about it. The radio itself is in src/net/wifi_manager.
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

enum class JoinProblem : uint8_t {
    NotFound,
    Login,          // did not finish: may work the next time
    Password,       // refused again
    NoAnswer,
    SameAddresses,  // the network uses 192.168.4.x, as the dashboard's own Wi-Fi
    Other,
};

// The strip on the screen about the network: for 30 s its name and the address of the page
// after joining, as nobody can know that address, or why joining did not work. Each reason shows
// once, and none after the dashboard has been on a network: a car that drives away from home
// does not need to hear that it is gone.
class JoinNotice {
public:
    static constexpr uint32_t kShowMs = 30000;

    // After a start, or when somebody changed the networks: reasons show again.
    void restart();
    void joined(const std::string& ssid, const std::string& ip, uint32_t nowMs);
    void failed(const std::string& ssid, JoinProblem why, uint32_t nowMs);
    void lost() { shown_ = false; }

    // Whether there is something to show now; then top(), bottom() and problem() say what.
    bool visible(uint32_t nowMs) const;
    const std::string& top() const { return top_; }
    const std::string& bottom() const { return bottom_; }
    bool problem() const { return problem_; }

private:
    void show(const std::string& top, const std::string& ssid, bool problem, uint32_t nowMs);

    bool shown_ = false;
    uint32_t sinceMs_ = 0;
    uint32_t said_ = 0;  // a bit per JoinProblem
    bool problem_ = false;
    std::string top_;
    std::string bottom_;
};

}  // namespace dash
