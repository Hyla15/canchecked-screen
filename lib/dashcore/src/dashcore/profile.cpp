#include "profile.h"

#include <ArduinoJson.h>

#include <cstring>

#include "json_number.h"

namespace dash {
namespace {

bool parseOrder(const char* s, ByteOrder& out) {
    if (s == nullptr) return false;
    if (std::strcmp(s, "intel") == 0) {
        out = ByteOrder::Intel;
        return true;
    }
    if (std::strcmp(s, "motorola") == 0) {
        out = ByteOrder::Motorola;
        return true;
    }
    return false;
}

bool parseType(const char* s, ValueType& out) {
    if (s == nullptr || std::strcmp(s, "int") == 0) {
        out = ValueType::Integer;
        return true;
    }
    if (std::strcmp(s, "float32") == 0) {
        out = ValueType::Float32;
        return true;
    }
    if (std::strcmp(s, "float64") == 0) {
        out = ValueType::Float64;
        return true;
    }
    return false;
}

// Reads start/len/order/signed/type/factor/offset. All but type are required.
bool parseLayout(JsonObjectConst s, SignalLayout& l, std::string& err) {
    if (!s["start"].is<int>() || !s["len"].is<int>()) {
        err = "missing start or len";
        return false;
    }
    int start = s["start"].as<int>();
    int len = s["len"].as<int>();
    if (start < 0 || start > 63 || len < 1 || len > 64) {
        err = "start or len out of range";
        return false;
    }
    l.startBit = uint16_t(start);
    l.length = uint8_t(len);
    if (!parseOrder(s["order"].as<const char*>(), l.order)) {
        err = "invalid order";
        return false;
    }
    if (!parseType(s["type"].as<const char*>(), l.type)) {
        err = "invalid type";
        return false;
    }
    l.isSigned = s["signed"] | false;
    l.factor = jsonNumber(s["factor"], 1.0);
    l.offset = jsonNumber(s["offset"], 0.0);
    // A layout that runs past bit 63 is accepted here, like in the DBC parser; it never
    // decodes and buildRuntime() reports it.
    return true;
}

bool parseRef(JsonObjectConst o, SignalRef& ref) {
    const char* name = o["signal"].as<const char*>();
    if (!o["msg"].is<uint32_t>() || name == nullptr || *name == 0) return false;
    ref.msg = o["msg"].as<uint32_t>();
    ref.ext = o["ext"] | false;
    ref.signal = name;
    return true;
}

bool checkSchema(JsonObjectConst root, const char* what, std::string& err) {
    int schema = root["schema"] | kProfileSchema;
    if (schema > kProfileSchema) {
        err = std::string(what) + " was written by newer firmware (schema " +
              std::to_string(schema) + ")";
        return false;
    }
    return true;
}

bool deserialize(JsonDocument& doc, const char* json, size_t len, const char* what,
                 std::string& err) {
    DeserializationError e = deserializeJson(doc, json, len);
    if (e) {
        err = std::string(what) + ": " + e.c_str();
        return false;
    }
    if (!doc.is<JsonObject>()) {
        err = std::string(what) + ": not a JSON object";
        return false;
    }
    return true;
}

}  // namespace

constexpr const char* kBitrateProblem = "profile.json: the CAN bitrate must be 125000, 250000, 500000 or 1000000";

bool parseProfileMeta(const char* json, size_t len, ProfileMeta& out, std::string& err) {
    JsonDocument doc;
    if (!deserialize(doc, json, len, "profile.json", err)) return false;
    JsonObjectConst root = doc.as<JsonObjectConst>();
    if (!checkSchema(root, "profile.json", err)) return false;
    out = ProfileMeta{};
    out.id = root["id"] | "";
    out.name = root["name"] | "";
    if (out.id.empty()) {
        err = "profile.json: missing id";
        return false;
    }
    if (out.name.empty()) out.name = out.id;
    JsonObjectConst can = root["can"];
    out.bitrate = can["bitrate"] | 500000u;
    if (!can["bitrate"].isNull() && (!can["bitrate"].is<uint32_t>() || !isCanBitrate(out.bitrate))) {
        err = kBitrateProblem;
        return false;
    }
    const char* mode = can["bitrateMode"] | "auto";
    out.autoBitrate = std::strcmp(mode, "fixed") != 0;
    return true;
}

bool parseProfileSummary(const char* json, size_t len, ProfileSummary& out, std::string& err) {
    out = ProfileSummary{};
    if (!parseProfileMeta(json, len, out.meta, err)) return false;
    JsonDocument doc;
    deserializeJson(doc, json, len);  // parsed fine above
    JsonObjectConst root = doc.as<JsonObjectConst>();
    out.createdAt = root["createdAt"] | "";
    out.updatedAt = root["updatedAt"] | "";
    JsonObjectConst src = root["source"];
    out.hasSource = !src.isNull();
    if (out.hasSource) {
        out.fileName = src["fileName"] | "";
        out.version = src["version"] | "";
        out.size = src["size"] | 0u;
    }
    return true;
}

bool isValidProfileId(const std::string& id) {
    if (id.empty() || id.size() > 32) return false;
    for (char c : id) {
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) return false;
    }
    return true;
}

