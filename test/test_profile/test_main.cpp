// Native tests for profiles: JSON scanner, signals/mapping loading, decode table, value
// catalog, units, and the shared vectors in test/fixtures/decode_vectors.json.

#include <ArduinoJson.h>
#include <unity.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include <dashcore/decode_table.h>
#include <dashcore/json_number.h>
#include <dashcore/json_scan.h>
#include <dashcore/profile.h>
#include <dashcore/units.h>
#include <dashcore/value_catalog.h>
#include <dashcore/value_table.h>

#include "../support/repo_file.h"

using namespace dash;

namespace {

using testsupport::readRepoFile;

std::vector<uint8_t> hexToBytes(const char* hex) {
    std::vector<uint8_t> out;
    int hi = -1;
    for (const char* p = hex; *p; ++p) {
        int v;
        if (*p >= '0' && *p <= '9') v = *p - '0';
        else if (*p >= 'a' && *p <= 'f') v = *p - 'a' + 10;
        else if (*p >= 'A' && *p <= 'F') v = *p - 'A' + 10;
        else continue;
        if (hi < 0) {
            hi = v;
        } else {
            out.push_back(uint8_t(hi * 16 + v));
            hi = -1;
        }
    }
    return out;
}

// Shortest text that reads back as exactly `d`.
std::string shortestText(double d) {
    char buf[40];
    for (int digits = 1; digits <= 17; ++digits) {
        std::snprintf(buf, sizeof buf, "%.*g", digits, d);
        if (std::strtod(buf, nullptr) == d) break;
    }
    return buf;
}

CanFrame makeFrame(uint32_t id, bool ext, const char* hex, uint32_t ts = 1000) {
    CanFrame f{};
    f.id = id;
    f.extended = ext;
    std::vector<uint8_t> b = hexToBytes(hex);
    f.dlc = uint8_t(b.size());
    for (size_t i = 0; i < b.size() && i < 8; ++i) f.data[i] = b[i];
    f.timestampMs = ts;
    return f;
}

void assertClose(double expected, double actual, const char* what) {
    double tol = 1e-3 * std::fmax(1.0, std::fabs(expected));  // values are stored as float
    TEST_ASSERT_DOUBLE_WITHIN_MESSAGE(tol, expected, actual, what);
}

bool buildFrom(const std::string& mappingJson, const std::string& signalsJson,
               const std::vector<ValueSource>& extra, ProfileRuntime& rt, size_t capacity = 64) {
    ProfileMapping mapping;
    std::vector<std::string> warnings;
    std::string err;
    if (!parseMapping(mappingJson.data(), mappingJson.size(), mapping, warnings, err)) {
        TEST_FAIL_MESSAGE(err.c_str());
    }
    MemorySource src(signalsJson);
    bool ok = buildRuntime(mapping, src, extra, capacity, rt, err);
    if (!ok) TEST_FAIL_MESSAGE(err.c_str());
    return ok;
}

}  // namespace

void setUp() {}
void tearDown() {}

// --- JSON scanner ---------------------------------------------------------------------

void test_scanner_streams_array_elements() {
    const std::string json =
        "{ \"schema\": 1, \"x\": {\"a\": [1, 2, {\"b\": \"}]\"}]},\n"
        "  \"messages\": [ {\"id\": 1}, {\"s\": \"a\\\"b{\"}, 3, \"str\", [1, [2]], true, null ],\n"
        "  \"tail\": -1.5e3 }";
    MemorySource src(json);
    std::vector<std::string> got;
    bool found = false;
    std::string err;
    bool ok = forEachArrayElement(
        src, "messages",
        [&](const std::string& e) {
            got.push_back(e);
            return true;
        },
        found, err);
    TEST_ASSERT_TRUE_MESSAGE(ok, err.c_str());
    TEST_ASSERT_TRUE(found);
    TEST_ASSERT_EQUAL(7, got.size());
    TEST_ASSERT_EQUAL_STRING("{\"id\": 1}", got[0].c_str());
    TEST_ASSERT_EQUAL_STRING("{\"s\": \"a\\\"b{\"}", got[1].c_str());
    TEST_ASSERT_EQUAL_STRING("3", got[2].c_str());
    TEST_ASSERT_EQUAL_STRING("\"str\"", got[3].c_str());
    TEST_ASSERT_EQUAL_STRING("[1, [2]]", got[4].c_str());
    TEST_ASSERT_EQUAL_STRING("true", got[5].c_str());
    TEST_ASSERT_EQUAL_STRING("null", got[6].c_str());
}

