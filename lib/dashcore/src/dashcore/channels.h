#pragma once

#include <cstddef>
#include <cstdint>

namespace dash {

// Logical channels: the rest of the firmware (layouts, alerts) works with these and knows
// nothing about CAN IDs or bytes, so switching ECU keeps layouts and alerts working.
enum class Channel : uint8_t {
    Rpm,
    Tps,
    Map,
    Clt,
    Iat,
    Afr,
    Lambda,
    AfrTarget,
    LambdaTarget,
    Batt,
    IgnAdv,
    OilPress,
    OilTemp,
    FuelPress,
    Egt1,
    Gear,
    Speed,
    ProtectionFlags,
    Count
};

// Kind of quantity, used for unit checks and conversions during automatic mapping.
enum class Quantity : uint8_t {
    Speed,        // rotational speed (rpm)
    Percent,
    Pressure,     // kPa
    Temperature,  // degC
    Afr,
    Lambda,
    Voltage,
    Angle,        // degrees
    Count,        // dimensionless count (gear)
    VehicleSpeed, // km/h
    Bitmask,
};

struct ChannelInfo {
    Channel channel;
    const char* id;        // stable identifier used in JSON ("rpm", "clt", ...)
    const char* label;     // short label for the screen
    const char* unit;      // display unit, UTF-8 ("°C", "kPa", ...); empty for none
    Quantity quantity;
    uint8_t decimals;      // default number of decimals on screen
    float plausibleMin;    // values outside this range trigger a plausibility warning
    float plausibleMax;
};

constexpr size_t kChannelCount = static_cast<size_t>(Channel::Count);

const ChannelInfo& channelInfo(Channel ch);

// Looks up a channel by its JSON id. Returns false if unknown.
bool channelFromId(const char* id, Channel& out);

}  // namespace dash