bool isProfileFileName(const std::string& name) {
    return name == "profile.json" || name == "signals.json" || name == "mapping.json" ||
           name == "source.dbc";
}

bool updateProfileCan(const std::string& profileJson, uint32_t bitrate, bool autoBitrate,
                      const char* updatedAtIso, std::string& out, std::string& err) {
    if (!isCanBitrate(bitrate)) {
        err = kBitrateProblem;
        return false;
    }
    JsonDocument doc;
    if (!deserialize(doc, profileJson.data(), profileJson.size(), "profile.json", err)) {
        return false;
    }
    doc["can"]["bitrate"] = bitrate;
    doc["can"]["bitrateMode"] = autoBitrate ? "auto" : "fixed";
    if (updatedAtIso != nullptr && *updatedAtIso) doc["updatedAt"] = updatedAtIso;
    out.clear();
    serializeJsonPretty(doc, out);
    out.push_back('\n');
    return true;
}

bool parseMapping(const char* json, size_t len, ProfileMapping& out,
                  std::vector<std::string>& warnings, std::string& err) {
    JsonDocument doc;
    if (!deserialize(doc, json, len, "mapping.json", err)) return false;
    JsonObjectConst root = doc.as<JsonObjectConst>();
    if (!checkSchema(root, "mapping.json", err)) return false;
    out = ProfileMapping{};

    for (JsonPairConst kv : root["channels"].as<JsonObjectConst>()) {
        Channel ch;
        if (!channelFromId(kv.key().c_str(), ch)) {
            warnings.push_back(std::string("mapping.json: unknown channel '") + kv.key().c_str() +
                               "' ignored");
            continue;
        }
        JsonObjectConst m = kv.value().as<JsonObjectConst>();
        if (m.isNull()) continue;  // explicitly unmapped
        ChannelMapping& cm = out.channels[size_t(ch)];
        if (!parseRef(m, cm.ref)) {
            warnings.push_back(std::string("mapping.json: channel '") + kv.key().c_str() +
                               "' has no valid signal reference");
            continue;
        }
        JsonObjectConst conv = m["convert"];
        if (!conv.isNull()) {
            cm.convert.scale = jsonNumber(conv["scale"], 1.0);
            cm.convert.offset = jsonNumber(conv["offset"], 0.0);
        }
        cm.mapped = true;
    }

    for (JsonObjectConst o : root["overrides"].as<JsonArrayConst>()) {
        SignalOverride ov;
        if (!parseRef(o, ov.ref)) {
            warnings.push_back("mapping.json: override without a valid signal reference ignored");
            continue;
        }
        JsonObjectConst set = o["set"];
        if (set["start"].is<int>()) {
            ov.layout.startBit = uint16_t(set["start"].as<int>());
            ov.fields |= SignalOverride::kStart;
        }
        if (set["len"].is<int>()) {
            ov.layout.length = uint8_t(set["len"].as<int>());
            ov.fields |= SignalOverride::kLength;
        }
        if (set["order"].is<const char*>() && parseOrder(set["order"].as<const char*>(), ov.layout.order)) {
            ov.fields |= SignalOverride::kOrder;
        }
        if (set["signed"].is<bool>()) {
            ov.layout.isSigned = set["signed"].as<bool>();
            ov.fields |= SignalOverride::kSigned;
        }
        if (set["type"].is<const char*>() && parseType(set["type"].as<const char*>(), ov.layout.type)) {
            ov.fields |= SignalOverride::kType;
        }
        if (set["factor"].is<double>()) {
            ov.layout.factor = jsonNumber(set["factor"], 1.0);
            ov.fields |= SignalOverride::kFactor;
        }
        if (set["offset"].is<double>()) {
            ov.layout.offset = jsonNumber(set["offset"], 0.0);
            ov.fields |= SignalOverride::kOffset;
        }
        if (set["unit"].is<const char*>()) {
            ov.unit = set["unit"].as<const char*>();
            ov.fields |= SignalOverride::kUnit;
        }
        if (!set["msg"].isNull()) {
            const bool ext = set["ext"] | false;
            const uint32_t id = set["msg"].is<uint32_t>() ? set["msg"].as<uint32_t>() : 0xFFFFFFFFu;
            if (id <= (ext ? 0x1FFFFFFFu : 0x7FFu)) {
                ov.msg = id;
                ov.ext = ext;
                ov.fields |= SignalOverride::kMessage;
            } else {
                warnings.push_back("mapping.json: override of " + ov.ref.signal +
                                   ": invalid message identifier ignored");
            }
        }
        out.overrides.push_back(ov);
    }

    for (JsonObjectConst o : root["manual"].as<JsonArrayConst>()) {
        SignalDef def;
        std::string why;
        if (!parseRef(o, def.ref) || !parseLayout(o["def"], def.layout, why)) {
            warnings.push_back("mapping.json: manual signal ignored: " +
                               (why.empty() ? std::string("no valid signal reference") : why));
            continue;
        }
        def.dlc = uint8_t(o["dlc"] | 8);
        def.unit = o["def"]["unit"] | "";
        out.manual.push_back(def);
    }
    return true;
}