void test_scanner_rejects_bad_input() {
    auto run = [](const std::string& json, bool& found) {
        MemorySource src(json);
        std::string err;
        return forEachArrayElement(src, "messages", [](const std::string&) { return true; },
                                   found, err);
    };
    bool found = true;
    TEST_ASSERT_TRUE(run("{\"other\": [1]}", found));
    TEST_ASSERT_FALSE(found);
    TEST_ASSERT_FALSE(run("{\"messages\": [{\"a\": 1]}", found));     // mismatched
    TEST_ASSERT_FALSE(run("{\"messages\": [{\"a\": \"open}]}", found));  // unterminated
    TEST_ASSERT_FALSE(run("{\"messages\": [1 2]}", found));              // missing comma
    TEST_ASSERT_FALSE(run("[1]", found));                                // not an object
    std::string deep = "{\"messages\": [";
    for (int i = 0; i < 40; ++i) deep += "[";
    for (int i = 0; i < 40; ++i) deep += "]";
    deep += "]}";
    TEST_ASSERT_FALSE(run(deep, found));
}

// --- Shared vectors -------------------------------------------------------------------

// Each signal vector is wrapped in a one-message signals.json, so the loader's parsing of
// layouts is tested together with the decoder.
void test_shared_signal_vectors() {
    std::string text = readRepoFile("test/fixtures/decode_vectors.json");
    JsonDocument doc;
    TEST_ASSERT_FALSE(deserializeJson(doc, text));
    JsonArrayConst vectors = doc["signals"];
    TEST_ASSERT_TRUE(vectors.size() >= 20);

    for (JsonObjectConst v : vectors) {
        const char* name = v["name"].as<const char*>();
        JsonDocument sj;
        JsonObject msg = sj["messages"].add<JsonObject>();
        msg["id"] = 1;
        msg["ext"] = false;
        msg["dlc"] = 8;
        JsonObject sig = msg["signals"].add<JsonObject>();
        sig.set(v["sig"].as<JsonObjectConst>());
        sig["name"] = "S";
        // Write factor and offset as their shortest text: ArduinoJson would print the
        // float it stored (0.049999997) instead of 0.05.
        sig["factor"] = serialized(shortestText(jsonNumber(v["sig"]["factor"], 1)));
        sig["offset"] = serialized(shortestText(jsonNumber(v["sig"]["offset"], 0)));
        std::string signalsJson;
        serializeJson(sj, signalsJson);

        MemorySource src(signalsJson);
        std::vector<SignalDef> defs;
        std::string err;
        TEST_ASSERT_TRUE_MESSAGE(loadSignals(src, {SignalRef{1, false, "S"}}, defs, err), name);
        TEST_ASSERT_EQUAL_MESSAGE(1, defs.size(), name);

        std::vector<uint8_t> data = hexToBytes(v["data"].as<const char*>());
        uint8_t dlc = v["dlc"].as<uint8_t>();
        double value = 0;
        bool ok = decodePhysical(data.data(), dlc, defs[0].layout, value);
        if (v["expect"].isNull()) {
            TEST_ASSERT_FALSE_MESSAGE(ok, name);
        } else {
            TEST_ASSERT_TRUE_MESSAGE(ok, name);
            double expected = jsonNumber(v["expect"], 0);
            TEST_ASSERT_DOUBLE_WITHIN_MESSAGE(1e-9 * std::fmax(1.0, std::fabs(expected)), expected,
                                              value, name);
        }
    }
}

