// Broken profiles: profile.json, mapping.json and signals.json, and the CAN frames that are read with them.

#include <cmath>
#include <string>
#include <vector>

#include <dashcore/frame_stats.h>
#include <dashcore/json_scan.h>
#include <dashcore/profile.h>
#include <dashcore/profile_index.h>
#include <dashcore/seed_record.h>
#include <dashcore/value_catalog.h>

#include "../support/fuzz.h"
#include "../support/repo_file.h"
#include "../support/sample_files.h"

using namespace dash;
using namespace testsupport;

namespace {

constexpr size_t kSlots = 96;  // of the value table, about as in the firmware

CanFrame anyFrame(Random& r, const DecodeTable& table) {
    CanFrame f;
    f.id = uint32_t(r.next());
    f.extended = r.oneIn(2);
    if (!table.messages().empty() && !r.oneIn(4)) {  // mostly one that is looked for
        const uint32_t key = r.of(table.messages()).key;
        f.id = key & 0x7FFFFFFFu;
        f.extended = (key >> 31) != 0;
    }
    f.rtr = r.oneIn(16);
    f.dlc = uint8_t(r.oneIn(4) ? r.next() : r.below(16));
    for (uint8_t& b : f.data) b = uint8_t(r.oneIn(3) ? (r.oneIn(2) ? 0xFF : 0) : r.next());
    f.timestampMs = uint32_t(r.next());
    return f;
}

void decodeAny(Fuzz& f, const ProfileRuntime& rt, int frames) {
    ValueTable values(kSlots);
    for (int i = 0; i < frames; ++i) {
        const CanFrame frame = anyFrame(f.random, rt.table);
        const uint32_t now = uint32_t(f.random.next());
        rt.table.decode(frame, values, now);
        for (const DecodeEntry& e : rt.table.entries()) {
            const ValueReading r = values.read(e.slot, now, 1000);
            if (r.state != ValueState::Missing) f.check(std::isfinite(r.value), "a value that is no number");
        }
    }
}

}  // namespace

void test_json_text() {
    const std::string good = readRepoFile("profiles/me442/signals.json");
    for (Fuzz f("JSON as a stream", 1500); f.next();) {
        const std::string part = good.substr(0, 200 + f.random.below(2000));
        const std::string text = f.random.oneIn(8) ? noise<std::string>(f.random, 300) : (f.random.oneIn(2) ? damageJson(f.random, kSmallSignals) : part);
        const char* const at = f.input(text);
        MemorySource src(at, text.size());
        bool found = false;
        std::string err;
        size_t elements = 0;
        const bool ok = forEachArrayElement(src, "messages", [&](const std::string&) { return ++elements < 100000; }, found, err);
        f.check(ok || !err.empty(), "refused without a word");
        f.memory(4, 4096);
    }
}

void test_profile_json() {
    const std::string good = readRepoFile("profiles/me442/profile.json");
    for (Fuzz f("profile.json", 3000); f.next();) {
        const std::string text = f.random.oneIn(12) ? noise<std::string>(f.random, 200) : damageJson(f.random, good);
        const char* const at = f.input(text);
        ProfileMeta meta;
        ProfileSummary all;
        std::string err, out;
        const bool ok = parseProfileMeta(at, text.size(), meta, err);
        f.check(ok || !err.empty(), "refused without a word");
        f.check(!ok || (isCanBitrate(meta.bitrate) && !meta.id.empty()), "a profile that cannot be used");
        f.check(parseProfileSummary(at, text.size(), all, err) == ok, "a profile for the one and not for the other");
        if (updateProfileCan(text, 250000, false, "2026-01-01T00:00:00Z", out, err) && ok) {
            f.check(parseProfileMeta(out.data(), out.size(), meta, err) && meta.bitrate == 250000 && !meta.autoBitrate, "another bitrate than was set");
        }
        f.memory(30, 8192);
    }
}

