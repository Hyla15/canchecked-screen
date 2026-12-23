#include "map_panel.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iterator>

#include "plate_pen.h"

#include "fast_code.h"

namespace dash {
namespace {

constexpr float kEm = 2.3f;         // how wide the numbers in the cells are: "1.05", "+12", "14.7"
constexpr float kApart = 4;         // pixels in a cell that stay free next to its number: two beside each other are not one
constexpr float kReadable = 15;     // pixels: a number in a cell that can still be read while driving
constexpr float kLeast = 6;         // and one that someone asked for anyway
constexpr float kDigit = 0.56f;     // how wide a digit is
constexpr float kCapital = 0.72f;   // and how high

int16_t whole(float v) { return int16_t(std::lround(v)); }

GaugeText textAt(float x, float baseline, float size, float room, LookRole color, GaugeText::What what) {
    GaugeText t;
    t.what = what;
    t.x = x;
    t.baseline = baseline;
    t.size = size;
    t.room = room;
    t.color = color;
    return t;
}

// From how many readings on a cell is that sure.
uint8_t sureOf(uint32_t count) { return count < 10 ? 0 : (count < 30 ? 1 : (count < 100 ? 2 : 3)); }

// With so many decimals, and a half up: printf and the web page do not agree on that by themselves.
std::string rounded(double v, int decimals) {
    static const double kScale[] = {1, 10, 100, 1000};
    const double scale = kScale[std::max(0, std::min(3, decimals))];
    char text[24];
    std::snprintf(text, sizeof text, "%.*f", decimals, std::floor(v * scale + 0.5) / scale);
    return text;
}

size_t every(float size, float cell) { return cell > 0 ? std::max<size_t>(1, size_t(std::ceil(size / cell))) : 1; }

}  // namespace

MapPlace mapPanelPlace(int16_t w, int16_t h, const MapView& v, size_t columns, size_t rows) {
    MapPlace p;
    if (columns == 0 || rows == 0) return p;
    using What = GaugeText::What;
    float left, right, top, bottom, unit;
    if (v.wide) {
        if (w < MapView::kMinWideW || h < MapView::kMinWideH) return p;
        unit = std::min(float(w) / 150, float(h) / 120);
        p.plate.halfW = float(w) / 2;
        p.plate.halfH = float(h) / 2;
        p.plate.plate.cx = p.plate.halfW;
        p.plate.plate.cy = p.plate.halfH;
        p.plate.plate.r = unit * kPlateEdge;
        const float edge = 5 * unit, room = float(w) / 2 - 2 * edge;
        left = edge + 15 * unit;
        right = float(w) - edge;
        top = (v.bigNumber ? 26 : 15) * unit;
        bottom = float(h) - edge - 7 * unit;
        p.label = textAt(edge + room / 2, (v.bigNumber ? 17 : 11) * unit, 9 * unit, room, LookRole::Label, What::Label);
        if (v.bigNumber) p.number = textAt(float(w) - edge - room / 2, 20.5f * unit, 20 * unit, room, LookRole::Digits, What::Number);
    } else {
        p.plate.plate = gaugeGeometry(w, h, WidgetStyle::Both, GaugeDesign::Map, GaugeArc::Auto);
        if (!p.plate.plate.valid()) return p;
        const float cx = p.plate.plate.cx, cy = p.plate.plate.cy;
        unit = p.plate.plate.r / kPlateEdge;
        left = cx - (v.bigNumber ? 41 : 46) * unit;
        right = cx + (v.bigNumber ? 51 : 54) * unit;
        top = cy - (v.bigNumber ? 47 : 54) * unit;
        bottom = cy + (v.bigNumber ? 45 : 46) * unit;
        p.label = textAt(cx, cy + (v.bigNumber ? 63 : 64) * unit, 8 * unit, 80 * unit, LookRole::Label, What::Label);
        if (v.bigNumber) p.number = textAt(cx, cy - 52 * unit, 22 * unit, 66 * unit, LookRole::Digits, What::Number);
    }
    p.columns = columns;
    p.rows = rows;
    p.cellW = int16_t((right - left) / float(columns));
    p.cellH = int16_t((bottom - top) / float(rows));
    if (p.cellW < 3 || p.cellH < 3) return MapPlace{};
    const int gridW = p.cellW * int(columns), gridH = p.cellH * int(rows);
    p.gap = std::min(p.cellW, p.cellH) >= 20 ? 2 : 1;
    p.grid = Rect{whole((left + right - float(gridW)) / 2), whole((top + bottom - float(gridH)) / 2), int16_t(gridW), int16_t(gridH)};
    const float least = float(std::min(p.cellW, p.cellH));
    p.dot = std::max(2.0f, std::min(5 * unit, 0.24f * least));
    p.axisSize = std::max(kLeast, 6 * unit);
    p.everyColumn = every(p.axisSize * (4 * kDigit + 0.2f), float(p.cellW));
    p.everyRow = every(p.axisSize, float(p.cellH));
    const float size = std::min(0.5f * float(p.cellH), (float(p.cellW - p.gap) - kApart) / kEm);
    const float from = v.numbers == MapNumbers::On ? kLeast : kReadable;
    p.cellSize = v.numbers != MapNumbers::Off && size >= from ? std::min(size, 14 * unit) : 0;
    return p;
}

MapTone mapTone(double off, float span, uint32_t count) {
    MapTone t;
    const double steps = off * 100 / double(span) * MapTone::kSteps;
    t.off = int8_t(std::max(-double(MapTone::kSteps), std::min(double(MapTone::kSteps), std::floor(steps + 0.5))));
    t.sure = sureOf(count);
    return t;
}

uint32_t mapColor(const LookColors& c, uint32_t background, MapTone t) {
    static const float kShare[MapTone::kSure] = {0.35f, 0.55f, 0.8f, 1.0f};
    const uint32_t good = c[LookRole::Fill], far = c[t.off < 0 ? LookRole::Low : LookRole::High];
    const uint32_t color = mixColor(good, far, float(std::abs(int(t.off))) / float(MapTone::kSteps));
    const uint32_t under = c[LookRole::Track] != kNoColor ? c[LookRole::Track] : behindOf(c, background);
    return t.sure >= MapTone::kSure - 1 ? color : mixColor(under, color, kShare[t.sure]);
}

std::string mapCellText(const CorrectionMap::Cell& c, MapShows shows, uint8_t decimals) {
    if (shows == MapShows::Measured) return c.count == 0 ? "--" : rounded(double(c.sum) / c.count / 1000, decimals);
    if (c.corrected == 0) return "--";
    const double factor = double(c.correction) / c.corrected / 10000;
    if (shows == MapShows::Factor) return rounded(factor, 2);
    char text[24];
    const long percent = std::lround((factor - 1) * 100);
    std::snprintf(text, sizeof text, percent == 0 ? "%ld" : "%+ld", percent);
    return text;
}

std::string mapPointText(float v) {
    char text[24];
    const float size = std::fabs(v);
    std::snprintf(text, sizeof text, "%.*f", size >= 100 ? 0 : (size >= 10 ? 1 : 2), double(v));
    std::string s = text;
    if (s.find('.') != std::string::npos) {
        while (s.back() == '0') s.pop_back();
        if (s.back() == '.') s.pop_back();
    }
    return s == "-0" ? "0" : s;
}

// ---- the cells ---------------------------------------------------------------------------

void MapGrid::configure(const MapPlace& p) {
    p_ = p;
    std::fill(std::begin(cells_), std::end(cells_), kEmpty);
    dot_ = Dot{};
    all_ = true;
}

void MapGrid::setColors(uint32_t empty, uint32_t dot) {
    if (empty == emptyColor_ && dot == dotColor_ && !all_) return;
    emptyColor_ = empty;
    dotColor_ = dot;
    noEmpty_ = empty == kNoColor;
    empty_ = noEmpty_ ? 0 : toRgb565(empty);
    dotIn_ = toRgb565(dot);
    dotRim_ = toRgb565(textColorOn(dot));
    all_ = true;
}

void MapGrid::setDot(float x, float y, int cell, bool ring) {
    dot_.x = int(std::lround(x * 4));
    dot_.y = int(std::lround(y * 4));
    dot_.cell = cell;
    dot_.ring = ring;
}

Rect MapGrid::cellRect(size_t i) const {
    const int column = int(i % p_.columns), row = int(p_.rows - 1 - i / p_.columns);
    return Rect{int16_t(p_.grid.x + column * p_.cellW), int16_t(p_.grid.y + row * p_.cellH), p_.cellW, p_.cellH};
}

void MapGrid::begin(const PlateCanvas& canvas, const PlateInks& inks) {
    inks_ = inks;
    turn_ = PlateTurn(canvas);
    all_ = true;
}

void MapGrid::takeChanges(AreaGrid& grid) {
    const size_t n = p_.columns * p_.rows;
    if (all_) {
        grid.add(p_.grid);
    } else {
        for (size_t i = 0; i < n; ++i) {
            if (cells_[i] != drawn_[i]) grid.add(cellRect(i));
        }
        if (!(dot_ == drawnDot_)) {
            for (const Dot& d : {drawnDot_, dot_}) {
                if (d.cell < 0) continue;
                const float x = float(d.x) / 4, y = float(d.y) / 4, r = p_.dot + 1;
                grid.add(x - r, y - r, x + r, y + r);
                if (dot_.cell != drawnDot_.cell) grid.add(cellRect(size_t(d.cell)));  // its frame
            }
        }
    }
    std::copy(cells_, cells_ + n, drawn_);
    drawnDot_ = dot_;
    all_ = false;
}

// A disc with a rim around it, or only a ring: then the number under it can be read.
void MapGrid::paintDot(int along, int cross, uint16_t& px) const {
    const int wx = turn_.turned ? cross : along, wy = turn_.turned ? along : cross;
    const float dx = float(wx) + 0.5f - float(dot_.x) / 4, dy = float(wy) + 0.5f - float(dot_.y) / 4;
    const float r = std::sqrt(dx * dx + dy * dy), rim = std::max(1.0f, p_.dot * 0.22f);
    const auto lay = [&](uint16_t color, float cover) {
        const int share = int(std::max(0.0f, std::min(1.0f, cover)) * float(kWholeShare) + 0.5f);
        if (share > 0) px = panelColor(blendColor(panelColor(px), color, uint32_t(share)));
    };
    const float outer = p_.dot + 0.5f - r;
    if (outer <= 0) return;
    const float hole = dot_.ring ? r - (p_.dot - 3 * rim) + 0.5f : 1.0f;
    lay(dotRim_, std::min(outer, hole));
    lay(dotIn_, std::min(outer - rim, dot_.ring ? hole - rim : 1.0f));
}

void MapGrid::paintRow(int y, int x0, int x1, uint16_t* row) const {
    const bool turned = turn_.turned;
    const int cross = turn_.across(y);
    // The cells along the row of the panel, and those across it.
    const int from = turned ? p_.grid.y : p_.grid.x, size = turned ? p_.cellH : p_.cellW;
    const int count = int(turned ? p_.rows : p_.columns);
    const int acrossSize = turned ? p_.cellW : p_.cellH;
    const int in = cross - (turned ? p_.grid.x : p_.grid.y);
    if (in < 0 || in >= acrossSize * int(turned ? p_.columns : p_.rows)) return;
    const int which = in / acrossSize, inCell = in - which * acrossSize;
    if (inCell >= acrossSize - p_.gap) return;
    const int frame = std::max<int>(1, p_.gap);
    const uint16_t frameColor = panelColor(dotIn_);
    // From a place along to those of the panel, whichever way it goes.
    const auto fill = [&](int a, int b, uint16_t color) {
        const int p = turn_.fromX + a * turn_.stepX, q = turn_.fromX + (b - 1) * turn_.stepX;
        const int left = std::max(x0, std::min(p, q)), right = std::min(x1, std::max(p, q) + 1);
        if (left < right) fillRow(row + left, right - left, color);
    };
    for (int i = 0; i < count; ++i) {
        const size_t cell = turned ? (p_.rows - 1 - size_t(i)) * p_.columns + size_t(which) : (p_.rows - 1 - size_t(which)) * p_.columns + size_t(i);
        const int a = from + i * size, b = a + size - p_.gap;
        const uint32_t color = cells_[cell];
        if (color != kEmpty) fill(a, b, panelColor(uint16_t(color)));
        else if (!noEmpty_) fill(a, b, panelColor(inks_.trackVeil ? inks_.track : empty_));
        if (int(cell) != dot_.cell) continue;
        if (inCell < frame || inCell >= acrossSize - p_.gap - frame) {
            fill(a, b, frameColor);
        } else {
            fill(a, a + frame, frameColor);
            fill(b - frame, b, frameColor);
        }
    }
    if (dot_.cell < 0) return;
    const int at = (turned ? dot_.y : dot_.x) / 4, reach = int(p_.dot) + 2;
    if (std::abs(cross - (turned ? dot_.x : dot_.y) / 4) > reach) return;
    const int p = turn_.fromX + (at - reach) * turn_.stepX, q = turn_.fromX + (at + reach) * turn_.stepX;
    for (int x = std::max(x0, std::min(p, q)); x < std::min(x1, std::max(p, q) + 1); ++x) paintDot(turn_.along(x), cross, row[x]);
}

// ---- the panel ---------------------------------------------------------------------------

bool MapPanel::configure(int16_t w, int16_t h, const GaugeLook& look, const Theme& theme, const MapOptions& options, const ValueDisplay& across,
                         const ValueDisplay& up, const ValueDisplay& measured) {
    look_ = look;
    options_ = options;
    across_ = across;
    up_ = up;
    decimals_ = measured.decimals;
    columns_.begin(options.measures.across.points.size(), options.view.cells);
    rows_.begin(options.measures.up.points.size(), options.view.cells);
    place_ = mapPanelPlace(w, h, options.view, size_t(columns_.size()), size_t(rows_.size()));
    if (!place_.valid()) return false;
    label_ = labelWithUnit(up) + " / " + labelWithUnit(across);
    if (options.view.shows == MapShows::Measured) label_ = measured.label + ", " + label_;
    if (options.view.shows == MapShows::Percent) label_ = "%, " + label_;
    colors_ = shownColors_ = lookColors(look, theme);
    lookVeils(look_, shownColors_, shareOf(look_.faceOpacity), face_, track_);
    grid_.configure(place_);
    numbers_.assign(place_.columns * place_.rows, std::string());
    shown_ = false;
    at_ = -1;
    stillNew_ = true;
    return true;
}

void MapPanel::usedColors(std::vector<uint32_t>& out) const {
    for (const uint32_t c : colors_.c) {
        if (c != kNoColor) out.push_back(c);
    }
    out.push_back(textColorOn(colors_[LookRole::Needle]));
    out.push_back(kStaleColor);
    LookColors c = colors_;
    c.c[size_t(LookRole::Track)] = shownColors_[LookRole::Track];
    for (int off = -MapTone::kSteps; off <= MapTone::kSteps; ++off) {
        for (int sure = 0; sure < MapTone::kSure; ++sure) out.push_back(mapColor(c, 0, MapTone{int8_t(off), uint8_t(sure)}));
    }
}

float MapPanel::goodAt(MixtureUnit unit) const {
    if (std::isfinite(options_.view.goodAt)) return options_.view.goodAt;
    return unit == MixtureUnit::Lambda ? 1.0f : float(kStoichPetrol);
}

// The colours and numbers of the cells that are in view.
void MapPanel::showCells(const CorrectionMap& map) {
    const MapView& v = options_.view;
    const double good = goodAt(map.measuredUnit());
    for (size_t row = 0; row < place_.rows; ++row) {
        for (size_t column = 0; column < place_.columns; ++column) {
            const size_t i = row * place_.columns + column;
            const CorrectionMap::Cell& c = map.cell(size_t(columns_.from()) + column, size_t(rows_.from()) + row);
            uint32_t color = MapGrid::kEmpty;
            std::string number;
            if (c.count > 0) {
                number = mapCellText(c, v.shows, decimals_);
                const bool corrected = c.corrected > 0;
                if (corrected || v.shows == MapShows::Measured) {
                    const double off = (corrected ? double(c.correction) / c.corrected / 10000 : double(c.sum) / c.count / 1000 / good) - 1;
                    color = toRgb565(mapColor(shownColors_, behind_.color, mapTone(off, v.span, corrected && v.shows != MapShows::Measured ? c.corrected : c.count)));
                }
            }
            stillNew_ = stillNew_ || number != numbers_[i] || color != grid_.cell(i);
            grid_.setCell(i, color);
            numbers_[i] = std::move(number);
        }
    }
}

bool MapPanel::update(const CorrectionMap& map, double x, double y, const Behind& behind) {
    const LookColors before = shownColors_;
    const PlateVeil faceBefore = face_;
    behind_ = behind;
    lookOver(look_, colors_, behind, kNoColor, shownColors_, face_, track_);
    const bool other = face_.color != faceBefore.color || !std::equal(std::begin(before.c), std::end(before.c), std::begin(shownColors_.c));
    const uint32_t track = track_.color != kNoColor ? track_.color : shownColors_[LookRole::Track];
    grid_.setColors(track, shownColors_[LookRole::Needle]);

    const bool known = std::isfinite(x) && std::isfinite(y);
    const int column = known ? mapCell(x) : -1, row = known ? mapCell(y) : -1;
    const bool movedAcross = columns_.follow(column), movedUp = rows_.follow(row);
    const bool moved = movedAcross || movedUp;
    if (!shown_ || moved || other || changes_ != map.changes()) {
        stillNew_ = stillNew_ || !shown_ || moved || other;
        showCells(map);
        changes_ = map.changes();
        shown_ = true;
    }
    int at = -1;
    if (known) {
        const int c = column - columns_.from(), r = row - rows_.from();
        at = r * int(place_.columns) + c;
        // A place of 0 is the middle of the first cell. The gap belongs to none.
        const double px = place_.grid.x + (x - columns_.from() + 0.5) * place_.cellW - 0.5 * place_.gap;
        const double py = place_.grid.bottom() - (y - rows_.from() + 0.5) * place_.cellH - 0.5 * place_.gap;
        // Without a big number that of its own cell stays readable under it.
        grid_.setDot(float(px), float(py), at, place_.cellSize > 0 && !options_.view.bigNumber);
    } else {
        grid_.noDot();
    }
    at_ = at;
    big_ = "--";
    if (at >= 0) big_ = mapCellText(map.cell(size_t(column), size_t(row)), options_.view.shows, decimals_);
    return other;
}

void MapPanel::texts(TextPainter& painter, std::vector<PlacedText>& out) const {
    if (stillNew_) {
        stillNew_ = false;
        still_.clear();
        stillCell_.clear();
        const auto add = [&](float x, float baseline, float size, float room, const std::string& text, const std::string& widest, uint32_t color, int cell) {
            still_.push_back(placeText(painter, textAt(x, baseline, size, room, LookRole::Digits, GaugeText::What::Number), text, "", widest));
            still_.back().color = still_.back().unitColor = toRgb565(color);
            stillCell_.push_back(cell);
        };
        const Rect& g = place_.grid;
        const uint32_t axis = shownColors_[LookRole::Numbers];
        // As large as the longest of them can be, also of those out of view: all the same, and no change while the part moves.
        std::string longest;
        for (const float point : options_.measures.across.points) {
            const std::string text = mapPointText(across_.number(point));
            if (text.size() > longest.size()) longest = text;
        }
        // From the end, so that the highest point has one.
        for (size_t c = place_.columns; c-- > 0;) {
            if ((place_.columns - 1 - c) % place_.everyColumn != 0) continue;
            const float x = float(g.x) + (float(c) + 0.5f) * float(place_.cellW) - 0.5f * float(place_.gap);
            const float room = float(place_.cellW) * float(place_.everyColumn) * 0.88f;  // and some between them
            add(x, float(g.bottom()) + place_.axisSize, place_.axisSize, room, mapPointText(across_.number(options_.measures.across.points[size_t(columns_.from()) + c])), longest, axis, -1);
        }
        for (size_t r = place_.rows; r-- > 0;) {
            if ((place_.rows - 1 - r) % place_.everyRow != 0) continue;
            const float y = float(g.bottom()) - (float(r) + 0.5f) * float(place_.cellH) - 0.5f * float(place_.gap);
            const std::string text = mapPointText(up_.number(options_.measures.up.points[size_t(rows_.from()) + r]));
            add(0, y + place_.axisSize * kCapital / 2, place_.axisSize, float(g.x), text, text, axis, -1);
            still_.back().x = int16_t(g.x - still_.back().w - whole(place_.axisSize * 0.35f));
        }
        for (size_t i = 0; place_.cellSize > 0 && i < numbers_.size(); ++i) {
            if (numbers_[i].empty()) continue;
            const float x = float(g.x) + (float(i % place_.columns) + 0.5f) * float(place_.cellW) - 0.5f * float(place_.gap);
            const float y = float(g.bottom()) - (float(i / place_.columns) + 0.5f) * float(place_.cellH) - 0.5f * float(place_.gap);
            const uint32_t color = grid_.cell(i);
            const uint32_t on = color != MapGrid::kEmpty ? textColorOn(toRgb888(uint16_t(color))) : shownColors_[LookRole::Label];
            add(x, y + place_.cellSize * kCapital / 2, place_.cellSize, float(place_.cellW - place_.gap), numbers_[i], numbers_[i], on, int(i));
        }
        out.clear();
        still_.push_back(placeText(painter, place_.label, label_, "", label_));
        still_.back().color = still_.back().unitColor = toRgb565(shownColors_[LookRole::Label]);
        stillCell_.push_back(-1);
    }
    out.clear();
    for (size_t i = 0; i < still_.size(); ++i) {
        // The big number is that of the cell with the dot.
        if (stillCell_[i] >= 0 && stillCell_[i] == at_ && options_.view.bigNumber) continue;
        out.push_back(still_[i]);
    }
    if (!options_.view.bigNumber) return;
    const bool percent = options_.view.shows == MapShows::Percent && big_ != "--";
    const char* widest = percent ? "+88" : (options_.view.shows == MapShows::Factor ? "8.88" : (decimals_ > 1 ? "8.88" : "88.8"));
    out.push_back(placeText(painter, place_.number, big_, percent ? "%" : "", widest));
    out.back().color = out.back().unitColor = toRgb565(big_ != "--" ? shownColors_[LookRole::Digits] : (behind_.covered ? readableOn(kStaleColor, behind_.color) : kStaleColor));
}

}  // namespace dash
