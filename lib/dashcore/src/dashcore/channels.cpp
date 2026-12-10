#include "channels.h"

#include <cstring>

namespace dash {
namespace {

// Plausible ranges are generous on purpose: they exist to catch a wrong DBC or wrong
// scaling (900 °C coolant, 60 000 rpm idle), not to police a healthy engine.
const ChannelInfo kChannels[kChannelCount] = {
    {Channel::Rpm, "rpm", "RPM", "", Quantity::Speed, 0, 0.0f, 12000.0f},
    {Channel::Tps, "tps", "TPS", "%", Quantity::Percent, 0, -5.0f, 105.0f},
    {Channel::Map, "map", "MAP", "kPa", Quantity::Pressure, 0, 0.0f, 400.0f},
    {Channel::Clt, "clt", "CLT", "°C", Quantity::Temperature, 0, -40.0f, 150.0f},
    {Channel::Iat, "iat", "IAT", "°C", Quantity::Temperature, 0, -40.0f, 120.0f},
    {Channel::Afr, "afr", "AFR", "", Quantity::Afr, 1, 6.0f, 25.0f},
    {Channel::Lambda, "lambda", "Lambda", "λ", Quantity::Lambda, 2, 0.4f, 1.7f},
    {Channel::AfrTarget, "afr_target", "AFR tgt", "", Quantity::Afr, 1, 6.0f, 25.0f},
    {Channel::LambdaTarget, "lambda_target", "Lam tgt", "λ", Quantity::Lambda, 2, 0.4f, 1.7f},
    {Channel::Batt, "batt", "Batt", "V", Quantity::Voltage, 1, 6.0f, 18.0f},
    {Channel::IgnAdv, "ign_adv", "Ign", "°", Quantity::Angle, 1, -30.0f, 60.0f},
    {Channel::OilPress, "oil_press", "Oil P", "kPa", Quantity::Pressure, 0, 0.0f, 1200.0f},
    {Channel::OilTemp, "oil_temp", "Oil T", "°C", Quantity::Temperature, 0, -40.0f, 170.0f},
    {Channel::FuelPress, "fuel_press", "Fuel P", "kPa", Quantity::Pressure, 0, 0.0f, 1000.0f},
    {Channel::Egt1, "egt1", "EGT", "°C", Quantity::Temperature, 0, -40.0f, 1250.0f},
    {Channel::Gear, "gear", "Gear", "", Quantity::Count, 0, 0.0f, 8.0f},
    {Channel::Speed, "speed", "Speed", "km/h", Quantity::VehicleSpeed, 0, 0.0f, 300.0f},
    {Channel::ProtectionFlags, "protection_flags", "Prot", "", Quantity::Bitmask, 0, 0.0f, 65535.0f},
};

}  // namespace

const ChannelInfo& channelInfo(Channel ch) {
    size_t i = static_cast<size_t>(ch);
    return kChannels[i < kChannelCount ? i : 0];
}

bool channelFromId(const char* id, Channel& out) {
    if (id == nullptr) return false;
    for (const ChannelInfo& info : kChannels) {
        if (std::strcmp(info.id, id) == 0) {
            out = info.channel;
            return true;
        }
    }
    return false;
}

}  // namespace dash
