#include "shown_unit.h"

#include <cmath>

#include "text_util.h"

namespace dash {
namespace {

constexpr double kKpaPerPsi = 6.894757293168;
constexpr double kKmPerMile = 1.609344;

// In the order of ShownUnit, without Own.
const ShownUnitInfo kUnits[] = {
    {ShownUnit::DegC, "degC", "°C", Quantity::Temperature, 0, {}},
    {ShownUnit::DegF, "degF", "°F", Quantity::Temperature, 0, {1.8, 32.0}},
    {ShownUnit::KPa, "kPa", "kPa", Quantity::Pressure, 0, {}},
    {ShownUnit::Bar, "bar", "bar", Quantity::Pressure, 1, {0.01, 0.0}},
    {ShownUnit::Psi, "psi", "psi", Quantity::Pressure, 0, {1.0 / kKpaPerPsi, 0.0}},
    {ShownUnit::Kmh, "km/h", "km/h", Quantity::VehicleSpeed, 0, {}},
    {ShownUnit::Mph, "mph", "mph", Quantity::VehicleSpeed, 0, {1.0 / kKmPerMile, 0.0}},
};
constexpr size_t kUnitCount = sizeof kUnits / sizeof kUnits[0];

}  // namespace

const ShownUnitInfo* shownUnitInfo(ShownUnit u) {
    const size_t i = size_t(u);
    return i >= 1 && i <= kUnitCount ? &kUnits[i - 1] : nullptr;
}

const char* shownUnitName(ShownUnit u) {
    const ShownUnitInfo* info = shownUnitInfo(u);
    return info != nullptr ? info->name : "";
}

bool shownUnitFromName(const char* name, ShownUnit& out) {
    return enumFromName(name, shownUnitName, 1, kUnitCount + 1, out);
}

ShownUnitInfo forDifference(const ShownUnitInfo& u) {
    ShownUnitInfo out = u;
    out.shown.offset = 0;
    return out;
}

uint8_t shownDecimals(Channel ch, const ShownUnitInfo& u) {
    return uint8_t(u.decimals + (ch == Channel::Map && u.unit == ShownUnit::Bar ? 1 : 0));
}

double shownNumber(const ShownUnitInfo& u, double stored) {
    constexpr int kDigits = 6;  // a float has seven
    constexpr double kDecimals = 4;
    const double v = u.shown.apply(stored);
    if (v == 0 || !std::isfinite(v)) return v;
    const double k = std::pow(10.0, std::fmin(kDecimals, kDigits - 1 - std::floor(std::log10(std::fabs(v)))));
    return std::round(v * k) / k + 0.0;  // 0 °F is -17.78 °C: what is left of it is no number, nor "-0"
}

ShownUnit UnitChoice::of(Quantity q) const {
    switch (q) {
        case Quantity::Temperature: return temperature;
        case Quantity::Pressure: return pressure;
        case Quantity::VehicleSpeed: return speed;
        default: return ShownUnit::Own;
    }
}

}  // namespace dash
