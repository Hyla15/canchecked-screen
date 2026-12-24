#include "maps.h"

#include <Arduino.h>

#include <algorithm>
#include <cmath>
#include <memory>

#include "app/app_state.h"
#include "app/lock.h"
#include "app/update_end.h"
#include "dashcore/map_file.h"
#include "dashcore/ms_time.h"
#include "storage/fs_util.h"

namespace maps {
namespace {

constexpr uint32_t kSaveEveryMs = 60 * 1000;
constexpr size_t kMostFiles = 8;  // also of maps that no page has any more

enum Look { Across, Up, Measured, Target, Trim, Warm, Looks };

struct Entry {
    std::string key, id;
    std::shared_ptr<const dash::MapOptions> options;
    dash::CorrectionMap map;
    int slots[Looks] = {-1, -1, -1, -1, -1, -1};
    double x = NAN, y = NAN;
    bool loaded = false;  // until then nothing is collected
    bool leaving = false;  // no page has it any more: saved for the last time
    uint8_t failed = 0;    // times that the last save did not work
    bool unread = false;   // its file is there but cannot be read: never written over
    std::string problem;
    uint32_t saved = 0;   // changes() of the map that is in the file
    uint32_t savedMs = 0;
};

SemaphoreHandle_t mutex = nullptr;      // of `entries`
SemaphoreHandle_t fileMutex = nullptr;  // of the files; taken before the other one
std::vector<std::unique_ptr<Entry>> entries;

constexpr uint8_t kMostFailed = 5;

std::string pathOf(const std::string& id) { return std::string(kDir) + "/" + id + ".map"; }

bool validId(const std::string& id) {
    return id.size() == 8 && std::all_of(id.begin(), id.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}

Entry* find(const std::string& key) {
    for (const auto& e : entries) {
        if (e->key == key && !e->leaving) return e.get();
    }
    return nullptr;
}

std::vector<std::string> storedIds() {
    std::vector<std::string> out;
    const std::string prefix = std::string(kDir) + "/";
    for (const std::string& path : storage::listDir(kDir)) {
        if (path.size() != prefix.size() + 12 || path.compare(0, prefix.size(), prefix) != 0 || path.compare(path.size() - 4, 4, ".map") != 0) continue;
        const std::string id = path.substr(prefix.size(), 8);
        if (validId(id)) out.push_back(id);
    }
    return out;
}

const char* unitName(dash::MixtureUnit u) { return u == dash::MixtureUnit::Afr ? "afr" : (u == dash::MixtureUnit::Lambda ? "lambda" : ""); }

// Reads the file of a map that has just come.
void load() {
    std::string id;
    {
        const app::Lock lock(mutex);
        const auto e = std::find_if(entries.begin(), entries.end(), [](const auto& it) { return !it->loaded; });
        if (e == entries.end()) return;
        id = (*e)->id;
    }
    const app::Lock files(fileMutex);
    std::string bytes;
    const storage::Found found = storage::readOwnFile(pathOf(id).c_str(), bytes);
    const app::Lock lock(mutex);
    for (const auto& e : entries) {
        if (e->id != id || e->loaded) continue;
        e->loaded = true;
        std::string err;
        e->unread = found == storage::Found::Unread;
        if (e->unread) {
            e->problem = "it cannot be read";
            app::logf("[map] %s cannot be read; it stays as it is, and what is collected now is not kept", pathOf(id).c_str());
        } else if (found == storage::Found::Yes && !dash::decodeMap(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size(), e->map, err)) {
            e->problem = err;
            app::logf("[map] %s: %s; it starts empty", pathOf(id).c_str(), err.c_str());
        }
        e->saved = e->map.changes();
        e->savedMs = millis();
    }
}

// There is room for so many: one that no page has makes way for a new one.
void makePlace(const std::string& id) {
    std::vector<std::string> ids = storedIds();
    if (std::find(ids.begin(), ids.end(), id) != ids.end() || ids.size() < kMostFiles) return;
    std::string gone;
    {
        const app::Lock lock(mutex);
        for (const std::string& old : ids) {
            if (std::any_of(entries.begin(), entries.end(), [&](const auto& e) { return e->id == old; })) continue;
            gone = old;
            break;
        }
    }
    if (gone.empty()) return;
    app::logf("[map] %s removed: no page has it any more", pathOf(gone).c_str());
    storage::removeFile(pathOf(gone).c_str());  // without the lock, as the screen looks at the maps in every update
}

// Saves one map that is due; `all`: whether or not its time has come. False when there was none.
bool saveOne(uint32_t nowMs, bool all) {
    const app::Lock files(fileMutex);
    std::string id;
    uint32_t changes = 0;
    std::vector<uint8_t> bytes;
    {
        const app::Lock lock(mutex);
        for (auto it = entries.begin(); it != entries.end();) {
            Entry& e = **it;
            const bool isNew = e.loaded && !e.unread && e.map.changes() != e.saved;
            if (e.leaving && !isNew) {
                it = entries.erase(it);
                continue;
            }
            if (isNew && (all || e.leaving || dash::msElapsed(nowMs, e.savedMs, kSaveEveryMs))) {
                id = e.id;
                changes = e.map.changes();
                bytes = dash::encodeMap(e.map);
                e.savedMs = nowMs;  // also when it fails: not again at once
                break;
            }
            ++it;
        }
    }
    if (id.empty()) return false;
    storage::makeDirs(kDir);
    makePlace(id);
    app::waitForUpdateEnd();
    const bool ok = storage::writeFileAtomic(pathOf(id).c_str(), bytes.data(), bytes.size());
    if (!ok) app::logf("[map] %s could not be saved", pathOf(id).c_str());
    const app::Lock lock(mutex);
    for (const auto& e : entries) {
        if (e->id != id) continue;
        if (ok) e->saved = changes;
        else if (e->leaving && ++e->failed >= kMostFailed) e->saved = changes;  // no page has it any more: not for ever
    }
    return true;
}

}  // namespace

void init() {
    mutex = xSemaphoreCreateMutex();
    fileMutex = xSemaphoreCreateMutex();
}

void configure(const app::Runtime& rt) {
    const dash::ValueCatalog& catalog = rt.profile.catalog;
    const app::Lock lock(mutex);
    std::vector<std::string> keys;
    for (const auto& options : rt.screen.maps()) {
        const dash::MapMeasures& m = options->measures;
        const std::string key = m.key();
        keys.push_back(key);
        auto it = std::find_if(entries.begin(), entries.end(), [&](const auto& e) { return e->key == key; });
        if (it == entries.end()) {
            entries.push_back(std::make_unique<Entry>());
            it = entries.end() - 1;
            (*it)->key = key;
            (*it)->id = dash::mapId(key);
            (*it)->map.begin(m);
        }
        Entry& e = **it;
        e.leaving = false;
        e.options = options;
        const std::string* const names[Looks] = {&m.across.key, &m.up.key, &m.measured, &m.target, &m.trim, &options->rules.warmKey};
        for (int i = 0; i < Looks; ++i) e.slots[i] = names[i]->empty() ? -1 : catalog.findKey(*names[i]);
        const auto unit = [&](Look l) { return e.slots[l] < 0 ? dash::MixtureUnit::Unknown : dash::mixtureUnit(catalog[size_t(e.slots[l])]); };
        e.map.setUnits(unit(Measured), unit(Target));
    }
    for (const auto& e : entries) e->leaving = std::find(keys.begin(), keys.end(), e->key) == keys.end();
}

void step(uint32_t nowMs) {
    const app::Lock lock(mutex);
    for (const auto& e : entries) {
        if (e->leaving) continue;
        const auto now = [&](Look l) {
            float v = NAN;
            return app::readFresh(e->slots[l], nowMs, v) ? v : NAN;
        };
        dash::CorrectionMap::Now n;
        n.across = now(Across);
        n.up = now(Up);
        n.measured = now(Measured);
        n.target = now(Target);
        n.trim = now(Trim);
        n.warm = now(Warm);
        const dash::MapMeasures& m = e->map.measures();
        e->x = dash::mapPlace(m.across.points, n.across);
        e->y = dash::mapPlace(m.up.points, n.up);
        if (e->loaded) e->map.step(n, e->options->rules, nowMs);
    }
}

void view(const std::string& key, const std::function<void(const dash::CorrectionMap&, double x, double y)>& use) {
    const app::Lock lock(mutex);
    if (const Entry* e = find(key)) use(e->map, e->x, e->y);
}

void loop(uint32_t nowMs) {
    load();
    saveOne(nowMs, false);
}

void saveAll() {
    for (size_t i = 0; i < 2 * dash::kMaxMaps && saveOne(millis(), true); ++i) {}
}

std::vector<Info> list() {
    std::vector<Info> out;
    std::vector<std::string> ids;
    {
        const app::Lock files(fileMutex);
        ids = storedIds();
    }
    const app::Lock lock(mutex);
    for (const auto& e : entries) {
        if (e->leaving) continue;
        Info i;
        i.id = e->id;
        i.key = e->key;
        i.live = true;
        i.loaded = e->loaded;
        i.problem = e->problem;
        i.measuredUnit = unitName(e->map.measuredUnit());
        i.targetUnit = unitName(e->map.targetUnit());
        i.odd = e->map.oddCorrection();
        i.cells = e->map.cells();
        out.push_back(std::move(i));
        ids.erase(std::remove(ids.begin(), ids.end(), e->id), ids.end());
    }
    for (const std::string& id : ids) {
        Info i;
        i.id = id;
        out.push_back(std::move(i));
    }
    return out;
}

bool exists(const std::string& id) {
    if (!validId(id)) return false;
    {
        const app::Lock lock(mutex);
        if (std::any_of(entries.begin(), entries.end(), [&](const auto& e) { return e->id == id; })) return true;
    }
    const app::Lock files(fileMutex);
    const std::vector<std::string> ids = storedIds();
    return std::find(ids.begin(), ids.end(), id) != ids.end();
}

bool clear(const std::string& id) {
    if (!validId(id)) return false;
    const app::Lock files(fileMutex);  // nothing of before is saved after this
    {
        const app::Lock lock(mutex);
        for (const auto& e : entries) {
            if (e->id != id) continue;
            e->map.clear();
            e->loaded = true;
            e->unread = false;
            e->problem.clear();
            e->saved = e->map.changes();
        }
    }
    app::logf("[map] %s starts again", id.c_str());
    return storage::removeFile(pathOf(id).c_str());
}

}  // namespace maps