void test_a_whole_profile() {
    const std::string mappings[] = {kSmallMapping, readRepoFile("profiles/me442/mapping.json")};
    const std::string signals[] = {kSmallSignals, readRepoFile("profiles/me442/signals.json")};
    const std::vector<std::string> keys = {"rpm", "768:RPM", "x100:Wide", "772:CLT", "1:Text", "1:None", "2:Mode2"};
    for (Fuzz f("mapping.json and signals.json", 700); f.next();) {
        Random& r = f.random;
        const size_t which = r.oneIn(12) ? 1 : 0;
        std::string mapping = mappings[which], signalText = signals[which];
        const size_t broken = 1 + r.below(3);  // the one, the other, or both
        if (broken & 1) mapping = damageJson(r, mapping);
        if (broken & 2) signalText = r.oneIn(15) ? noise<std::string>(r, 500) : damageJson(r, signalText);

        std::vector<ValueSource> extra;
        for (const std::string& key : keys) {
            ValueSource s;
            if (ValueSource::fromKey(key, s)) extra.push_back(s);
        }
        ProfileMapping map;
        std::vector<std::string> warnings;
        std::string err;
        const char* at = f.input(mapping);
        const bool ok = parseMapping(at, mapping.size(), map, warnings, err);
        f.check(ok || !err.empty(), "refused without a word");
        f.memory(60, 16384);
        if (!ok) continue;
        at = f.input(signalText);
        MemorySource src(at, signalText.size());
        ProfileRuntime rt;
        const bool built = buildRuntime(map, src, extra, r.oneIn(8) ? r.below(12) : kSlots, rt, err);
        f.check(built || !err.empty(), "refused without a word");
        f.memory(8, 80000);
        if (!built) continue;
        std::vector<Difference> differences(2);
        differences[0] = {1, "rpm", "768:RPM"};
        differences[1] = {2, "772:CLT", "1:None"};
        addOwnValues(rt.catalog, differences, warnings);
        decodeAny(f, rt, 30);
    }
}

void test_a_profile_as_large_as_it_may_be() {
    constexpr size_t kMost = 1024 * 1024;  // a quarter of what the dashboard takes: enough to see how it grows
    const std::vector<std::string> keys = {"rpm", "768:RPM", "x100:Wide", "772:CLT", "1:Text", "1:None", "2:Mode2"};
    for (Fuzz f("a large profile", 24); f.next();) {
        const bool signals = f.random.oneIn(2);
        const std::string mapping = signals ? kSmallMapping : fillJson(f.random, kSmallMapping, kMost);
        const std::string signalText = signals ? fillJson(f.random, kSmallSignals, kMost) : kSmallSignals;
        std::vector<ValueSource> extra;
        for (const std::string& key : keys) {
            ValueSource s;
            if (ValueSource::fromKey(key, s)) extra.push_back(s);
        }
        ProfileMapping map;
        std::vector<std::string> warnings;
        std::string err;
        ProfileRuntime rt;
        const char* const at = f.input(signals ? signalText : mapping);
        if (!parseMapping(signals ? mapping.data() : at, mapping.size(), map, warnings, err)) continue;
        MemorySource src(signals ? at : signalText.data(), signalText.size());
        buildRuntime(map, src, extra, kSlots, rt, err);
        f.memory(3, 1000000);
    }
}

void test_value_keys() {
    const std::vector<std::string> good = {"rpm", "768:RPM", "x419360254:Name", "diff1", "diff8", "g_lat", "2047:a", "2048:a", "x536870911:b", "x536870912:b", "4294967296:c", "-1:d", "+5:e", " 5:f", ":", "x:", "x1:", "1:"};
    for (Fuzz f("value keys", 20000); f.next();) {
        std::string key = f.random.of(good);
        if (!f.random.oneIn(10)) damage(f.random, key);
        f.input(key);
        ValueSource s, again;
        if (!ValueSource::fromKey(key, s)) continue;
        f.check(ValueSource::fromKey(s.key(), again) && again == s, "a key that is another one when it is written");
        if (s.kind == ValueSource::Kind::Signal) f.check(s.ref.msg <= (s.ref.ext ? 0x1FFFFFFFu : 0x7FFu), "an identifier that does not exist");
    }
}