void test_me442_runtime() {
    ProfileRuntime rt;
    buildFrom(readRepoFile("profiles/me442/mapping.json"),
              readRepoFile("profiles/me442/signals.json"), {}, rt);
    TEST_ASSERT_EQUAL(0, rt.warnings.size());
    TEST_ASSERT_EQUAL(16, rt.catalog.size());
    for (const CatalogEntry& e : rt.catalog.entries()) TEST_ASSERT_TRUE(e.available);
    TEST_ASSERT_EQUAL(16, rt.table.entryCount());
    TEST_ASSERT_EQUAL(7, rt.table.messageCount());  // 768-770, 772-775
    TEST_ASSERT_NULL(rt.table.find(771));
    TEST_ASSERT_NULL(rt.table.find(832));
    TEST_ASSERT_EQUAL(-1, rt.catalog.findChannel(Channel::Lambda));

    int clt = rt.catalog.findChannel(Channel::Clt);
    TEST_ASSERT_TRUE(clt >= 0);
    TEST_ASSERT_EQUAL_STRING("CLT", rt.catalog[clt].label.c_str());
    TEST_ASSERT_EQUAL_STRING("°C", rt.catalog[clt].unit.c_str());
}

void test_shared_me442_frame_vectors() {
    ProfileRuntime rt;
    buildFrom(readRepoFile("profiles/me442/mapping.json"),
              readRepoFile("profiles/me442/signals.json"), {}, rt);
    std::string text = readRepoFile("test/fixtures/decode_vectors.json");
    JsonDocument doc;
    TEST_ASSERT_FALSE(deserializeJson(doc, text));
    JsonArrayConst frames = doc["profiles"]["me442"];
    TEST_ASSERT_TRUE(frames.size() >= 10);

    for (JsonObjectConst fv : frames) {
        const char* name = fv["name"].as<const char*>();
        ValueTable values(64);
        CanFrame f = makeFrame(fv["id"].as<uint32_t>(), fv["ext"].as<bool>(), fv["data"].as<const char*>());
        rt.table.decode(f, values, 1000);
        JsonObjectConst expect = fv["expect"];
        for (size_t slot = 0; slot < rt.catalog.size(); ++slot) {
            std::string key = rt.catalog[slot].source.key();
            std::string what = std::string(name) + " / " + key;
            ValueReading r = values.read(slot, 1000, 500);
            if (expect[key].isNull()) {
                TEST_ASSERT_EQUAL_MESSAGE(int(ValueState::Missing), int(r.state), what.c_str());
            } else {
                TEST_ASSERT_EQUAL_MESSAGE(int(ValueState::Fresh), int(r.state), what.c_str());
                assertClose(jsonNumber(expect[key], 0), r.value, what.c_str());
            }
        }
    }
}

// --- Decode table features ------------------------------------------------------------

const char* kMuxSignals = R"({"schema":1,"messages":[
  {"id":419360254,"ext":true,"name":"Mx","dlc":8,"comment":"long comment that is filtered out",
   "signals":[
    {"name":"Mode","start":0,"len":8,"order":"intel","signed":false,"type":"int","factor":1,"offset":0,"unit":"","mux":{"role":"multiplexor"}},
    {"name":"A","start":8,"len":16,"order":"intel","signed":true,"type":"int","factor":0.5,"offset":-10,"unit":"bar","mux":{"switch":"Mode","value":0},"values":{"0":"x"}},
    {"name":"B","start":15,"len":12,"order":"motorola","signed":false,"type":"int","factor":1,"offset":0,"unit":"deg C","mux":{"switch":"Mode","value":1}}
  ]}]})";

