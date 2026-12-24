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
#include <dashcore/json_doc.h>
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

// The switch is compared as its bits are, and a correction of where it is counts for the signals that hang on it. The same
// cases for the web page: test/js/can.test.mjs.
void test_the_switch_of_a_multiplexed_signal() {
    const std::string scaled = R"({"schema":1,"messages":[{"id":5,"name":"Mx","dlc":8,"signals":[
      {"name":"Mode","start":0,"len":8,"order":"intel","signed":true,"type":"int","factor":0.5,"offset":3,"unit":"","mux":{"role":"multiplexor"}},
      {"name":"A","start":16,"len":8,"order":"intel","signed":false,"type":"int","factor":1,"offset":0,"unit":"","mux":{"switch":"Mode","value":200}}]}]})";
    const ValueSource a = ValueSource::ofSignal(SignalRef{5, false, "A"});
    ProfileRuntime rt;
    buildFrom(R"({"schema":1,"channels":{}})", scaled, {a}, rt);
    ValueTable values(2);
    TEST_ASSERT_EQUAL(1, rt.table.decode(makeFrame(5, false, "C8 07 2A 00"), values, 10));  // 0xC8 is 200, or -56 with its sign
    assertClose(42, values.read(0, 10, 500).value, "A");
    TEST_ASSERT_EQUAL(0, rt.table.decode(makeFrame(5, false, "07 C8 2A 00"), values, 20));

    ProfileRuntime moved;
    buildFrom(R"({"schema":1,"channels":{},"overrides":[{"msg":5,"signal":"Mode","set":{"start":8,"factor":2}}]})", scaled, {a}, moved);
    TEST_ASSERT_EQUAL(0, moved.table.decode(makeFrame(5, false, "C8 07 2A 00"), values, 30));
    TEST_ASSERT_EQUAL(1, moved.table.decode(makeFrame(5, false, "07 C8 2A 00"), values, 40));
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

// --- Error paths of the files ---------------------------------------------------------

// Runs the scanner over `json` and returns its error text ("" = fine). `captured` gets the
// elements of "messages".
static std::string scanError(const std::string& json, std::vector<std::string>* captured = nullptr) {
    MemorySource src(json);
    std::string err;
    bool found = false;
    const bool ok = forEachArrayElement(
        src, "messages",
        [&](const std::string& e) {
            if (captured) captured->push_back(e);
            return true;
        },
        found, err);
    if (ok) return "";
    TEST_ASSERT_FALSE(err.empty());
    return err;
}

void test_scanner_names_the_problem() {
    TEST_ASSERT_EQUAL_STRING("", scanError("{}").c_str());
    TEST_ASSERT_EQUAL_STRING("", scanError("{\"messages\": []}").c_str());
    TEST_ASSERT_EQUAL_STRING("expected '{'", scanError("").c_str());
    TEST_ASSERT_EQUAL_STRING("expected a string", scanError("{messages: []}").c_str());
    TEST_ASSERT_EQUAL_STRING("unterminated string", scanError("{\"mess").c_str());
    TEST_ASSERT_EQUAL_STRING("unterminated string", scanError("{\"mess\\").c_str());
    TEST_ASSERT_EQUAL_STRING("expected ':'", scanError("{\"messages\" []}").c_str());
    TEST_ASSERT_EQUAL_STRING("expected '['", scanError("{\"messages\": 1}").c_str());
    TEST_ASSERT_EQUAL_STRING("expected a value", scanError("{\"messages\": [,]}").c_str());
    TEST_ASSERT_EQUAL_STRING("expected a value", scanError("{\"other\": }").c_str());
    TEST_ASSERT_EQUAL_STRING("unexpected end of input", scanError("{\"other\":").c_str());
    TEST_ASSERT_EQUAL_STRING("unexpected end of input", scanError("{\"messages\": [{\"a\": 1").c_str());
    TEST_ASSERT_EQUAL_STRING("mismatched bracket", scanError("{\"messages\": [{\"a\": 1]]}").c_str());
    TEST_ASSERT_EQUAL_STRING("expected ',' or ']'", scanError("{\"messages\": [1 2]}").c_str());
    TEST_ASSERT_EQUAL_STRING("expected ',' or '}'", scanError("{\"messages\": [1] \"b\": 2}").c_str());
    // Strings that end in the middle, also after a backslash, at the top level and inside.
    TEST_ASSERT_EQUAL_STRING("unterminated string", scanError("{\"messages\": [\"abc").c_str());
    TEST_ASSERT_EQUAL_STRING("unterminated string", scanError("{\"messages\": [\"abc\\").c_str());
    TEST_ASSERT_EQUAL_STRING("unterminated string", scanError("{\"messages\": [{\"a\\").c_str());
}

