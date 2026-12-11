#pragma once

#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#include "dashcore/channels.h"
#include "dashcore/sim_ecu.h"
#include "dashcore/sim_frames.h"
#include "dashcore/sim_scenario.h"
#include "dashcore/sim_schedule.h"
#include "sim_can.h"
#include "sim_settings.h"

namespace sim {

// The simulator's state: which ECU it plays, on which bus, and its schedule. The transmit
// task calls tick() every millisecond; the console changes settings in between. Both go
// through one mutex. Every change that is kept is saved to NVS.
class Engine {
public:
    explicit Engine(SimCan& can) : can_(can) {}

    void begin(const Settings& s, uint32_t nowMs);
    void tick(uint32_t nowMs);

    // Console commands: false with the reason in `why` when refused.
    bool setEcu(const char* id, std::string& why);
    bool setBitrate(uint32_t bitrate, std::string& why);
    bool setPins(int tx, int rx, std::string& why);
    void setRunning(bool on);

    std::string statusText();
    std::string ecuList();

private:
    void startCanLocked();
    void useEcuLocked(uint8_t index, uint32_t nowMs);
    double busLoadLocked() const;

    SimCan& can_;
    std::mutex mu_;
    Settings settings_;
    const dash::sim::SimEcu* ecu_ = nullptr;
    dash::sim::FrameBuilder builder_;
    dash::sim::Schedule schedule_;
    std::vector<uint16_t> periods_;  // per message of the ECU
    dash::sim::Scenario scenario_ = dash::sim::Scenario::Drive;
    uint32_t scenarioStartMs_ = 0;
    std::string canProblem_;  // why CAN did not start, for status

    uint32_t rateSinceMs_ = 0;  // frames per second, counted over the last second
    uint32_t rateSent_ = 0;
    uint32_t rateAckErrors_ = 0;
    uint32_t framesPerSecond_ = 0;
    uint32_t ackErrorsPerSecond_ = 0;
};

}  // namespace sim