void test_multiplexed_signals() {
    ProfileRuntime rt;
    SignalRef a{419360254, true, "A"};
    SignalRef b{419360254, true, "B"};
    buildFrom(R"({"schema":1,"channels":{}})", kMuxSignals,
              {ValueSource::ofSignal(a), ValueSource::ofSignal(b)}, rt);
    TEST_ASSERT_EQUAL(0, rt.warnings.size());
    int sa = rt.catalog.find(ValueSource::ofSignal(a));
    int sb = rt.catalog.find(ValueSource::ofSignal(b));
    TEST_ASSERT_EQUAL(0, sa);
    TEST_ASSERT_EQUAL(1, sb);
    TEST_ASSERT_EQUAL_STRING("bar", rt.catalog[sa].unit.c_str());
    TEST_ASSERT_EQUAL_STRING("°C", rt.catalog[sb].unit.c_str());
    TEST_ASSERT_EQUAL(1, rt.catalog[sa].decimals);

    ValueTable values(8);
    // Mode 0: A = 0x0064 * 0.5 - 10 = 40.
    TEST_ASSERT_EQUAL(1, rt.table.decode(makeFrame(419360254, true, "00 64 00 00"), values, 10));
    assertClose(40.0, values.read(sa, 10, 500).value, "A");
    TEST_ASSERT_EQUAL(int(ValueState::Missing), int(values.read(sb, 10, 500).state));
    // Mode 1: B = Motorola 12 bits from bit 15 = 0xABC.
    TEST_ASSERT_EQUAL(1, rt.table.decode(makeFrame(419360254, true, "01 AB C0 00"), values, 20));
    assertClose(0xABC, values.read(sb, 20, 500).value, "B");
    // Same number as a standard frame: other message.
    TEST_ASSERT_EQUAL(0, rt.table.decode(makeFrame(419360254 & 0x7FF, false, "00 64"), values, 30));
}

void test_overrides_and_conversion() {
    // CLT with its factor overridden to 0.2 and converted to °F.
    const std::string mapping = R"({"schema":1,
      "channels":{"clt":{"msg":772,"ext":false,"signal":"CLT","convert":{"from":"degC","to":"degF","scale":1.8,"offset":32}}},
      "overrides":[{"msg":772,"ext":false,"signal":"CLT","set":{"factor":0.2}}]})";
    ProfileRuntime rt;
    buildFrom(mapping, readRepoFile("profiles/me442/signals.json"), {}, rt);
    TEST_ASSERT_EQUAL(1, rt.catalog.size());
    ValueTable values(4);
    rt.table.decode(makeFrame(772, false, "00 00 00 00 55 03 00 00"), values, 5);
    assertClose(853 * 0.2 * 1.8 + 32, values.read(0, 5, 500).value, "CLT");
}

void test_override_moves_signal_to_another_message() {
    // CLT is decoded from message 0x500 (extended) instead of 772, keeping its name.
    const std::string mapping = R"({"schema":1,
      "channels":{"clt":{"msg":772,"ext":false,"signal":"CLT"}},
      "overrides":[{"msg":772,"ext":false,"signal":"CLT","set":{"msg":1280,"ext":true,"start":0}}]})";
    ProfileRuntime rt;
    buildFrom(mapping, readRepoFile("profiles/me442/signals.json"), {}, rt);
    TEST_ASSERT_EQUAL(0, rt.warnings.size());
    TEST_ASSERT_NULL(rt.table.find(772));
    TEST_ASSERT_NOT_NULL(rt.table.find(messageKey(1280, true)));
    ValueTable values(4);
    TEST_ASSERT_EQUAL(0, rt.table.decode(makeFrame(772, false, "00 00 00 00 55 03 00 00"), values, 5));
    TEST_ASSERT_EQUAL(0, rt.table.decode(makeFrame(1280, false, "55 03"), values, 5));
    TEST_ASSERT_EQUAL(1, rt.table.decode(makeFrame(1280, true, "55 03"), values, 5));
    assertClose(85.3, values.read(0, 5, 500).value, "CLT");
    // The catalog still names the signal as the DBC does.
    TEST_ASSERT_EQUAL(772, rt.catalog[0].signal.msg);
    TEST_ASSERT_EQUAL_STRING("CLT", rt.catalog[0].signal.signal.c_str());

    // A standard identifier above 0x7FF is refused with a warning; the other fields apply.
    const std::string bad = R"({"schema":1,"channels":{"clt":{"msg":772,"signal":"CLT"}},
      "overrides":[{"msg":772,"signal":"CLT","set":{"msg":2048,"factor":1}}]})";
    ProfileMapping m;
    std::vector<std::string> warnings;
    std::string err;
    TEST_ASSERT_TRUE(parseMapping(bad.data(), bad.size(), m, warnings, err));
    TEST_ASSERT_EQUAL(1, warnings.size());
    TEST_ASSERT_EQUAL(1, m.overrides.size());
    TEST_ASSERT_EQUAL(SignalOverride::kFactor, m.overrides[0].fields);
}