void test_scanner_escapes() {
    std::vector<std::string> got;
    // Escaped quotes and backslashes in a key and in a string element.
    TEST_ASSERT_EQUAL_STRING("", scanError("{\"a\\\"b\\\\\": \"x\\\"]\", \"messages\": [\"p\\\"q\\\\\", \"\\u00e9\"]}", &got).c_str());
    TEST_ASSERT_EQUAL(2, got.size());
    TEST_ASSERT_EQUAL_STRING("\"p\\\"q\\\\\"", got[0].c_str());
    TEST_ASSERT_EQUAL_STRING("\"\\u00e9\"", got[1].c_str());

    const std::string text = "\"q\\\"\\\\\\n\" 12";
    MemorySource src(text);
    JsonScanner sc(src);
    std::string key;
    TEST_ASSERT_TRUE(sc.readString(key));
    TEST_ASSERT_EQUAL_STRING("q\"\\\\n", key.c_str());  // \" and \\ are read, \n stays as written
    std::string number;
    TEST_ASSERT_TRUE(sc.captureValue(&number));
    TEST_ASSERT_EQUAL_STRING("12", number.c_str());
}

void test_scanner_limits_the_size_of_a_value() {
    for (const char* text : {"[1,2,3,4,5,6]", "\"123456789012\"", "123456789012", "{\"a\":\"\\\\\\\\\\\\\"}"}) {
        const std::string json = text;
        MemorySource src(json);
        JsonScanner sc(src, 8);
        TEST_ASSERT_FALSE_MESSAGE(sc.captureValue(nullptr), text);
        TEST_ASSERT_EQUAL_STRING("value too large", sc.error().c_str());
    }
    const std::string fits = "[1,2,34]";
    MemorySource src(fits);
    JsonScanner sc(src, 8);
    TEST_ASSERT_TRUE(sc.captureValue(nullptr));

    // A name as well: signals.json can be a string of 4 MB.
    std::string name;
    const std::string keys = "\"12345678\" \"123456789\"";
    MemorySource names(keys);
    JsonScanner nameScanner(names, 8);
    TEST_ASSERT_TRUE(nameScanner.readString(name));
    TEST_ASSERT_EQUAL_STRING("12345678", name.c_str());
    TEST_ASSERT_FALSE(nameScanner.readString(name));
    TEST_ASSERT_EQUAL_STRING("value too large", nameScanner.error().c_str());
}

void test_a_message_that_is_there_twice() {
    std::string json = R"({"messages":[)";
    for (int i = 0; i < 1000; ++i) {
        json += R"({"id":1,"dlc":8,"signals":[{"name":"S","start":0,"len":8,"order":"intel","factor":)" + std::to_string(i + 1) + "}]},";
    }
    json.back() = ']';
    json += '}';
    MemorySource src(json);
    std::vector<SignalDef> defs;
    std::string err;
    TEST_ASSERT_TRUE_MESSAGE(loadSignals(src, {SignalRef{1, false, "S"}}, defs, err), err.c_str());
    TEST_ASSERT_EQUAL(1, defs.size());
    TEST_ASSERT_EQUAL_DOUBLE(1, defs[0].layout.factor);  // the first counts
}

// mapping.json with an object of `members` members, under names of their own.
std::string mappingWith(int members) {
    std::string json = R"({"schema":1,"later":{)";
    for (int i = 0; i < members; ++i) json += "\"k" + std::to_string(i) + "\":{\"a:b\":'c:\\'d'},";
    json.back() = '}';
    return json + "}";
}

