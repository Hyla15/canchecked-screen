#include "json_number.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace dash {
namespace {

#ifndef DASH_JSON_NUMBER_STEPS
#define DASH_JSON_NUMBER_STEPS 2
#endif
constexpr int kSteps = DASH_JSON_NUMBER_STEPS;

// Fewest significant digits that read back as exactly `f`; the text is left in `buf`.
int shortestFloatText(float f, char* buf, size_t size) {
    for (int digits = 1; digits <= 9; ++digits) {
        std::snprintf(buf, size, "%.*g", digits, static_cast<double>(f));
        if (std::strtof(buf, nullptr) == f) return digits;
    }
    return 99;
}

}  // namespace

double jsonNumber(JsonVariantConst v, double fallback) {
    if (!v.is<double>()) return fallback;
    const double d = v.as<double>();
    if (v.is<long long>()) return d;  // integers are exact
    const float f = static_cast<float>(d);
    if (!std::isfinite(d) || static_cast<double>(f) != d) return d;  // stored as double

    // ArduinoJson's float parsing can be one or two steps off the correctly rounded float
    // (0.05 -> 0.049999997). Take the decimal with the fewest digits among the floats within
    // two steps. A number written with at most 6 significant digits is recovered exactly:
    // no other decimal that short lies that close to it.
    char best[32];
    char cand[32];
    int bestDigits = shortestFloatText(f, best, sizeof best);
    float lo = f;
    float hi = f;
    for (int step = 0; step < kSteps; ++step) {
        lo = std::nextafter(lo, -INFINITY);
        hi = std::nextafter(hi, INFINITY);
        for (float c : {lo, hi}) {
            int digits = shortestFloatText(c, cand, sizeof cand);
            if (digits < bestDigits) {
                bestDigits = digits;
                std::snprintf(best, sizeof best, "%s", cand);
            }
        }
    }
    return std::strtod(best, nullptr);
}

}  // namespace dash