void test_lambda_target_channel() {
    Channel ch;
    TEST_ASSERT_TRUE(channelFromId("lambda_target", ch));
    TEST_ASSERT_EQUAL(int(Channel::LambdaTarget), int(ch));
    TEST_ASSERT_EQUAL(int(Quantity::Lambda), int(channelInfo(ch).quantity));
    TEST_ASSERT_EQUAL(2, channelInfo(ch).decimals);
    // Every channel id is unique and maps back to itself.
    for (size_t i = 0; i < kChannelCount; ++i) {
        Channel back;
        TEST_ASSERT_TRUE(channelFromId(channelInfo(Channel(i)).id, back));
        TEST_ASSERT_EQUAL(int(i), int(back));
    }
}

void test_manual_signal() {
    const std::string mapping = R"({"schema":1,
      "channels":{"map":{"msg":900,"ext":false,"signal":"Boost"}},
      "manual":[{"msg":900,"ext":false,"signal":"Boost","dlc":2,
                 "def":{"start":7,"len":16,"order":"motorola","signed":false,"factor":0.1,"offset":0,"unit":"kPa"}}]})";
    ProfileRuntime rt;
    buildFrom(mapping, R"({"schema":1,"messages":[]})", {}, rt);
    TEST_ASSERT_EQUAL(0, rt.warnings.size());
    TEST_ASSERT_TRUE(rt.catalog[0].available);
    ValueTable values(4);
    rt.table.decode(makeFrame(900, false, "03 F2"), values, 5);
    assertClose(101.0, values.read(0, 5, 500).value, "Boost");
}

void test_missing_signal_and_unmapped_channel() {
    const std::string mapping =
        R"({"schema":1,"channels":{"rpm":{"msg":768,"ext":false,"signal":"NOPE"},"warp":{"msg":1,"signal":"X"}}})";
    ProfileMapping m;
    std::vector<std::string> warnings;
    std::string err;
    TEST_ASSERT_TRUE(parseMapping(mapping.data(), mapping.size(), m, warnings, err));
    TEST_ASSERT_EQUAL(1, warnings.size());  // unknown channel "warp"

    ProfileRuntime rt;
    buildFrom(mapping, readRepoFile("profiles/me442/signals.json"),
              {ValueSource::ofChannel(Channel::Lambda)}, rt);
    TEST_ASSERT_EQUAL(2, rt.catalog.size());
    TEST_ASSERT_FALSE(rt.catalog[0].available);
    TEST_ASSERT_FALSE(rt.catalog[1].available);
    TEST_ASSERT_EQUAL(1, rt.warnings.size());  // unmapped lambda is not a problem
    TEST_ASSERT_NOT_EQUAL(std::string::npos, rt.warnings[0].find("NOPE"));
    TEST_ASSERT_EQUAL(0, rt.table.entryCount());
}

void test_capacity_limit() {
    std::vector<ValueSource> extra;
    for (int i = 0; i < 10; ++i) extra.push_back(ValueSource::ofSignal({768, false, "S" + std::to_string(i)}));
    ProfileRuntime rt;
    buildFrom(R"({"schema":1,"channels":{}})", R"({"schema":1,"messages":[]})", extra, rt, 4);
    TEST_ASSERT_EQUAL(4, rt.catalog.size());
    TEST_ASSERT_NOT_EQUAL(std::string::npos, rt.warnings[0].find("Too many"));
}

