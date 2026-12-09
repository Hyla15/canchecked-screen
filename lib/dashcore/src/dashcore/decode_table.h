#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "can_frame.h"
#include "decoder.h"
#include "profile.h"
#include "units.h"
#include "value_table.h"

namespace dash {

// One signal to decode into one value-table slot.
struct DecodeEntry {
    SignalLayout layout;
    Conversion convert;
    uint16_t slot = 0;
    bool muxed = false;
    uint32_t muxValue = 0;
    SignalLayout muxLayout;
};

struct MessageDecode {
    uint32_t key = 0;  // messageKey(id, ext)
    uint16_t first = 0;
    uint16_t count = 0;
};

// Runtime decode table: messages sorted by key, each with a range of entries. Built once
// when a profile loads; read-only afterwards, so the CAN task needs no locking.
class DecodeTable {
public:
    void add(const SignalDef& def, const Conversion& convert, uint16_t slot);
    // Sorts and groups the entries. Call once after the last add().
    void finalize();

    const MessageDecode* find(uint32_t key) const;
    // Decodes every mapped signal in the frame that fits in its DLC and writes it to the
    // table with timestamp `nowMs`. Returns the number of values written.
    size_t decode(const CanFrame& frame, ValueTable& values, uint32_t nowMs) const;

    size_t messageCount() const { return messages_.size(); }
    size_t entryCount() const { return entries_.size(); }
    const std::vector<MessageDecode>& messages() const { return messages_; }
    const std::vector<DecodeEntry>& entries() const { return entries_; }

private:
    struct Pending {
        uint32_t key;
        DecodeEntry entry;
    };
    std::vector<Pending> pending_;
    std::vector<MessageDecode> messages_;
    std::vector<DecodeEntry> entries_;
};

}  // namespace dash
