#include "correction_map.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "byte_code.h"
#include "ms_time.h"
#include "text_util.h"

namespace dash {
namespace {

// Up to three decimals, and none that say nothing: "14.7", "500".
std::string shortNumber(float v) {
    char text[32];
    std::snprintf(text, sizeof text, "%.3f", double(v));
    size_t n = std::strlen(text);
    while (n > 0 && text[n - 1] == '0') --n;
    if (n > 0 && text[n - 1] == '.') --n;
    const std::string s(text, n);
    return s == "-0" ? "0" : s;
}

std::string axisText(const MapAxis& a) {
    std::string s = a.key + "@";
    for (size_t i = 0; i < a.points.size(); ++i) {
        if (i > 0) s += ",";
        s += shortNumber(a.points[i]);
    }
    return s;
}

}  // namespace

const char* trimFormName(TrimForm f) {
    switch (f) {
        case TrimForm::PercentAround0: return "percent0";
        case TrimForm::PercentAround100: return "percent100";
        case TrimForm::FactorAround1: return "factor";
        case TrimForm::Off: break;
    }
    return "off";
}

bool trimFormFromName(const char* name, TrimForm& out) { return enumFromName(name, trimFormName, 0, 4, out); }

std::vector<float> defaultMapPoints(const std::string& key) {
    if (key == "tps") return {0, 2, 4, 6, 8, 10, 15, 20, 25, 30, 40, 50, 60, 70, 85, 100};
    float from = 0, step = 5;
    if (key == "rpm") {
        from = step = 500;
    } else if (key == "map") {
        from = 20;
        step = 10;
    }
    std::vector<float> out;
    for (size_t i = 0; i < kMaxMapPoints; ++i) out.push_back(from + step * float(i));
    return out;
}

bool validMapPoints(const std::vector<float>& points) {
    if (points.size() < kMinMapPoints || points.size() > kMaxMapPoints) return false;
    for (size_t i = 0; i < points.size(); ++i) {
        if (!std::isfinite(points[i]) || std::fabs(points[i]) > 1e6f) return false;
        if (i > 0 && !(points[i] > points[i - 1])) return false;
    }
    return true;
}

std::string MapMeasures::key() const {
    std::string s = axisText(across) + "|" + axisText(up) + "|" + measured + "|";
    s += std::isfinite(targetAt) ? "=" + shortNumber(targetAt) : target;
    s += "|";
    if (usesTrim()) s += std::string(trimFormName(trimForm)) + ":" + trim;
    return s;
}

std::string mapId(const std::string& key) {
    char text[12];
    std::snprintf(text, sizeof text, "%08lx", static_cast<unsigned long>(crc32(reinterpret_cast<const uint8_t*>(key.data()), key.size())));
    return text;
}

MixtureUnit mixtureUnit(const CatalogEntry& e) {
    if (e.source.kind == ValueSource::Kind::Channel) {
        const Quantity q = channelInfo(e.source.channel).quantity;
        return q == Quantity::Afr ? MixtureUnit::Afr : (q == Quantity::Lambda ? MixtureUnit::Lambda : MixtureUnit::Unknown);
    }
    for (const char* name : {"λ", "Λ", "lambda", "lam", "l"}) {
        if (equalsIgnoreCase(e.unit.c_str(), name)) return MixtureUnit::Lambda;
    }
    for (const char* name : {"afr", ":1", "afr:1"}) {
        if (equalsIgnoreCase(e.unit.c_str(), name)) return MixtureUnit::Afr;
    }
    return MixtureUnit::Unknown;
}

void mapRange(const MapRules& r, MixtureUnit measured, float& low, float& high) {
    const bool lambda = measured == MixtureUnit::Lambda;
    low = std::isfinite(r.low) ? r.low : (lambda ? 0.68f : 10.0f);
    high = std::isfinite(r.high) ? r.high : (lambda ? 1.22f : 18.0f);
}

double mapPlace(const std::vector<float>& p, float value, bool* within) {
    if (within != nullptr) *within = false;
    const size_t n = p.size();
    if (n < 2 || !std::isfinite(value)) return NAN;
    const double v = value;  // as the web page calculates: a value halfway two points has one right cell
    const auto at = [&](size_t i) { return double(p[i]); };
    if (within != nullptr) *within = v >= at(0) - (at(1) - at(0)) / 2 && v <= at(n - 1) + (at(n - 1) - at(n - 2)) / 2;
    if (v <= at(0)) return 0;
    if (v >= at(n - 1)) return double(n - 1);
    size_t i = 1;
    while (v >= at(i)) ++i;
    return double(i - 1) + (v - at(i - 1)) / (at(i) - at(i - 1));
}

void CorrectionMap::begin(const MapMeasures& m) {
    measures_ = m;
    cells_.assign(columns() * rows(), Cell{});
    at_ = -1;
    odd_ = false;
    ++changes_;
}

void CorrectionMap::setCells(const std::vector<Cell>& cells) {
    if (cells.size() != cells_.size()) return;
    cells_ = cells;
    ++changes_;
}

void CorrectionMap::clear() {
    std::fill(cells_.begin(), cells_.end(), Cell{});
    at_ = -1;
    odd_ = false;
    ++changes_;
}

// NAN: something is missing.
double CorrectionMap::correctionOf(const Now& now) const {
    double target = measures_.target.empty() ? NAN : now.target;
    if (std::isfinite(measures_.targetAt)) {
        target = measures_.targetAt;
    } else if (measuredUnit_ == MixtureUnit::Afr && targetUnit_ == MixtureUnit::Lambda) {
        target *= kStoichPetrol;
    } else if (measuredUnit_ == MixtureUnit::Lambda && targetUnit_ == MixtureUnit::Afr) {
        target /= kStoichPetrol;
    }
    if (!(target > 0)) return NAN;
    double trim = 1;
    if (measures_.usesTrim()) {
        if (!std::isfinite(now.trim)) return NAN;
        if (measures_.trimForm == TrimForm::PercentAround0) trim = 1 + double(now.trim) / 100;
        else if (measures_.trimForm == TrimForm::PercentAround100) trim = double(now.trim) / 100;
        else trim = now.trim;
    }
    return double(now.measured) / target * trim;
}

bool CorrectionMap::step(const Now& now, const MapRules& rules, uint32_t nowMs) {
    bool inX, inY;
    const double x = mapPlace(measures_.across.points, now.across, &inX), y = mapPlace(measures_.up.points, now.up, &inY);
    const int at = inX && inY ? mapCell(y) * int(columns()) + mapCell(x) : -1;
    if (at != at_ || msElapsed(nowMs, lastMs_, kMostGapMs + 1)) {
        at_ = at;
        sinceMs_ = nowMs;
        counting_ = false;
    }
    lastMs_ = nowMs;
    if (at_ < 0 || !msElapsed(nowMs, sinceMs_, rules.stayMs)) return false;
    if (!counting_) {
        counting_ = true;
        nextMs_ = nowMs;
    }
    if (!msReached(nowMs, nextMs_)) return false;
    float low, high;
    mapRange(rules, measuredUnit_, low, high);
    if (!(now.measured > low && now.measured < high)) return false;
    if (rules.warm && now.warm < rules.warmFrom) return false;  // not known: it does not stop anything
    nextMs_ += kEveryMs;  // an even pace, whatever the time between two steps
    if (msReached(nowMs, nextMs_)) nextMs_ = nowMs + kEveryMs;

    Cell& c = cells_[size_t(at_)];
    ++c.count;
    c.sum += std::llround(double(now.measured) * 1000);
    const double correction = correctionOf(now);
    if (std::isfinite(correction)) {
        odd_ = correction > kMostCorrection || correction < 1 / kMostCorrection;
        if (!odd_) {
            ++c.corrected;
            c.correction += std::llround(correction * 10000);
        }
    }
    ++changes_;
    return true;
}

void MapWindow::begin(size_t points, size_t cells) {
    points_ = int(points);
    size_ = int(std::min(points, cells));
    from_ = 0;
}

bool MapWindow::follow(int cell) {
    if (cell < 0 || size_ <= 0) return false;
    const int edge = size_ >= 6 ? 1 : 0;  // so many of the outer cells the dot does not stay in
    int from = from_;
    if (cell < from + edge) from = cell - edge;
    else if (cell > from + size_ - 1 - edge) from = cell - (size_ - 1 - edge);
    from = std::max(0, std::min(points_ - size_, from));
    if (from == from_) return false;
    from_ = from;
    return true;
}

}  // namespace dash
