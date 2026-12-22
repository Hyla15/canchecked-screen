#pragma once

#include <cstdint>

#include "channels.h"
#include "units.h"

// The units a person can choose for what they see (display.json "units" for the whole
// dashboard, "showIn" per value). Inside, everything stays in the channel's own unit (°C, kPa,
// km/h): decoding, the alerts and every number in display.json. So another unit never changes
// when an alert goes off. web/js/profile/units.js has the same list;
// test/fixtures/shown_units.json has examples that both are tested with.

namespace dash {

enum class ShownUnit : uint8_t {
    Own,  // no choice: the unit of the channel
    DegC,
    DegF,
    KPa,
    Bar,
    Psi,
    Kmh,
    Mph,
};

struct ShownUnitInfo {
    ShownUnit unit;
    const char* name;  // in display.json
    const char* text;  // on the screen
    Quantity quantity;
    uint8_t decimals;
    Conversion shown;  // from the channel's own unit
};

// nullptr for Own.
const ShownUnitInfo* shownUnitInfo(ShownUnit u);
const char* shownUnitName(ShownUnit u);  // "" for Own
bool shownUnitFromName(const char* name, ShownUnit& out);

// The same unit for the difference of two values: 10 °C more is 18 °F more, not 50.
ShownUnitInfo forDifference(const ShownUnitInfo& u);

// How many decimals a channel has in `u`: those of the unit, and for the MAP in bar one more.
uint8_t shownDecimals(Channel ch, const ShownUnitInfo& u);

// A number of display.json as a person typed it: converted, and without the small errors of a
// float (230 °F is 110 °C, and has to come back as 230).
double shownNumber(const ShownUnitInfo& u, double stored);

// The units for the whole dashboard (display.json "units"), one per kind of value.
struct UnitChoice {
    ShownUnit temperature = ShownUnit::Own;
    ShownUnit pressure = ShownUnit::Own;
    ShownUnit speed = ShownUnit::Own;

    ShownUnit of(Quantity q) const;
    bool operator==(const UnitChoice& o) const {
        return temperature == o.temperature && pressure == o.pressure && speed == o.speed;
    }
};

}  // namespace dash