void test_an_object_with_thousands_of_members_is_refused() {
    ProfileMapping map;
    std::vector<std::string> warnings;
    std::string err;
    std::string json = mappingWith(300);
    TEST_ASSERT_TRUE_MESSAGE(parseMapping(json.data(), json.size(), map, warnings, err), err.c_str());
    json = mappingWith(301);
    TEST_ASSERT_FALSE(parseMapping(json.data(), json.size(), map, warnings, err));
    TEST_ASSERT_EQUAL_STRING("mapping.json: an object in it has more than 300 members", err.c_str());
}

void test_no_more_warnings_than_someone_reads() {
    std::string json = R"({"overrides":[)";
    for (int i = 0; i < 5000; ++i) json += "{},";
    json.back() = ']';
    json += '}';
    ProfileMapping map;
    std::vector<std::string> warnings;
    std::string err;
    TEST_ASSERT_TRUE_MESSAGE(parseMapping(json.data(), json.size(), map, warnings, err), err.c_str());
    TEST_ASSERT_EQUAL(kMaxWarnings + 1, warnings.size());
    TEST_ASSERT_EQUAL_STRING("mapping.json: override without a valid signal reference ignored", warnings[kMaxWarnings - 1].c_str());
    TEST_ASSERT_EQUAL_STRING("There is more wrong than these.", warnings.back().c_str());

    // And none that is a page long.
    warnings.clear();
    json = R"({"channels":{")" + std::string(5000, 'x') + R"(":{}}})";
    TEST_ASSERT_TRUE_MESSAGE(parseMapping(json.data(), json.size(), map, warnings, err), err.c_str());
    TEST_ASSERT_EQUAL(1, warnings.size());
    TEST_ASSERT_EQUAL(300, warnings[0].size());
}

void test_scanner_stops_when_an_element_is_refused() {
    const std::string json = "{\"messages\": [1, 2, 3]}";
    MemorySource src(json);
    std::string err;
    bool found = false;
    int seen = 0;
    TEST_ASSERT_FALSE(forEachArrayElement(src, "messages", [&](const std::string&) { return ++seen < 2; }, found, err));
    TEST_ASSERT_EQUAL(2, seen);
    TEST_ASSERT_EQUAL_STRING("element rejected", err.c_str());
}

// loadSignals of one signal, message 1 "S": the error text, or "" when it loads.
static std::string signalsError(const std::string& json) {
    MemorySource src(json);
    std::vector<SignalDef> found;
    std::string err;
    if (!loadSignals(src, {SignalRef{1, false, "S"}}, found, err)) return err;
    return "";
}

static std::string withSignal(const std::string& fields) {
    return R"({"schema":1,"messages":[{"id":1,"signals":[{"name":"S",)" + fields + "}]}]}";
}

