#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

// Time helpers without hardware: the PCF85063 RTC registers, calendar arithmetic, the text
// of the clock on the screen and a check of the time zone the web page sends.

namespace dash {

// PCF85063 registers 0x04..0x0A: seconds, minutes, hours, days, weekdays, months, years,
// in BCD, 24-hour mode. Bit 7 of the seconds (OS) is set when the oscillator stopped, for
// example after a power loss without a backup battery: the time is then not valid.
// The firmware keeps the RTC in UTC.
constexpr size_t kRtcRegCount = 7;
constexpr int kRtcMinYear = 2025;  // an RTC time before this was never set

// Days since 1970-01-01 for a date of the proleptic Gregorian calendar, and back.
int64_t daysFromCivil(int year, unsigned month, unsigned day);
void civilFromDays(int64_t days, int& year, unsigned& month, unsigned& day);

// False when the registers do not hold a valid time (OS flag, bad BCD, out of range, or
// before kRtcMinYear).
bool rtcDecode(const uint8_t regs[kRtcRegCount], int64_t& epochSeconds);
// For years 2000..2099; the OS flag is cleared.
void rtcEncode(int64_t epochSeconds, uint8_t regs[kRtcRegCount]);

// "14:05", "14:05:09", "2:05 PM" or "2:05:09 PM".
void formatClock(int hour, int minute, int second, bool seconds, bool hour12, char* out, size_t len);
// What the clock shows while the time is not known: "--:--" or "--:--:--".
void clockUnknown(bool seconds, char* out, size_t len);
// The widest text the clock can show, to size its font.
const char* clockSample(bool seconds, bool hour12);

// A POSIX TZ string such as "CET-1CEST,M3.5.0,M10.5.0/3", as the web page makes it from the
// phone's time zone: 1..63 characters of letters, digits and <>+-:,./ only.
bool validTimeZone(const std::string& tz);

}  // namespace dash
