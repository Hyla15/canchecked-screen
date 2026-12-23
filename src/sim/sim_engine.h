#pragma once

#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#include "dashcore/bus_errors.h"
#include "dashcore/channels.h"
#include "dashcore/sim_ecu.h"
#include "dashcore/sim_frames.h"
#include "dashcore/sim_scenario.h"
#include "dashcore/sim_schedule.h"
#include "sim_can.h"
#include "sim_settings.h"

namespace sim {

// The simulator's state: which ECU it plays, in which scenario, on which bus, with which
// faults. The transmit task calls tick() every millisecond; the console and the BOOT button
// change things in between. Both go through one mutex. Every change that is kept is saved to
// NVS.
class Engine {
public:
    enum class Led : uint8_t { Off, Blink, On };

    explicit Engine(SimCan& can) : can_(can) {}

    void begin(const Settings& s, uint32_t nowMs);
    void tick(uint32_t nowMs);

    // Console commands: false with the reason in `why` when refused.
    bool setEcu(const char* id, std::string& why);
    bool setScenario(const char* name, std::string& why);
    const char* nextScenario();  // the BOOT button; returns the new scenario's name
    bool setFixed(const char* channel, const char* value, std::string& why);
    bool setRate(const char* id, const char* hz, std::string& why);
    bool skip(const char* id, std::string& why);  // an ID, or "none"
    void setNoise(bool on);
    bool setBitrate(uint32_t bitrate, std::string& why);
    void setNeedAck(bool on);
    void setResend(bool on);
    // Disturbs the bus for `ms`, as a bad contact does: pulses of random length, no frames. False: not possible.
    bool jam(uint32_t ms, std::string& why);
    // `ids` other IDs (0: none), together `perSecond` frames a second or as many as fit on the bus. Until a restart.
    bool setCrowd(uint32_t ids, uint32_t perSecond, std::string& why);
    bool setPins(int tx, int rx, std::string& why);
    bool setLedPin(int pin, std::string& why);  // -1: off
    void setRunning(bool on);

    std::string statusText();
    std::string errorsText();  // every bus error by its code
    void clearErrors();
    std::string valuesText();
    std::string ratesText();
    static std::string ecuList();
    static std::string scenarioList();

    Led led(uint32_t nowMs);
    int ledPin();

private:
    void startCanLocked();
    void useEcuLocked(uint8_t index, uint32_t nowMs);
    void startScenarioLocked(dash::sim::Scenario s);
    void updateSkipLocked();
    void sendCrowdLocked(uint32_t nowMs);
    int findMessageLocked(const char* text, std::string& why) const;
    double busLoadLocked() const;

    SimCan& can_;
    std::mutex mu_;
    Settings settings_;
    const dash::sim::SimEcu* ecu_ = nullptr;
    dash::sim::FrameBuilder builder_;
    dash::sim::Schedule schedule_;
    std::vector<uint16_t> periods_;  // per message of the ECU; `rate` changes them
    std::vector<bool> skipped_;      // per message of the ECU, from settings_.skip
    dash::sim::Scenario scenario_ = dash::sim::Scenario::Drive;
    uint32_t scenarioStartMs_ = 0;
    double fixed_[dash::kChannelCount];  // `set` values; NaN = not set
    std::string canProblem_;             // why CAN did not start, for status

    // Noise: a few IDs that are not in the ECU's DBC, at 5 Hz each.
    std::vector<PackedId> noiseIds_;
    dash::sim::Schedule noiseSchedule_;
    uint32_t noiseCount_ = 0;
    std::vector<PackedId> crowd_;
    uint32_t crowdPerSecond_ = 0;
    uint32_t crowdDue_ = 0;    // thousandths of a frame
    uint32_t crowdCount_ = 0;
    uint32_t crowdMs_ = 0;

    uint32_t rateSinceMs_ = 0;  // frames per second, counted over the last second
    uint32_t rateSent_ = 0;
    uint32_t rateAckErrors_ = 0;
    uint32_t rateBusErrors_ = 0;
    uint32_t framesPerSecond_ = 0;
    uint32_t ackErrorsPerSecond_ = 0;
    uint32_t busErrorsPerSecond_ = 0;
    dash::MinuteRate minuteFailed_;  // frames sent and failed in the last minute
    dash::MinuteRate minuteErrors_;  // frames sent and bus errors in the last minute
};

}  // namespace sim