void test_signals_json_errors_name_the_signal() {
    TEST_ASSERT_EQUAL_STRING("", signalsError(withSignal(R"("start":0,"len":8,"order":"intel")")).c_str());
    const char* const kinds[][2] = {
        {R"("len":8,"order":"intel")", "signals.json: S: missing start or len"},
        {R"("start":"0","len":8,"order":"intel")", "signals.json: S: missing start or len"},
        {R"("start":64,"len":8,"order":"intel")", "signals.json: S: start or len out of range"},
        {R"("start":-1,"len":8,"order":"intel")", "signals.json: S: start or len out of range"},
        {R"("start":0,"len":0,"order":"intel")", "signals.json: S: start or len out of range"},
        {R"("start":0,"len":65,"order":"intel")", "signals.json: S: start or len out of range"},
        {R"("start":0,"len":8)", "signals.json: S: invalid order"},
        {R"("start":0,"len":8,"order":"little")", "signals.json: S: invalid order"},
        {R"("start":0,"len":8,"order":"intel","type":"double")", "signals.json: S: invalid type"},
        {R"("start":0,"len":8,"order":"intel","mux":{"switch":"M","value":1})",
         "signals.json: S: multiplexor M not found"},
    };
    for (const auto& k : kinds) TEST_ASSERT_EQUAL_STRING(k[1], signalsError(withSignal(k[0])).c_str());

    // A multiplexor that is there but makes no sense.
    const std::string badMux =
        R"({"messages":[{"id":1,"signals":[{"name":"M","start":99,"len":8,"order":"intel"},
            {"name":"S","start":0,"len":8,"order":"intel","mux":{"switch":"M","value":1}}]}]})";
    TEST_ASSERT_EQUAL_STRING("signals.json: S: multiplexor M not found", signalsError(badMux).c_str());

    TEST_ASSERT_EQUAL_STRING("signals.json: message without id", signalsError(R"({"messages":[{"name":"x"}]})").c_str());
    TEST_ASSERT_EQUAL_STRING("signals.json: no messages", signalsError(R"({"schema":1})").c_str());
    TEST_ASSERT_EQUAL_STRING("signals.json: expected '{'", signalsError("").c_str());
    // Brackets that match, but no JSON inside.
    TEST_ASSERT_EQUAL_STRING("signals.json: InvalidInput", signalsError(R"({"messages":[{id}]})").c_str());
    // Other messages are not looked at, so what is wrong in them does not matter.
    TEST_ASSERT_EQUAL_STRING("", signalsError(R"({"messages":[{"id":2,"signals":[{"name":"S"}]}]})").c_str());
}

void test_float_signals() {
    const std::string signals = R"({"messages":[
      {"id":1,"signals":[{"name":"F","start":0,"len":32,"order":"intel","type":"float32","factor":2}]},
      {"id":2,"signals":[{"name":"D","start":0,"len":64,"order":"intel","type":"float64"}]}]})";
    const ValueSource f = ValueSource::ofSignal({1, false, "F"}), d = ValueSource::ofSignal({2, false, "D"});
    ProfileRuntime rt;
    buildFrom(R"({"channels":{}})", signals, {f, d}, rt);
    TEST_ASSERT_EQUAL(0, rt.warnings.size());
    ValueTable values(2);
    rt.table.decode(makeFrame(1, false, "00 00 C0 3F"), values, 5);              // 1.5f
    rt.table.decode(makeFrame(2, false, "00 00 00 00 00 00 D0 BF"), values, 5);  // -0.25
    assertClose(3.0, values.read(size_t(rt.catalog.find(f)), 5, 500).value, "F");
    assertClose(-0.25, values.read(size_t(rt.catalog.find(d)), 5, 500).value, "D");
    // Not a number, or more than a float holds (1e300): no reading, the last one goes stale.
    TEST_ASSERT_EQUAL(0, rt.table.decode(makeFrame(1, false, "00 00 C0 7F"), values, 600));
    TEST_ASSERT_EQUAL(0, rt.table.decode(makeFrame(2, false, "9C 75 00 88 3C E4 37 7E"), values, 600));
    for (const ValueSource& s : {f, d}) {
        TEST_ASSERT_TRUE(values.read(size_t(rt.catalog.find(s)), 600, 500).state == ValueState::Stale);
    }
}

void test_signal_outside_the_frame_is_reported() {
    // A layout that runs past bit 63 loads, never decodes and is reported.
    const ValueSource s = ValueSource::ofSignal({1, false, "S"});
    ProfileRuntime rt;
    buildFrom(R"({"channels":{}})", withSignal(R"("start":60,"len":8,"order":"intel")"), {s}, rt);
    TEST_ASSERT_EQUAL(1, rt.warnings.size());
    TEST_ASSERT_EQUAL_STRING("Value 1:S: signal S does not fit in 8 bytes.", rt.warnings[0].c_str());
    TEST_ASSERT_FALSE(rt.catalog[0].available);
    TEST_ASSERT_EQUAL(0, rt.table.entryCount());
}

