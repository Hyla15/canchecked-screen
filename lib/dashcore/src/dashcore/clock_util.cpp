#include "clock_util.h"

#include <cstdio>
#include <cstring>

namespace dash {

namespace {

bool bcd(uint8_t v, uint8_t mask, int& out) {
    v &= mask;
    const int hi = v >> 4, lo = v & 0x0F;
    if (hi > 9 || lo > 9) return false;
    out = hi * 10 + lo;
    return true;
}

uint8_t toBcd(int v) { return uint8_t(((v / 10) << 4) | (v % 10)); }

unsigned daysInMonth(int year, unsigned month) {
    static const unsigned kDays[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    const bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    return month == 2 && leap ? 29 : kDays[month - 1];
}

}  // namespace

// Howard Hinnant's algorithms (public domain), for any year.
int64_t daysFromCivil(int year, unsigned month, unsigned day) {
    const int64_t y = int64_t(year) - (month <= 2 ? 1 : 0);
    const int64_t era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = unsigned(y - era * 400);
    const unsigned doy = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + int64_t(doe) - 719468;
}

void civilFromDays(int64_t days, int& year, unsigned& month, unsigned& day) {
    days += 719468;
    const int64_t era = (days >= 0 ? days : days - 146096) / 146097;
    const unsigned doe = unsigned(days - era * 146097);
    const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const unsigned mp = (5 * doy + 2) / 153;
    day = doy - (153 * mp + 2) / 5 + 1;
    month = mp < 10 ? mp + 3 : mp - 9;
    year = int(int64_t(yoe) + era * 400 + (month <= 2 ? 1 : 0));
}

bool rtcDecode(const uint8_t regs[kRtcRegCount], int64_t& epochSeconds) {
    if (regs[0] & 0x80) return false;  // oscillator stopped: not valid
    int sec, min, hour, day, month, year;
    if (!bcd(regs[0], 0x7F, sec) || !bcd(regs[1], 0x7F, min) || !bcd(regs[2], 0x3F, hour) ||
        !bcd(regs[3], 0x3F, day) || !bcd(regs[5], 0x1F, month) || !bcd(regs[6], 0xFF, year)) {
        return false;
    }
    year += 2000;
    if (sec > 59 || min > 59 || hour > 23 || month < 1 || month > 12 || day < 1 ||
        unsigned(day) > daysInMonth(year, unsigned(month)) || year < kRtcMinYear) {
        return false;
    }
    epochSeconds = daysFromCivil(year, unsigned(month), unsigned(day)) * 86400 + hour * 3600 + min * 60 + sec;
    return true;
}

void rtcEncode(int64_t epochSeconds, uint8_t regs[kRtcRegCount]) {
    int64_t days = epochSeconds / 86400;
    int64_t rest = epochSeconds % 86400;
    if (rest < 0) {
        rest += 86400;
        --days;
    }
    int year;
    unsigned month, day;
    civilFromDays(days, year, month, day);
    if (year < 2000) year = 2000;
    if (year > 2099) year = 2099;
    const int64_t weekday = ((days % 7) + 7 + 4) % 7;  // 1970-01-01 was a Thursday (4)
    regs[0] = toBcd(int(rest % 60));  // OS flag cleared
    regs[1] = toBcd(int(rest / 60 % 60));
    regs[2] = toBcd(int(rest / 3600));
    regs[3] = toBcd(int(day));
    regs[4] = uint8_t(weekday);
    regs[5] = toBcd(int(month));
    regs[6] = toBcd(year - 2000);
}

void formatClock(int hour, int minute, int second, bool seconds, bool hour12, char* out, size_t len) {
    if (len == 0) return;
    const char* suffix = "";
    if (hour12) {
        suffix = hour < 12 ? " AM" : " PM";
        hour %= 12;
        if (hour == 0) hour = 12;
    }
    if (seconds) {
        snprintf(out, len, hour12 ? "%d:%02d:%02d%s" : "%02d:%02d:%02d%s", hour, minute, second, suffix);
    } else {
        snprintf(out, len, hour12 ? "%d:%02d%s" : "%02d:%02d%s", hour, minute, suffix);
    }
}

void clockUnknown(bool seconds, char* out, size_t len) {
    snprintf(out, len, "%s", seconds ? "--:--:--" : "--:--");
}

const char* clockSample(bool seconds, bool hour12) {
    if (hour12) return seconds ? "12:00:00 PM" : "12:00 PM";
    return seconds ? "00:00:00" : "00:00";
}

bool validTimeZone(const std::string& tz) {
    if (tz.empty() || tz.size() > 63) return false;
    for (char c : tz) {
        const bool ok = c != '\0' && ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                        std::strchr("<>+-:,./", c) != nullptr);
        if (!ok) return false;
    }
    return true;
}

}  // namespace dash