void test_bad_signals_json_is_an_error() {
    ProfileMapping m;
    std::vector<std::string> warnings;
    std::string err;
    const std::string mapping = R"({"schema":1,"channels":{"rpm":{"msg":768,"signal":"RPM"}}})";
    TEST_ASSERT_TRUE(parseMapping(mapping.data(), mapping.size(), m, warnings, err));
    ProfileRuntime rt;
    const std::string badJson =
        R"({"messages":[{"id":768,"signals":[{"name":"RPM","start":70,"len":16,"order":"intel"}]}]})";
    MemorySource bad(badJson);
    TEST_ASSERT_FALSE(buildRuntime(m, bad, {}, 8, rt, err));
    TEST_ASSERT_NOT_EQUAL(std::string::npos, err.find("RPM"));
    const std::string truncatedJson = R"({"messages":[{"id":768,"signals":[)";
    MemorySource truncated(truncatedJson);
    TEST_ASSERT_FALSE(buildRuntime(m, truncated, {}, 8, rt, err));
}

// --- Keys, units, meta ----------------------------------------------------------------

void test_value_keys() {
    TEST_ASSERT_EQUAL_STRING("rpm", ValueSource::ofChannel(Channel::Rpm).key().c_str());
    TEST_ASSERT_EQUAL_STRING("768:RPM", ValueSource::ofSignal({768, false, "RPM"}).key().c_str());
    TEST_ASSERT_EQUAL_STRING("x419360254:A", ValueSource::ofSignal({419360254, true, "A"}).key().c_str());

    ValueSource s;
    TEST_ASSERT_TRUE(ValueSource::fromKey("x419360254:A", s));
    TEST_ASSERT_TRUE(s == ValueSource::ofSignal({419360254, true, "A"}));
    TEST_ASSERT_TRUE(ValueSource::fromKey("oil_temp", s));
    TEST_ASSERT_TRUE(s == ValueSource::ofChannel(Channel::OilTemp));
    for (const char* bad : {"", "nope", "768:", ":A", "x:A", "12a:A", "2048:A", "x536870912:A"}) {
        TEST_ASSERT_FALSE_MESSAGE(ValueSource::fromKey(bad, s), bad);
    }
}

void test_units() {
    TEST_ASSERT_EQUAL_STRING("°C", displayUnit("deg C").c_str());
    TEST_ASSERT_EQUAL_STRING("°C", displayUnit("  DEG   C ").c_str());
    TEST_ASSERT_EQUAL_STRING("°C", displayUnit("degC").c_str());
    TEST_ASSERT_EQUAL_STRING("°", displayUnit("deg").c_str());
    TEST_ASSERT_EQUAL_STRING("km/h", displayUnit("kph").c_str());
    TEST_ASSERT_EQUAL_STRING("kPa", displayUnit("kpa").c_str());
    TEST_ASSERT_EQUAL_STRING("%", displayUnit("%").c_str());
    TEST_ASSERT_EQUAL_STRING("", displayUnit("").c_str());
    TEST_ASSERT_EQUAL_STRING("Nm", displayUnit(" Nm ").c_str());

    TEST_ASSERT_EQUAL(0, decimalsForFactor(1));
    TEST_ASSERT_EQUAL(0, decimalsForFactor(5));
    TEST_ASSERT_EQUAL(1, decimalsForFactor(0.1));
    TEST_ASSERT_EQUAL(1, decimalsForFactor(0.5));
    TEST_ASSERT_EQUAL(2, decimalsForFactor(0.05));
    TEST_ASSERT_EQUAL(2, decimalsForFactor(0.01));
    TEST_ASSERT_EQUAL(3, decimalsForFactor(0.008));
    TEST_ASSERT_EQUAL(3, decimalsForFactor(0.0001));
    TEST_ASSERT_EQUAL(0, decimalsForFactor(0));
}

