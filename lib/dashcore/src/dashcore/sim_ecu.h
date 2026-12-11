#pragma once

#include <cstdint>

#include "channels.h"
#include "decoder.h"

// The ECUs the bench simulator plays (docs/simulator.md): their messages and what each
// signal carries. tools/make_sim_ecus.mjs generates the tables from the DBCs in
// test/fixtures into src/sim/generated/sim_ecus.h. Only the simulator uses this.
namespace dash {
namespace sim {

enum class SignalKind : uint8_t {
    Wave,         // on no channel: a slow wave inside its DBC range
    Channel,      // carries a dashboard channel: gets the scenario's value
    Counter,      // named like a counter (count, counter, alive): one up per frame
    Multiplexor,  // the multiplexer switch: always 0 (only page 0 is sent)
};

struct SimSignal {
    const char* name;
    SignalLayout layout;
    SignalKind kind;
    Channel channel;     // the channel of a SignalKind::Channel signal; Channel::Count for others
    double scale;        // unit conversion: dashboard value = DBC value * scale + convOffset
    double convOffset;
    double min;          // the DBC's range; both 0 when it gives none
    double max;
    uint64_t flagBits;   // bits the DBC names (bit-mask signals such as EPS_Ev_Msk); 0 for others
};

struct SimMessage {
    const char* name;
    uint32_t id;
    bool ext;
    uint8_t dlc;
    uint16_t periodMs;
    uint16_t firstSignal;  // index into SimEcu::signals
    uint16_t signalCount;
};

struct SimEcu {
    const char* id;    // name for the console: me442, emu, haltech
    const char* name;
    const char* dbc;   // file in test/fixtures it comes from
    const SimMessage* messages;
    uint16_t messageCount;
    const SimSignal* signals;
    uint16_t signalCount;
};

}  // namespace sim
}  // namespace dash