void test_every_field_can_be_overridden() {
    const std::string mapping = R"({"schema":1,"overrides":[{"msg":1,"signal":"S","set":
        {"start":8,"len":16,"order":"motorola","signed":true,"type":"float32","factor":0.5,"offset":-40,"unit":"bar"}}]})";
    ProfileMapping m;
    std::vector<std::string> warnings;
    std::string err;
    TEST_ASSERT_TRUE(parseMapping(mapping.data(), mapping.size(), m, warnings, err));
    TEST_ASSERT_EQUAL(0, warnings.size());
    TEST_ASSERT_EQUAL(1, m.overrides.size());
    TEST_ASSERT_EQUAL_HEX16(0xFF, m.overrides[0].fields);  // all but the message

    SignalDef def;
    def.ref = {1, false, "S"};
    def.unit = "kPa";
    applyOverride(def, m.overrides[0]);
    TEST_ASSERT_EQUAL(8, def.layout.startBit);
    TEST_ASSERT_EQUAL(16, def.layout.length);
    TEST_ASSERT_TRUE(def.layout.order == ByteOrder::Motorola);
    TEST_ASSERT_TRUE(def.layout.isSigned);
    TEST_ASSERT_TRUE(def.layout.type == ValueType::Float32);
    TEST_ASSERT_EQUAL_DOUBLE(0.5, def.layout.factor);
    TEST_ASSERT_EQUAL_DOUBLE(-40, def.layout.offset);
    TEST_ASSERT_EQUAL_STRING("bar", def.unit.c_str());
    TEST_ASSERT_FALSE(def.moved);

    // Fields that make no sense are left as the DBC has them.
    const std::string bad = R"({"overrides":[{"msg":1,"signal":"S","set":
        {"start":"8","len":null,"order":"big","signed":1,"type":"half","factor":"x","offset":null,"unit":5}}]})";
    TEST_ASSERT_TRUE(parseMapping(bad.data(), bad.size(), m, warnings, err));
    TEST_ASSERT_EQUAL_HEX16(0, m.overrides[0].fields);
}

void test_mapping_json_errors() {
    ProfileMapping m;
    std::vector<std::string> warnings;
    std::string err;
    const auto parse = [&](const std::string& json) {
        warnings.clear();
        err.clear();
        return parseMapping(json.data(), json.size(), m, warnings, err);
    };
    TEST_ASSERT_FALSE(parse("{\"channels\":"));
    TEST_ASSERT_EQUAL_STRING("mapping.json: IncompleteInput", err.c_str());
    TEST_ASSERT_FALSE(parse("[1]"));
    TEST_ASSERT_EQUAL_STRING("mapping.json: not a JSON object", err.c_str());
    TEST_ASSERT_FALSE(parse(R"({"schema":2})"));
    TEST_ASSERT_EQUAL_STRING("mapping.json was written by newer firmware (schema 2)", err.c_str());

    TEST_ASSERT_TRUE(parse(R"({"channels":{"rpm":null,"clt":{"msg":1},"iat":{"msg":-1,"signal":"I"},"map":{"msg":1,"signal":""}},
        "overrides":[{"signal":"S","set":{}}],
        "manual":[{"msg":1,"signal":"A"},{"signal":"B","def":{"start":0,"len":8,"order":"intel"}},
                  {"msg":1,"signal":"C","def":{"start":0,"len":80,"order":"intel"}},
                  {"msg":1,"signal":"D","def":{"start":0,"len":8,"order":"intel"}}]})"));
    const char* const expected[] = {
        "mapping.json: channel 'clt' has no valid signal reference",
        "mapping.json: channel 'iat' has no valid signal reference",
        "mapping.json: channel 'map' has no valid signal reference",
        "mapping.json: override without a valid signal reference ignored",
        "mapping.json: manual signal ignored: missing start or len",
        "mapping.json: manual signal ignored: no valid signal reference",
        "mapping.json: manual signal ignored: start or len out of range",
    };
    TEST_ASSERT_EQUAL(sizeof expected / sizeof expected[0], warnings.size());
    for (size_t i = 0; i < warnings.size(); ++i) TEST_ASSERT_EQUAL_STRING(expected[i], warnings[i].c_str());
    for (const ChannelMapping& c : m.channels) TEST_ASSERT_FALSE(c.mapped);
    TEST_ASSERT_EQUAL(0, m.overrides.size());
    TEST_ASSERT_EQUAL(1, m.manual.size());
    TEST_ASSERT_EQUAL_STRING("D", m.manual[0].ref.signal.c_str());
    TEST_ASSERT_EQUAL(8, m.manual[0].dlc);
}

