#include "bus_errors.h"

#include <algorithm>
#include <cstdio>
#include <vector>

#include "ms_time.h"

namespace dash {

namespace {

// ECC type field (bits 7-6).
constexpr uint8_t kTypeBit = 0;
constexpr uint8_t kTypeForm = 1;
constexpr uint8_t kTypeStuff = 2;

// ECC segment codes (SJA1000 data sheet, table "bit interpretation of the ECC").
constexpr uint8_t kSegCrcSequence = 0x08;
constexpr uint8_t kSegCrcDelimiter = 0x18;
constexpr uint8_t kSegAckSlot = 0x19;
constexpr uint8_t kSegAckDelimiter = 0x1B;

}  // namespace

const char* busErrorKindName(BusErrorKind k) {
    switch (k) {
        case BusErrorKind::Bit: return "bit";
        case BusErrorKind::Stuff: return "stuff";
        case BusErrorKind::Form: return "form";
        case BusErrorKind::Crc: return "CRC";
        case BusErrorKind::Ack: return "ACK";
        case BusErrorKind::Other: return "other";
    }
    return "?";
}

std::string busErrorKindsText(const uint32_t (&kinds)[kBusErrorKinds]) {
    std::string out;
    for (size_t k = 0; k < kBusErrorKinds; ++k) {
        char part[32];
        snprintf(part, sizeof part, "%s%s %lu", k ? ", " : "", busErrorKindName(BusErrorKind(k)), (unsigned long)kinds[k]);
        out += part;
    }
    return out;
}

BusErrorKind busErrorKind(uint8_t ecc) {
    if (ecc == kNoErrorCode) return BusErrorKind::Other;
    switch (ecc >> 6) {
        case kTypeBit: return BusErrorKind::Bit;
        case kTypeForm: return BusErrorKind::Form;
        case kTypeStuff: return BusErrorKind::Stuff;
        default: break;
    }
    switch (errorCodeSegment(ecc)) {
        // A receiver finds a CRC error at the end of the CRC and flags it after the ACK
        // delimiter; the controller captures one of these places.
        case kSegCrcSequence:
        case kSegCrcDelimiter:
        case kSegAckDelimiter:
            return BusErrorKind::Crc;
        case kSegAckSlot: return BusErrorKind::Ack;
        default: return BusErrorKind::Other;
    }
}

const char* errorSegmentName(uint8_t segment) {
    switch (segment) {
        case 0x02: return "identifier bits 28-21";
        case 0x03: return "start of frame";
        case 0x04: return "SRTR bit";
        case 0x05: return "IDE bit";
        case 0x06: return "identifier bits 20-18";
        case 0x07: return "identifier bits 17-13";
        case 0x08: return "CRC sequence";
        case 0x09: return "reserved bit 0";
        case 0x0A: return "data field";
        case 0x0B: return "data length code";
        case 0x0C: return "RTR bit";
        case 0x0D: return "reserved bit 1";
        case 0x0E: return "identifier bits 4-0";
        case 0x0F: return "identifier bits 12-5";
        case 0x11: return "active error flag";
        case 0x12: return "intermission";
        case 0x13: return "dominant bits after an error flag";
        case 0x16: return "passive error flag";
        case 0x17: return "error delimiter";
        case 0x18: return "CRC delimiter";
        case 0x19: return "ACK slot";
        case 0x1A: return "end of frame";
        case 0x1B: return "ACK delimiter";
        case 0x1C: return "overload flag";
        default: return nullptr;
    }
}

std::string describeErrorCode(uint8_t ecc) {
    if (ecc == kNoErrorCode) return "0x00 no code captured";
    char line[96];
    const char* where = errorSegmentName(errorCodeSegment(ecc));
    char other[16];
    if (where == nullptr) {
        snprintf(other, sizeof other, "segment 0x%02X", unsigned(errorCodeSegment(ecc)));
        where = other;
    }
    snprintf(line, sizeof line, "0x%02X %s while %s, in the %s", unsigned(ecc), busErrorKindName(busErrorKind(ecc)),
             errorCodeWhileReceiving(ecc) ? "receiving" : "sending", where);
    return line;
}

// --- ErrorCodeCounts ---------------------------------------------------------------------

void ErrorCodeCounts::reset() {
    for (auto& c : counts_) c.store(0, std::memory_order_relaxed);
}

uint32_t ErrorCodeCounts::total() const {
    uint32_t n = 0;
    for (const auto& c : counts_) n += c.load(std::memory_order_relaxed);
    return n;
}

uint32_t ErrorCodeCounts::ofKind(BusErrorKind k) const {
    uint32_t n = 0;
    for (size_t i = 0; i < 256; ++i) {
        if (busErrorKind(uint8_t(i)) == k) n += counts_[i].load(std::memory_order_relaxed);
    }
    return n;
}

void ErrorCodeCounts::kinds(uint32_t (&out)[kBusErrorKinds]) const {
    for (uint32_t& n : out) n = 0;
    for (size_t i = 0; i < 256; ++i) out[size_t(busErrorKind(uint8_t(i)))] += counts_[i].load(std::memory_order_relaxed);
}

std::string ErrorCodeCounts::kindsText() const {
    uint32_t k[kBusErrorKinds];
    kinds(k);
    return busErrorKindsText(k);
}

std::string ErrorCodeCounts::codesText(const char* indent, size_t maxLines) const {
    struct Seen {
        uint8_t code;
        uint32_t n;
    };
    std::vector<Seen> seen;
    for (size_t i = 0; i < 256; ++i) {
        const uint32_t n = counts_[i].load(std::memory_order_relaxed);
        if (n) seen.push_back({uint8_t(i), n});
    }
    std::stable_sort(seen.begin(), seen.end(), [](const Seen& a, const Seen& b) { return a.n > b.n; });
    std::string out;
    uint32_t rest = 0;
    size_t restCodes = 0;
    for (size_t i = 0; i < seen.size(); ++i) {
        if (maxLines > 0 && i + 1 >= maxLines && seen.size() > maxLines) {
            rest += seen[i].n;
            ++restCodes;
            continue;
        }
        char line[128];
        snprintf(line, sizeof line, "%s%7lu  %s\n", indent, (unsigned long)seen[i].n, describeErrorCode(seen[i].code).c_str());
        out += line;
    }
    if (restCodes) {
        char line[96];
        snprintf(line, sizeof line, "%s%7lu  in %u other codes\n", indent, (unsigned long)rest, unsigned(restCodes));
        out += line;
    }
    return out;
}

// --- MinuteRate --------------------------------------------------------------------------

bool ErrorBudget::refill(uint32_t nowMs) {
    if (limited_ && !msElapsed(nowMs, filledMs_, kForMs)) return false;
    const bool off = limited_ && left_ == 0;
    limited_ = true;
    left_ = kMost;
    filledMs_ = nowMs;
    return off;
}

double MinuteRate::Window::percent() const {
    const double attempts = double(frames) + double(errors);
    return attempts > 0 ? 100.0 * double(errors) / attempts : 0.0;
}

void MinuteRate::reset(uint32_t nowMs, uint32_t frames, uint32_t errors) {
    count_ = 1;
    newest_ = 0;
    snaps_[0] = {nowMs, frames, errors};
}

void MinuteRate::sample(uint32_t nowMs, uint32_t frames, uint32_t errors) {
    if (count_ == 0) {
        reset(nowMs, frames, errors);
        return;
    }
    if (!msElapsed(nowMs, snaps_[newest_].ms, 1000)) return;
    newest_ = (newest_ + 1) % kSnapshots;
    snaps_[newest_] = {nowMs, frames, errors};
    if (count_ < kSnapshots) ++count_;
}

MinuteRate::Window MinuteRate::window() const {
    Window w;
    if (count_ == 0) return w;
    const Snapshot& last = snaps_[newest_];
    // The oldest snapshot that is at most a minute older than the newest.
    const Snapshot* first = &last;
    for (size_t k = 1; k < count_; ++k) {
        const Snapshot& s = snaps_[(newest_ + kSnapshots - k) % kSnapshots];
        if (msAge(last.ms, s.ms) > kWindowMs) break;
        first = &s;
    }
    w.ms = msAge(last.ms, first->ms);
    w.frames = last.frames - first->frames;
    w.errors = last.errors - first->errors;
    return w;
}

// --- BitTiming ---------------------------------------------------------------------------

uint32_t BitTiming::bitrate() const {
    const uint32_t div = brp * quanta();
    return div ? (clockHz + div / 2) / div : 0;
}

uint16_t BitTiming::samplePointPermille() const {
    return uint16_t((1000u * (1u + tseg1) + quanta() / 2) / quanta());
}

bool makeBitTiming(uint32_t clockHz, uint32_t bitrate, uint16_t samplePermille, uint8_t sjw, BitTiming& out) {
    constexpr uint32_t kQuanta = 20;
    if (bitrate == 0 || clockHz % (bitrate * kQuanta) != 0) return false;
    out = BitTiming{};
    out.clockHz = clockHz;
    out.brp = clockHz / (bitrate * kQuanta);
    // The sample point is after the sync quantum and tseg1, (1 + tseg1) / 20: at or before the
    // one asked for.
    uint32_t before = samplePermille * kQuanta / 1000;
    if (before < 2) before = 2;
    if (before > kQuanta - 1) before = kQuanta - 1;
    out.tseg1 = uint8_t(before - 1);
    out.tseg2 = uint8_t(kQuanta - before);
    uint8_t jump = sjw < 1 ? 1 : sjw;
    if (jump > out.tseg2) jump = out.tseg2;
    if (jump > 4) jump = 4;
    out.sjw = jump;
    return true;
}

std::string BitTiming::text() const {
    char line[128];
    const uint16_t sp = samplePointPermille();
    snprintf(line, sizeof line, "%lu kbit/s: %lu MHz / %lu = %lu quanta, sample point %u.%u %%, SJW %u%s",
             (unsigned long)(bitrate() / 1000), (unsigned long)(clockHz / 1000000), (unsigned long)brp,
             (unsigned long)quanta(), unsigned(sp / 10), unsigned(sp % 10), unsigned(sjw),
             tripleSampling ? ", triple sampling" : "");
    return line;
}

}  // namespace dash
