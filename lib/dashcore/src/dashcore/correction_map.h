#pragma once

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "value_catalog.h"

// The correction map: a grid over two values (the RPM and the throttle, say) that remembers for each cell
// what the mixture was there, and how far that was from what it should be. The numbers say by how much the
// fuel in the ECU's own table should change: 1.05 is 5 % more. The dashboard only watches; nothing goes to
// the ECU. How it looks is in map_panel.h, its file in map_file.h, and how the settings are stored in
// docs/profile-schema.md ("map").
//
// The web page makes the same map from a log with web/js/model/correction_map.js, by the same rules:
// test/fixtures/correction_map.json has examples for both.

namespace dash {

constexpr size_t kMinMapPoints = 4, kMaxMapPoints = 16;

// Two numbers that are the same setting; NAN: not set.
inline bool sameSetting(float a, float b) { return a == b || (std::isnan(a) && std::isnan(b)); }

// A value and where the cells are along it: each has its middle on a point, as in the ECU's table.
// In the value's own unit, going up.
struct MapAxis {
    std::string key;
    std::vector<float> points;

    bool operator==(const MapAxis& o) const { return key == o.key && points == o.points; }
};

// The points that someone can start with: for the RPM, the throttle and the MAP those of a usual table.
std::vector<float> defaultMapPoints(const std::string& key);
// 4 to 16 numbers, each higher than the one before.
bool validMapPoints(const std::vector<float>& points);

// What a lambda correction of the ECU itself (closed loop) looks like in its signal: nobody can tell from
// the signal alone, so it only counts once someone said which it is.
enum class TrimForm : uint8_t {
    Off,
    PercentAround0,    // 5: 5 % more fuel
    PercentAround100,  // 105: the same
    FactorAround1,     // 1.05: the same
};
const char* trimFormName(TrimForm f);
bool trimFormFromName(const char* name, TrimForm& out);

// What is collected, and in which cells. Something else here is another map, that starts empty.
struct MapMeasures {
    MapAxis across{"rpm", defaultMapPoints("rpm")}, up{"tps", defaultMapPoints("tps")};
    std::string measured = "afr";
    std::string target = "afr_target";  // empty: none
    float targetAt = NAN;               // or a number, in the unit of `measured`, that goes before it
    std::string trim;
    TrimForm trimForm = TrimForm::Off;

    bool usesTrim() const { return trimForm != TrimForm::Off && !trim.empty(); }
    // The same text for the same measures, and only for those (web: mapKey()).
    std::string key() const;
    bool operator==(const MapMeasures& o) const { return key() == o.key() && trim == o.trim && target == o.target; }
};
// A short name for a file and a web address: eight characters.
std::string mapId(const std::string& key);

// When a reading counts. Changing these keeps what there is.
struct MapRules {
    uint16_t stayMs = 500;         // in the same cell for this long first
    float low = NAN, high = NAN;   // `measured` between these, in its own unit; NAN: mapRange()
    bool warm = true;              // only with the coolant at warmFrom or more, when that is known
    std::string warmKey = "clt";
    float warmFrom = 70;

    static constexpr uint16_t kMostStayMs = 5000;

    bool operator==(const MapRules& o) const {
        return stayMs == o.stayMs && sameSetting(low, o.low) && sameSetting(high, o.high) && warm == o.warm && warmKey == o.warmKey && warmFrom == o.warmFrom;
    }
};

// How a mixture is written. Two values that are each written otherwise can still be compared.
enum class MixtureUnit : uint8_t { Unknown, Afr, Lambda };
MixtureUnit mixtureUnit(const CatalogEntry& e);
constexpr double kStoichPetrol = 14.7;

// What a reading must lie between without a choice: outside of it the throttle is closed (no fuel, so only
// air) or the sensor is at its end.
void mapRange(const MapRules& r, MixtureUnit measured, float& low, float& high);

class CorrectionMap {
public:
    static constexpr uint32_t kEveryMs = 100;     // a reading in each, however often there is a new one
    static constexpr uint32_t kMostGapMs = 1500;  // after a longer one, staying in a cell starts again
    // What cannot be a correction: the two are not the same kind of number.
    static constexpr double kMostCorrection = 4;

    // Whole numbers, so that the web page comes to exactly the same.
    struct Cell {
        uint32_t count = 0;       // readings of `measured`
        int64_t sum = 0;          // of them, in thousandths
        uint32_t corrected = 0;   // readings with a correction
        int64_t correction = 0;   // the sum of those, in ten-thousandths

        float measured() const { return count ? float(double(sum) / count / 1000) : NAN; }
        float factor() const { return corrected ? float(double(correction) / corrected / 10000) : NAN; }
    };
    // What the values are now, each in its own unit; NAN: not there, or not fresh.
    struct Now {
        float across = NAN, up = NAN, measured = NAN, target = NAN, trim = NAN, warm = NAN;
    };

    // Starts empty.
    void begin(const MapMeasures& m);
    // The units of what is measured and of the target, as the profile says now.
    void setUnits(MixtureUnit measured, MixtureUnit target) {
        measuredUnit_ = measured;
        targetUnit_ = target;
    }
    MixtureUnit measuredUnit() const { return measuredUnit_; }
    MixtureUnit targetUnit() const { return targetUnit_; }

    // What the values are at `nowMs`. True when a reading was added.
    bool step(const Now& now, const MapRules& rules, uint32_t nowMs);

    const MapMeasures& measures() const { return measures_; }
    size_t columns() const { return measures_.across.points.size(); }
    size_t rows() const { return measures_.up.points.size(); }
    // Row 0 is the lowest point.
    const Cell& cell(size_t column, size_t row) const { return cells_[row * columns() + column]; }
    const std::vector<Cell>& cells() const { return cells_; }
    // As they were saved; as many as there are.
    void setCells(const std::vector<Cell>& cells);
    void clear();
    // Another number: another reading, or all of it is gone.
    uint32_t changes() const { return changes_; }
    // Whether the last reading with a target could not be a correction (kMostCorrection).
    bool oddCorrection() const { return odd_; }

private:
    double correctionOf(const Now& now) const;

    MapMeasures measures_;
    std::vector<Cell> cells_;
    MixtureUnit measuredUnit_ = MixtureUnit::Unknown, targetUnit_ = MixtureUnit::Unknown;
    uint32_t changes_ = 0;
    bool odd_ = false;
    int at_ = -1;             // the cell that it is in
    uint32_t sinceMs_ = 0;    // from then on
    uint32_t lastMs_ = 0;     // of the last step
    bool counting_ = false;   // in this cell
    uint32_t nextMs_ = 0;     // the next reading that counts
};

// Where a value is along the points: 0 at the first, 1 at the second, 1.5 halfway from there to the third.
// Never past the ends; `within`: whether it is no further past one of them than the cell there reaches (half
// the way to the next point). NAN for a value that is not there.
double mapPlace(const std::vector<float>& points, float v, bool* within = nullptr);
// The cell at a place.
inline int mapCell(double place) { return int(std::floor(place + 0.5)); }

// Which cells the screen shows when it shows fewer than there are. It moves along with the dot, but not to
// and fro: from six on it moves when the dot is in the outer cells, below that only when the dot is out.
class MapWindow {
public:
    // Of `points` cells it shows `cells`, or all when there are not more.
    void begin(size_t points, size_t cells);
    // The dot is in `cell`; below 0: there is none, and it stays where it is. True when it moved.
    bool follow(int cell);
    int from() const { return from_; }
    int size() const { return size_; }

private:
    int points_ = 0, size_ = 0, from_ = 0;
};

}  // namespace dash
