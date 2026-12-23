#include "log_format.h"

#include <algorithm>

#include "byte_code.h"
#include "text_util.h"

namespace dash {
namespace {

constexpr uint8_t kSync[2] = {'L', 'G'};
constexpr size_t kBefore = 5, kAfter = 4;  // of a payload: the sync, the type and the length; the checksum
constexpr size_t kMostPayload = 0xFFFF, kMostSamples = 0xF000;
constexpr double kMost = 1e12;             // of a number as it is written
constexpr size_t kMostText = 256;          // bytes of a text: the web page reads no longer ones, and every head fits
constexpr char kFileStart[] = "MXLOG\r\n";  // and a 0

double scaleOf(uint8_t decimals) {
    static const double kScale[] = {1, 10, 100, 1e3, 1e4, 1e5, 1e6};
    return kScale[std::min<size_t>(decimals, std::size(kScale) - 1)];
}

// A value as it is written: 0 is "not there", so 0 and up are one higher.
int64_t codeOf(float v, uint8_t decimals) {
    if (!std::isfinite(v)) return 0;
    const double scaled = std::max(-kMost, std::min(kMost, double(v) * scaleOf(decimals)));
    const int64_t q = std::llround(scaled);
    return q >= 0 ? q + 1 : q;
}

void writeText(ByteWriter& w, std::string text) {
    cutUtf8(text, kMostText);
    w.text(text);
}

}  // namespace

void LogEncoder::block(Block type, const std::vector<uint8_t>& payload) {
    if (payload.size() > kMostPayload) return;
    const size_t from = out_.size();
    out_.reserve(from + payload.size() + kBefore + kAfter);
    ByteWriter w(out_);
    w.u8(kSync[0]);
    w.u8(kSync[1]);
    w.u8(uint8_t(type));
    w.u16(uint16_t(payload.size()));
    out_.insert(out_.end(), payload.begin(), payload.end());
    w.u32(crc32(out_.data() + from + sizeof kSync, out_.size() - from - sizeof kSync));
}

void LogEncoder::head(const LogHead& h) {
    endSamples();
    std::vector<uint8_t> payload;
    ByteWriter w(payload);
    w.u8(kLogVersion);
    w.u16(h.everyMs);
    writeText(w, h.profile);
    const size_t n = std::min(h.values.size(), kMaxLogValues);
    w.number(n);
    decimals_.clear();
    for (size_t i = 0; i < n; ++i) {
        const LogValue& v = h.values[i];
        writeText(w, v.key);
        writeText(w, v.label);
        writeText(w, v.unit);
        w.u8(v.decimals);
        decimals_.push_back(v.decimals);
    }
    everyMs_ = h.everyMs;
    block(Block::Head, payload);
    headCheck_ = out_[out_.size() - kAfter];
}

void LogEncoder::sample(uint32_t ms, const float* values) {
    if (samples_.size() >= kMostSamples) endSamples();
    const size_t n = decimals_.size();
    ByteWriter w(samples_);
    if (samples_.empty()) {
        firstMs_ = ms;
        last_.assign(n, 0);
    } else {
        w.difference(int64_t(int32_t(ms - lastMs_)) - everyMs_);
    }
    lastMs_ = ms;
    const size_t mask = samples_.size();
    samples_.resize(mask + (n + 7) / 8);
    for (size_t i = 0; i < n; ++i) {
        const int64_t code = codeOf(values[i], decimals_[i]);
        if (code == last_[i]) continue;
        samples_[mask + i / 8] |= uint8_t(1u << (i % 8));
        w.difference(code - last_[i]);
        last_[i] = code;
    }
}

void LogEncoder::endSamples() {
    if (samples_.empty()) return;
    payload_.clear();
    ByteWriter w(payload_);
    w.u8(headCheck_);
    w.number(firstMs_);
    w.number(lastMs_ - firstMs_);
    payload_.insert(payload_.end(), samples_.begin(), samples_.end());
    samples_.clear();
    block(Block::Samples, payload_);
}

void LogEncoder::mark(const LogMark& m) {
    std::vector<uint8_t> payload;
    ByteWriter w(payload);
    w.number(m.ms);
    w.u8(uint8_t(m.kind));
    writeText(w, m.text);
    block(Block::Mark, payload);
}

void LogEncoder::gap(uint32_t fromMs, uint32_t toMs) {
    std::vector<uint8_t> payload;
    ByteWriter w(payload);
    w.number(fromMs);
    w.number(toMs - fromMs);
    block(Block::Gap, payload);
}

std::vector<uint8_t> LogEncoder::take() {
    endSamples();
    std::vector<uint8_t> out;
    out.swap(out_);
    return out;
}

std::vector<uint8_t> logFileStart(const LogInfo& info) {
    std::vector<uint8_t> out(kFileStart, kFileStart + sizeof kFileStart);
    std::vector<uint8_t> payload;
    ByteWriter p(payload);
    p.u8(kLogVersion);
    p.number(info.id);
    p.u8(info.kind);
    p.number(info.fromMs);
    p.number(info.toMs);
    writeText(p, info.firmware);
    ByteWriter w(out);
    const size_t from = out.size();
    w.u8(kSync[0]);
    w.u8(kSync[1]);
    w.u8(uint8_t(LogEncoder::Block::Info));
    w.u16(uint16_t(payload.size()));
    out.insert(out.end(), payload.begin(), payload.end());
    w.u32(crc32(out.data() + from + sizeof kSync, out.size() - from - sizeof kSync));
    return out;
}

bool LogBlocks::next(View& out) {
    for (; at_ + kBefore + kAfter <= len_; ++at_) {
        const uint8_t* b = data_ + at_;
        if (b[0] != kSync[0] || b[1] != kSync[1]) continue;
        const size_t length = size_t(b[3]) | size_t(b[4]) << 8;
        const size_t size = length + kBefore + kAfter;
        if (at_ + size > len_) continue;
        if (ByteReader(b + size - kAfter, kAfter).u32() != crc32(b + sizeof kSync, size - kAfter - sizeof kSync)) continue;
        out.type = LogEncoder::Block(b[2]);
        out.bytes = b;
        out.size = size;
        out.payload = b + kBefore;
        out.length = length;
        out.check = b[size - kAfter];
        at_ += size;
        return true;
    }
    return false;
}

bool logBlockSpan(const LogBlocks::View& b, uint32_t& fromMs, uint32_t& toMs) {
    ByteReader r(b.payload, b.length);
    switch (b.type) {
        case LogEncoder::Block::Samples:
            r.u8();
            fromMs = uint32_t(r.number());
            toMs = fromMs + uint32_t(r.number());
            return r.ok();
        case LogEncoder::Block::Gap:
            fromMs = uint32_t(r.number());
            toMs = fromMs + uint32_t(r.number());
            return r.ok();
        case LogEncoder::Block::Mark:
            fromMs = toMs = uint32_t(r.number());
            return r.ok();
        default: return false;
    }
}

bool logPart(const uint8_t* data, size_t len, uint32_t fromMs, uint32_t toMs, const std::function<bool(const uint8_t*, size_t)>& send) {
    LogBlocks blocks(data, len);
    LogBlocks::View head;               // not sent yet: only with something that it is of
    const uint8_t* from = nullptr;      // what goes at once
    const uint8_t* to = nullptr;
    const auto add = [&](const LogBlocks::View& b) {
        if (from != nullptr && b.bytes != to) {
            if (!send(from, size_t(to - from))) return false;
            from = nullptr;
        }
        if (from == nullptr) from = b.bytes;
        to = b.bytes + b.size;
        return true;
    };
    for (LogBlocks::View b; blocks.next(b);) {
        uint32_t first = 0, last = 0;
        if (b.type == LogEncoder::Block::Head) {
            head = b;
        } else if (logBlockSpan(b, first, last) && last >= fromMs && first <= toMs) {
            if (head.bytes != nullptr && !add(head)) return false;
            head.bytes = nullptr;
            if (!add(b)) return false;
        }
    }
    return from == nullptr || send(from, size_t(to - from));
}

uint8_t logDecimals(uint8_t shown, double step) {
    int decimals = shown;
    // Until one digit less would make two steps the same.
    while (step > 0 && decimals < shown + 2 && std::pow(10.0, -decimals) > step * 1.0001) ++decimals;
    return uint8_t(std::min(decimals, 6));
}

}  // namespace dash