void test_profile_json_errors() {
    ProfileMeta meta;
    ProfileSummary summary;
    std::string out, err;
    const std::string broken = "{\"id\":";
    TEST_ASSERT_FALSE(parseProfileMeta(broken.data(), broken.size(), meta, err));
    TEST_ASSERT_EQUAL_STRING("profile.json: IncompleteInput", err.c_str());
    TEST_ASSERT_FALSE(parseProfileSummary(broken.data(), broken.size(), summary, err));
    TEST_ASSERT_FALSE(updateProfileCan(broken, 500000, true, "", out, err));
    TEST_ASSERT_EQUAL_STRING("profile.json: IncompleteInput", err.c_str());
    const std::string list = "[]";
    TEST_ASSERT_FALSE(parseProfileMeta(list.data(), list.size(), meta, err));
    TEST_ASSERT_EQUAL_STRING("profile.json: not a JSON object", err.c_str());
    const std::string noId = R"({"name":"x"})";
    TEST_ASSERT_FALSE(parseProfileMeta(noId.data(), noId.size(), meta, err));
    TEST_ASSERT_EQUAL_STRING("profile.json: missing id", err.c_str());
    // Without a name the id is shown.
    const std::string noName = R"({"id":"emu"})";
    TEST_ASSERT_TRUE(parseProfileMeta(noName.data(), noName.size(), meta, err));
    TEST_ASSERT_EQUAL_STRING("emu", meta.name.c_str());
    // A "can" that is no object is replaced: what was chosen may not get lost.
    for (const char* can : {"1", "\"auto\"", "[500000]", "null"}) {
        const std::string odd = std::string(R"({"id":"emu","can":)") + can + "}";
        TEST_ASSERT_TRUE_MESSAGE(updateProfileCan(odd, 250000, false, "", out, err), can);
        TEST_ASSERT_TRUE_MESSAGE(parseProfileMeta(out.data(), out.size(), meta, err), err.c_str());
        TEST_ASSERT_EQUAL_MESSAGE(250000, meta.bitrate, can);
        TEST_ASSERT_FALSE_MESSAGE(meta.autoBitrate, can);
    }
    // Without a time, updatedAt stays as it was.
    const std::string dated = R"({"id":"emu","updatedAt":"2026-01-01T00:00:00Z"})";
    TEST_ASSERT_TRUE(updateProfileCan(dated, 250000, true, nullptr, out, err));
    TEST_ASSERT_NOT_EQUAL(std::string::npos, out.find("2026-01-01T00:00:00Z"));
    TEST_ASSERT_NOT_EQUAL(std::string::npos, out.find("\"auto\""));
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_scanner_streams_array_elements);
    RUN_TEST(test_scanner_rejects_bad_input);
    RUN_TEST(test_shared_signal_vectors);
    RUN_TEST(test_me442_runtime);
    RUN_TEST(test_shared_me442_frame_vectors);
    RUN_TEST(test_multiplexed_signals);
    RUN_TEST(test_the_switch_of_a_multiplexed_signal);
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
    RUN_TEST(test_scanner_names_the_problem);
    RUN_TEST(test_scanner_escapes);
    RUN_TEST(test_scanner_limits_the_size_of_a_value);
    RUN_TEST(test_a_message_that_is_there_twice);
    RUN_TEST(test_an_object_with_thousands_of_members_is_refused);
    RUN_TEST(test_no_more_warnings_than_someone_reads);
    RUN_TEST(test_scanner_stops_when_an_element_is_refused);
    RUN_TEST(test_signals_json_errors_name_the_signal);
    RUN_TEST(test_float_signals);
    RUN_TEST(test_signal_outside_the_frame_is_reported);
    RUN_TEST(test_every_field_can_be_overridden);
    RUN_TEST(test_mapping_json_errors);
    RUN_TEST(test_profile_json_errors);
    return UNITY_END();
}
