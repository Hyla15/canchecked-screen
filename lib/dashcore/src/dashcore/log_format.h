#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

// A log: what some values did over time, in blocks that each can be read without the others and have a checksum.
// So a file of which the end was never written, or a part is damaged, only misses that part. The format is in
// docs/profile-schema.md, "Log file"; web/js/model/log_file.js reads it, and test/fixtures/logs.json has examples
// that both sides are tested with.

namespace dash {

constexpr size_t kMaxLogValues = 24;
constexpr uint8_t kLogVersion = 1;

struct LogValue {
    std::string key, label, unit;  // its own unit, not the one a person chose
    uint8_t decimals = 0;          // that are kept

    bool operator==(const LogValue& o) const { return key == o.key && label == o.label && unit == o.unit && decimals == o.decimals; }
};

// What is in the samples after it.
struct LogHead {
    uint16_t everyMs = 100;
    std::string profile;  // its name
    std::vector<LogValue> values;

    bool operator==(const LogHead& o) const { return everyMs == o.everyMs && profile == o.profile && values == o.values; }
};

struct LogMark {
    enum class Kind : uint8_t { Hand, Alarm };
    uint32_t ms = 0;
    Kind kind = Kind::Hand;
    std::string text;
};

// Every time is in ms since the dashboard started.
class LogEncoder {
public:
    enum class Block : uint8_t { Info, Head, Samples, Mark, Gap };

    // Everything after it has these values. A new file begins with one.
    void head(const LogHead& h);
    // `values`: as many as the head has; NAN: not there.
    void sample(uint32_t ms, const float* values);
    void mark(const LogMark& m);
    // Nothing between the two, though there was something: writing could not keep up.
    void gap(uint32_t fromMs, uint32_t toMs);

    // Bytes that wait for take().
    size_t size() const { return out_.size() + samples_.size(); }
    // The blocks so far, for the file; it goes on with a new one.
    std::vector<uint8_t> take();

private:
    void block(Block type, const std::vector<uint8_t>& payload);
    void endSamples();

    std::vector<uint8_t> out_, samples_, payload_;
    std::vector<int64_t> last_;  // of each value in the block of now, as it is written
    std::vector<uint8_t> decimals_;
    uint16_t everyMs_ = 100;
    uint8_t headCheck_ = 0;  // which head the samples belong to
    uint32_t firstMs_ = 0, lastMs_ = 0;
};

// What a downloaded file starts with: which log it is, and which part of its drive.
struct LogInfo {
    uint32_t id = 0;
    uint8_t kind = 0;        // LogEntry::Kind
    uint32_t fromMs = 0, toMs = 0;
    int64_t startUnixMs = 0;  // when the dashboard started; 0: not known
    std::string firmware;
};
std::vector<uint8_t> logFileStart(const LogInfo& info);

// Goes through the blocks in `data`, past what is damaged.
class LogBlocks {
public:
    LogBlocks(const uint8_t* data, size_t len) : data_(data), len_(len) {}

    struct View {
        LogEncoder::Block type = LogEncoder::Block::Info;
        const uint8_t* bytes = nullptr;  // the whole block
        size_t size = 0;
        const uint8_t* payload = nullptr;
        size_t length = 0;
        uint8_t check = 0;  // of a head: what its samples have
    };
    bool next(View& out);

private:
    const uint8_t* data_;
    size_t len_, at_ = 0;
};

// The times that a block is about; false for one without (a head).
bool logBlockSpan(const LogBlocks::View& b, uint32_t& fromMs, uint32_t& toMs);

// The good blocks of `data` that have something between the two times, each with the head that goes before it, to `send` in as few pieces
// as there can be. False when that said so (false: stop).
bool logPart(const uint8_t* data, size_t len, uint32_t fromMs, uint32_t toMs, const std::function<bool(const uint8_t*, size_t)>& send);

// How many decimals of a value are kept: those that are shown, and up to two more when its signal has the steps for it
// (0: not known).
uint8_t logDecimals(uint8_t shown, double step);

}  // namespace dash