void test_json_number_is_exact() {
    JsonDocument doc;
    TEST_ASSERT_FALSE(deserializeJson(
        doc, R"({"a":0.1,"b":0.008,"c":-273.15,"d":123456789.123,"e":5,"f":0.0078125,"g":"x","h":1e-12,
                 "i":0.05,"j":1.8,"k":524.28,"l":1.00013e+06})"));
    // ArduinoJson itself returns 0.10000000149, 0.049999997, 1.8000001, ...
    TEST_ASSERT_TRUE(jsonNumber(doc["a"], 0) == 0.1);
    TEST_ASSERT_TRUE(jsonNumber(doc["b"], 0) == 0.008);
    TEST_ASSERT_TRUE(jsonNumber(doc["c"], 0) == -273.15);
    TEST_ASSERT_TRUE(jsonNumber(doc["i"], 0) == 0.05);
    TEST_ASSERT_TRUE(jsonNumber(doc["j"], 0) == 1.8);
    TEST_ASSERT_TRUE(jsonNumber(doc["k"], 0) == 524.28);
    TEST_ASSERT_TRUE(jsonNumber(doc["l"], 0) == 1000130.0);
    // Many digits: stored as double by ArduinoJson, may be one double step off.
    TEST_ASSERT_DOUBLE_WITHIN(1e-7, 123456789.123, jsonNumber(doc["d"], 0));
    TEST_ASSERT_TRUE(jsonNumber(doc["e"], 0) == 5.0);
    TEST_ASSERT_TRUE(jsonNumber(doc["f"], 0) == 0.0078125);
    TEST_ASSERT_TRUE(jsonNumber(doc["g"], 7) == 7.0);
    TEST_ASSERT_TRUE(jsonNumber(doc["missing"], 1) == 1.0);
    TEST_ASSERT_TRUE(jsonNumber(doc["h"], 0) == 1e-12);
}

void test_profile_meta() {
    std::string text = readRepoFile("profiles/me442/profile.json");
    ProfileMeta meta;
    std::string err;
    TEST_ASSERT_TRUE_MESSAGE(parseProfileMeta(text.data(), text.size(), meta, err), err.c_str());
    TEST_ASSERT_EQUAL_STRING("me442", meta.id.c_str());
    TEST_ASSERT_EQUAL(500000, meta.bitrate);
    TEST_ASSERT_TRUE(meta.autoBitrate);

    std::string updated;
    TEST_ASSERT_TRUE(updateProfileCan(text, 250000, false, "2026-12-08T10:00:00Z", updated, err));
    TEST_ASSERT_TRUE(parseProfileMeta(updated.data(), updated.size(), meta, err));
    TEST_ASSERT_EQUAL(250000, meta.bitrate);
    TEST_ASSERT_FALSE(meta.autoBitrate);
    TEST_ASSERT_NOT_EQUAL(std::string::npos, updated.find("\"sha256\""));  // other fields kept
    TEST_ASSERT_NOT_EQUAL(std::string::npos, updated.find("2026-12-08T10:00:00Z"));

    const std::string future = R"({"schema":2,"id":"x"})";
    TEST_ASSERT_FALSE(parseProfileMeta(future.data(), future.size(), meta, err));
    TEST_ASSERT_NOT_EQUAL(std::string::npos, err.find("newer"));

    // Only the bitrates the console and the Profiles tab offer; kbit/s by mistake fails.
    for (const char* bad : {R"({"schema":1,"id":"x","can":{"bitrate":125000000}})",
                            R"({"schema":1,"id":"x","can":{"bitrate":250}})",
                            R"({"schema":1,"id":"x","can":{"bitrate":"250000"}})",
                            R"({"schema":1,"id":"x","can":{"bitrate":-500000}})"}) {
        TEST_ASSERT_FALSE_MESSAGE(parseProfileMeta(bad, strlen(bad), meta, err), bad);
        TEST_ASSERT_NOT_EQUAL(std::string::npos, err.find("bitrate"));
    }
    for (uint32_t ok : kCanBitrates) {
        const std::string good = R"({"schema":1,"id":"x","can":{"bitrate":)" + std::to_string(ok) + "}}";
        TEST_ASSERT_TRUE_MESSAGE(parseProfileMeta(good.data(), good.size(), meta, err), err.c_str());
        TEST_ASSERT_EQUAL(ok, meta.bitrate);
    }
    const std::string none = R"({"schema":1,"id":"x"})";
    TEST_ASSERT_TRUE(parseProfileMeta(none.data(), none.size(), meta, err));
    TEST_ASSERT_EQUAL(500000, meta.bitrate);
    TEST_ASSERT_FALSE(updateProfileCan(text, 800000, false, "", updated, err));
}

