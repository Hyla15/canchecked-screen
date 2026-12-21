#pragma once

#include <cstdint>
#include <ctime>
#include <string>

#include "config/device_config.h"

// The time of day for the clock on the screen. Sources, best first:
//  - internet (SNTP), while the dashboard is connected to a network on the Network tab;
//  - the phone: the web page sends its time and time zone whenever it connects;
//  - the RTC chip (PCF85063 on the board's I2C bus), read at start-up. It keeps the time
//    while the power is off only with a cell on the board's RTC battery header.
// Whenever the time is set, it is written to the RTC (in UTC). The time zone comes from
// the phone and is saved in device.json.
//
// Threads: begin() runs before the tasks start and starts the I2C bus; loop() in the net task,
// which shares the bus with the touch task (input/touch_panel.h; Wire locks each transfer);
// localNow() only in the display task (the only one that touches TZ); the rest from any task.
namespace wallclock {

enum class Source : uint8_t { None, Rtc, Phone, Internet };
const char* sourceName(Source s);

void begin(const DeviceConfig& cfg);
void loop(uint32_t nowMs, bool internet);

// The time is known.
bool valid();
// Local time now; false while the time is not known. Display task only.
bool localNow(struct tm& out);

// The phone's clock (ms since 1970, UTC) and time zone (POSIX TZ and its name). The time is
// taken unless the internet set it less than a day ago; a difference under a second is
// left alone. Returns false (with `err`) for nonsense.
bool setFromPhone(int64_t epochMs, const std::string& tz, const std::string& zone, std::string& err);

struct Status {
    bool valid = false;
    Source source = Source::None;
    int64_t epochMs = 0;      // now, UTC; 0 while unknown
    uint32_t setAgoS = 0;     // since the source last set it
    std::string tz;
    std::string zone;
    bool rtcFound = false;    // the RTC chip answers on I2C
    bool rtcKept = false;     // it still had the time at start-up
};
Status status();

}  // namespace wallclock