void applyOverride(SignalDef& def, const SignalOverride& ov) {
    SignalLayout& l = def.layout;
    if (ov.fields & SignalOverride::kStart) l.startBit = ov.layout.startBit;
    if (ov.fields & SignalOverride::kLength) l.length = ov.layout.length;
    if (ov.fields & SignalOverride::kOrder) l.order = ov.layout.order;
    if (ov.fields & SignalOverride::kSigned) l.isSigned = ov.layout.isSigned;
    if (ov.fields & SignalOverride::kType) l.type = ov.layout.type;
    if (ov.fields & SignalOverride::kFactor) l.factor = ov.layout.factor;
    if (ov.fields & SignalOverride::kOffset) l.offset = ov.layout.offset;
    if (ov.fields & SignalOverride::kUnit) def.unit = ov.unit;
    if (ov.fields & SignalOverride::kMessage) {
        def.moved = true;
        def.movedMsg = ov.msg;
        def.movedExt = ov.ext;
    }
}

bool loadSignals(ByteSource& signalsJson, const std::vector<SignalRef>& wanted,
                 std::vector<SignalDef>& found, std::string& err) {
    found.clear();

    // Only the fields needed for decoding; comments and value tables can be large.
    JsonDocument filter;
    filter["id"] = true;
    filter["ext"] = true;
    filter["dlc"] = true;
    JsonObject sf = filter["signals"].add<JsonObject>();
    for (const char* f : {"name", "start", "len", "order", "signed", "type", "factor", "offset",
                          "unit", "mux"}) {
        sf[f] = true;
    }

    JsonDocument doc;
    auto onMessage = [&](const std::string& text) -> bool {
        DeserializationError e =
            deserializeJson(doc, text.data(), text.size(), DeserializationOption::Filter(filter));
        if (e) {
            err = std::string("signals.json: ") + e.c_str();
            return false;
        }
        JsonObjectConst m = doc.as<JsonObjectConst>();
        if (!m["id"].is<uint32_t>()) {
            err = "signals.json: message without id";
            return false;
        }
        const uint32_t key = messageKey(m["id"].as<uint32_t>(), m["ext"] | false);
        JsonArrayConst sigs = m["signals"];

        for (const SignalRef& ref : wanted) {
            if (ref.key() != key) continue;
            for (JsonObjectConst s : sigs) {
                const char* name = s["name"];
                if (name == nullptr || ref.signal != name) continue;
                SignalDef def;
                def.ref = ref;
                def.dlc = uint8_t(m["dlc"] | 8);
                std::string why;
                if (!parseLayout(s, def.layout, why)) {
                    err = "signals.json: " + ref.signal + ": " + why;
                    return false;
                }
                def.unit = s["unit"] | "";
                JsonObjectConst mux = s["mux"];
                const char* sw = mux["switch"];
                if (sw != nullptr) {
                    def.muxed = true;
                    def.muxValue = mux["value"] | 0u;
                    bool haveMuxer = false;
                    for (JsonObjectConst ms : sigs) {
                        const char* mn = ms["name"];
                        if (mn != nullptr && std::strcmp(mn, sw) == 0) {
                            haveMuxer = parseLayout(ms, def.muxLayout, why);
                            break;
                        }
                    }
                    if (!haveMuxer) {
                        err = "signals.json: " + ref.signal + ": multiplexor " + sw + " not found";
                        return false;
                    }
                }
                found.push_back(def);
                break;
            }
        }
        return true;
    };

    bool haveMessages = false;
    if (!forEachArrayElement(signalsJson, "messages", onMessage, haveMessages, err)) {
        if (err.rfind("signals.json", 0) != 0) err = "signals.json: " + err;
        return false;
    }
    if (!haveMessages) {
        err = "signals.json: no messages";
        return false;
    }
    return true;
}

}  // namespace dash