void test_profile_summary_and_names() {
    std::string text = readRepoFile("profiles/me442/profile.json");
    ProfileSummary s;
    std::string err;
    TEST_ASSERT_TRUE_MESSAGE(parseProfileSummary(text.data(), text.size(), s, err), err.c_str());
    TEST_ASSERT_EQUAL_STRING("ME442 (MX-5 NB)", s.meta.name.c_str());
    TEST_ASSERT_TRUE(s.hasSource);
    TEST_ASSERT_EQUAL_STRING("ME1_4.dbc", s.fileName.c_str());
    TEST_ASSERT_EQUAL(3285, s.size);
    TEST_ASSERT_EQUAL_STRING("2026-12-07T22:15:15Z", s.updatedAt.c_str());

    // A profile of own signals only has no source.
    const std::string own = R"({"schema":1,"id":"bare","name":"Bare ECU","can":{"bitrate":1000000,"bitrateMode":"fixed"}})";
    TEST_ASSERT_TRUE(parseProfileSummary(own.data(), own.size(), s, err));
    TEST_ASSERT_FALSE(s.hasSource);
    TEST_ASSERT_EQUAL(1000000, s.meta.bitrate);
    TEST_ASSERT_FALSE(s.meta.autoBitrate);
    const std::string bad = R"({"schema":1,"name":"no id"})";
    TEST_ASSERT_FALSE(parseProfileSummary(bad.data(), bad.size(), s, err));

    TEST_ASSERT_TRUE(isValidProfileId("emu_black-2"));
    TEST_ASSERT_TRUE(isValidProfileId(std::string(32, 'a')));
    TEST_ASSERT_FALSE(isValidProfileId(std::string(33, 'a')));
    TEST_ASSERT_FALSE(isValidProfileId(""));
    TEST_ASSERT_FALSE(isValidProfileId("EMU"));
    TEST_ASSERT_FALSE(isValidProfileId("../x"));
    TEST_ASSERT_FALSE(isValidProfileId("a b"));
    for (const char* f : {"profile.json", "signals.json", "mapping.json", "source.dbc"}) TEST_ASSERT_TRUE(isProfileFileName(f));
    for (const char* f : {"index.json", "commit.json", "source.dbc.new", "../mapping.json", ""}) TEST_ASSERT_FALSE(isProfileFileName(f));
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_scanner_streams_array_elements);
    RUN_TEST(test_scanner_rejects_bad_input);
    RUN_TEST(test_shared_signal_vectors);
    RUN_TEST(test_me442_runtime);
    RUN_TEST(test_shared_me442_frame_vectors);
    RUN_TEST(test_multiplexed_signals);
    RUN_TEST(test_overrides_and_conversion);
    RUN_TEST(test_override_moves_signal_to_another_message);
    RUN_TEST(test_lambda_target_channel);
    RUN_TEST(test_manual_signal);
    RUN_TEST(test_missing_signal_and_unmapped_channel);
    RUN_TEST(test_capacity_limit);
    RUN_TEST(test_bad_signals_json_is_an_error);
    RUN_TEST(test_value_keys);
    RUN_TEST(test_units);
    RUN_TEST(test_json_number_is_exact);
    RUN_TEST(test_profile_meta);
    RUN_TEST(test_profile_summary_and_names);
    return UNITY_END();
}
