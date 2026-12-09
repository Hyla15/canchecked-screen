#include "units.h"

#include <cctype>
#include <cmath>

namespace dash {
namespace {

struct UnitAlias {
    const char* from;  // lower case, single spaces
    const char* to;
};

const UnitAlias kAliases[] = {
    {"deg c", "°C"}, {"degc", "°C"}, {"°c", "°C"}, {"c", "°C"},       {"celsius", "°C"},
    {"deg f", "°F"}, {"degf", "°F"}, {"°f", "°F"}, {"deg", "°"},      {"degree", "°"},
    {"degrees", "°"}, {"kph", "km/h"}, {"kmh", "km/h"}, {"km/h", "km/h"}, {"mph", "mph"},
    {"pct", "%"},    {"percent", "%"}, {"volt", "V"}, {"volts", "V"}, {"v", "V"},
    {"kpa", "kPa"},  {"psi", "psi"}, {"bar", "bar"}, {"rpm", "rpm"},  {"ms", "ms"},
    {"lambda", "λ"},
};

std::string normalizeKey(const std::string& s) {
    std::string out;
    bool space = false;
    for (char c : s) {
        if (c == ' ' || c == '\t') {
            space = !out.empty();
            continue;
        }
        if (space) out.push_back(' ');
        space = false;
        unsigned char u = static_cast<unsigned char>(c);
        out.push_back(u < 0x80 ? static_cast<char>(std::tolower(u)) : c);
    }
    return out;
}

std::string trim(const std::string& s) {
    size_t b = s.find_first_not_of(" \t");
    if (b == std::string::npos) return std::string();
    size_t e = s.find_last_not_of(" \t");
    return s.substr(b, e - b + 1);
}

}  // namespace

std::string displayUnit(const std::string& dbcUnit) {
    std::string key = normalizeKey(dbcUnit);
    for (const UnitAlias& a : kAliases) {
        if (key == a.from) return a.to;
    }
    return trim(dbcUnit);
}

uint8_t decimalsForFactor(double factor) {
    double f = std::fabs(factor);
    if (f == 0.0) return 0;
    for (uint8_t d = 0; d < 3; ++d) {
        double scaled = f * std::pow(10.0, d);
        if (std::fabs(scaled - std::round(scaled)) < 1e-9) return d;
    }
    return 3;
}

}  // namespace dash