void test_can_frames() {
    for (Fuzz f("CAN frames", 4000); f.next();) {
        Random& r = f.random;
        SignalDef def;
        def.ref.msg = 1;
        SignalLayout* const layouts[] = {&def.layout, &def.muxLayout};
        for (SignalLayout* l : layouts) {
            l->startBit = uint16_t(r.oneIn(8) ? r.next() : r.below(70));
            l->length = uint8_t(r.oneIn(8) ? r.next() : r.below(66));
            l->order = r.oneIn(2) ? ByteOrder::Intel : ByteOrder::Motorola;
            l->isSigned = r.oneIn(2);
            l->type = ValueType(r.below(3));
            l->factor = r.of(std::vector<double>{1, 0.1, 0, -1, 1e300, 1e-300, INFINITY, NAN});
            l->offset = r.of(std::vector<double>{0, -40, 1e300, INFINITY, NAN});
        }
        def.muxed = r.oneIn(3);
        def.muxValue = uint32_t(r.below(4));
        ProfileRuntime rt;
        rt.table.add(def, Conversion{}, 0);
        rt.table.add(def, Conversion{1e30, -1e30}, uint16_t(r.next()));  // a place that is not there
        rt.table.finalize();
        f.input(std::to_string(def.layout.startBit) + "|" + std::to_string(def.layout.length) + (def.layout.order == ByteOrder::Intel ? "@1" : "@0"));
        decodeAny(f, rt, 8);
        requiredBits(def.layout);

        // And the list of what is on the bus.
        FrameStats stats(16);
        for (int i = 0; i < 40; ++i) {
            stats.record(anyFrame(r, rt.table));
            if (r.oneIn(8)) stats.tick(uint32_t(r.next()));
        }
        FrameStatsEntry seen[8];
        const size_t n = stats.snapshot(seen, 8);
        f.check(n <= 8, "more than there is room for");
        for (size_t i = 0; i < n; ++i) f.check(seen[i].dlc <= 8, "more bytes than a frame has");
    }
}

void test_small_lists() {
    const std::string index = R"({"schema":1,"active":"me442","profiles":[{"id":"me442","name":"ME442"},{"id":"emu_black","name":"EMU Black"}]})";
    const std::string seeds = R"({"schema":1,"offered":["me442","emu_black","haltech"]})";
    for (Fuzz f("profile list and seed record", 3000); f.next();) {
        Random& r = f.random;
        std::string text = r.oneIn(10) ? noise<std::string>(r, 200) : damageJson(r, index);
        f.input(text);
        ProfileIndex list;
        int schema = 0;
        std::string err;
        if (parseProfileIndex(text, list, schema, err)) {
            if (schema > kProfileIndexSchema) continue;  // of a newer firmware: not written
            ProfileIndex again;
            const std::string written = serializeProfileIndex(list);
            f.check(parseProfileIndex(written, again, schema, err) && again.active == list.active && again.profiles.size() == list.profiles.size(),
                    "a list that is another one when it is written");
        } else {
            f.check(!err.empty(), "refused without a word");
        }
        activeBeforeDamage(text, {{"me442", "ME442"}, {"emu_black", ""}});
        f.memory(40, 8192);

        text = r.oneIn(10) ? noise<std::string>(r, 200) : damageJson(r, seeds);
        f.input(text);
        std::vector<std::string> offered;
        if (parseSeedRecord(text, offered)) {
            std::vector<std::string> again;
            f.check(parseSeedRecord(serializeSeedRecord(offered), again) && again == offered, "a record that is another one when it is written");
        }
        planSeeds({"me442", "new"}, {"me442"}, offered);
        f.memory(40, 8192);
    }
}
