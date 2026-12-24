#include "profile_store.h"

#include <Arduino.h>
#include <ArduinoJson.h>
#include <LittleFS.h>

#include <algorithm>
#include <cstring>

#include "app/app_state.h"
#include "app/logs.h"
#include "dashcore/profile.h"
#include "dashcore/seed_record.h"
#include "dashcore/upload_room.h"
#include "fs_start.h"
#include "fs_util.h"
#include "generated/seed_profiles.h"

namespace profiles {
namespace {

constexpr const char* kRoot = "/profiles";
constexpr const char* kIndexPath = "/profiles/index.json";
constexpr const char* kBuiltinsPath = "/profiles/builtins.json";  // dash::parseSeedRecord
constexpr const char* kJournal = "commit.json";
constexpr const char* kStagedSuffix = ".new";

std::string dirOf(const std::string& id) { return std::string(kRoot) + "/" + id; }

bool validId(const std::string& id) { return dash::isValidProfileId(id); }

// Every message that can reach the page is a whole sentence, like the other API errors;
// the details of a check in dashcore ("signals.json: no messages") go in brackets.
constexpr const char* kListNotSaved = "The profile list could not be saved.";
constexpr const char* kNoneInUse = "No profile is in use. Choose the one the dashboard must use first.";

std::string noSuchProfile(const std::string& id) { return "There is no profile '" + id + "'."; }

std::vector<IndexEntry>::iterator findEntry(Index& idx, const std::string& id) {
    return std::find_if(idx.profiles.begin(), idx.profiles.end(), [&](const IndexEntry& e) { return e.id == id; });
}

bool inIndex(Index& idx, const std::string& id) { return findEntry(idx, id) != idx.profiles.end(); }

std::string cannotUse(const std::string& why) { return "The profile cannot be used (" + why + ")."; }

bool exists(const std::string& path) { return LittleFS.exists(path.c_str()); }

bool endsWith(const std::string& s, const char* suffix) {
    const size_t n = std::strlen(suffix);
    return s.size() >= n && s.compare(s.size() - n, n, suffix) == 0;
}

std::string baseName(const std::string& path) {
    const size_t slash = path.find_last_of('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

bool contains(const std::vector<std::string>& list, const std::string& s) {
    return std::find(list.begin(), list.end(), s) != list.end();
}

const seed::Profile* findSeed(const std::string& id) {
    for (size_t i = 0; i < seed::kProfileCount; ++i) {
        if (id == seed::kProfiles[i].id) return &seed::kProfiles[i];
    }
    return nullptr;
}

const seed::File* seedFile(const seed::Profile& p, const char* name) {
    for (size_t i = 0; i < p.fileCount; ++i) {
        if (std::strcmp(p.files[i].name, name) == 0) return &p.files[i];
    }
    return nullptr;
}

bool writeIndex(const Index& idx) { return storage::writeFileAtomic(kIndexPath, dash::serializeProfileIndex(idx)); }

// The text of a built-in file while it is used; empty, so that it is no JSON, without memory for it.
class SeedText {
public:
    explicit SeedText(const seed::File* f) : text_(f ? app::unpack(f->file) : nullptr), size_(text_ ? f->file.size : 0) {}
    const char* data() const { return text_ ? reinterpret_cast<const char*>(text_.get()) : ""; }
    size_t size() const { return size_; }

private:
    psram::Ptr<uint8_t> text_;
    size_t size_;
};

bool writeSeedFile(const std::string& path, const seed::File& f) {
    const SeedText text(&f);
    return text.size() == f.file.size && storage::writeFileAtomic(path.c_str(), reinterpret_cast<const uint8_t*>(text.data()), text.size());
}

// `missingOnly`: the files that are there stay, as they can have changes of the user.
bool writeSeed(const seed::Profile& p, std::string& err, bool missingOnly = false) {
    const std::string dir = dirOf(p.id);
    if (!storage::makeDirs(dir.c_str())) {
        err = "Cannot create " + dir + ".";
        return false;
    }
    for (size_t i = 0; i < p.fileCount; ++i) {
        const std::string path = filePath(p.id, p.files[i].name);
        if (missingOnly && storage::isThere(path.c_str())) continue;
        if (!writeSeedFile(path, p.files[i])) {
            err = "Cannot write " + path + ".";
            return false;
        }
    }
    return true;
}

std::string seedName(const seed::Profile& p) {
    const SeedText text(seedFile(p, "profile.json"));
    dash::ProfileMeta meta;
    std::string err;
    if (dash::parseProfileMeta(text.data(), text.size(), meta, err)) {
        return meta.name;
    }
    return p.id;
}

std::vector<std::string> seedIds() {
    std::vector<std::string> out;
    for (size_t i = 0; i < seed::kProfileCount; ++i) out.push_back(seed::kProfiles[i].id);
    return out;
}

// The built-in profiles this dashboard was given. A record that is there but cannot be read
// counts as all of them: a profile the user deleted must not come back by itself.
std::vector<std::string> readOffered() {
    std::string text;
    std::vector<std::string> offered;
    if (storage::readFile(kBuiltinsPath, text) && !dash::parseSeedRecord(text, offered)) return seedIds();
    return offered;
}

bool writeOffered(const std::vector<std::string>& offered) {
    return storage::writeFileAtomic(kBuiltinsPath, dash::serializeSeedRecord(offered));
}

size_t seedBytes(const seed::Profile& p) {
    size_t n = 0;
    for (size_t i = 0; i < p.fileCount; ++i) n += p.files[i].file.size;
    return n;
}

// At the start there is no other way than to leave a profile out; logs make way when somebody asks for it.
bool roomFor(const seed::Profile& p) { return seedBytes(p) + storage::kSpareBytes <= storage::freeBytes(); }

bool build(const char* profileJson, size_t profileLen, const char* mappingJson, size_t mappingLen,
           dash::ByteSource& signals, const std::vector<dash::ValueSource>& extra,
           size_t capacity, dash::ProfileRuntime& out, std::string& err) {
    dash::ProfileMeta meta;
    if (!dash::parseProfileMeta(profileJson, profileLen, meta, err)) return false;
    dash::ProfileMapping mapping;
    std::vector<std::string> mappingWarnings;
    if (!dash::parseMapping(mappingJson, mappingLen, mapping, mappingWarnings, err)) return false;
    if (!dash::buildRuntime(mapping, signals, extra, capacity, out, err)) return false;
    out.meta = meta;
    out.warnings.insert(out.warnings.begin(), mappingWarnings.begin(), mappingWarnings.end());
    return true;
}

storage::Found readJournal(const std::string& id, std::vector<std::string>& files);

// A file to read, tried as often as storage::readOwnFile does.
File openOwnFile(const std::string& path) {
    for (int i = 0; i < 3 && storage::isThere(path.c_str()); ++i) {
        if (i > 0) delay(50);
        if (File f = LittleFS.open(path.c_str(), "r")) return f;
    }
    return File();
}

// The profile `id` from its files on LittleFS.
bool loadStored(const std::string& id, const std::vector<dash::ValueSource>& extra, size_t capacity,
                dash::ProfileRuntime& out, std::string& problem) {
    // A commit that stopped halfway, which in safe mode nothing finishes (ensureSeeded): the files it
    // did not rename yet are read where they are, or the profile would be half old and half new.
    std::vector<std::string> renaming;
    if (readJournal(id, renaming) == storage::Found::Unread) {
        problem = "Profile '" + id + "' cannot be read now. Restart the dashboard.";
        return false;
    }
    const auto pathOf = [&](const char* file) {
        const std::string staged = stagedPath(id, file);
        return contains(renaming, file) && storage::isThere(staged.c_str()) ? staged : filePath(id, file);
    };
    std::string profileJson;
    std::string mappingJson;
    File signals = openOwnFile(pathOf("signals.json"));
    if (storage::readOwnFile(pathOf("profile.json").c_str(), profileJson) != storage::Found::Yes ||
        storage::readOwnFile(pathOf("mapping.json").c_str(), mappingJson) != storage::Found::Yes || !signals) {
        problem = "Files of profile '" + id + "' are missing.";
        return false;
    }
    storage::FileSource src(signals);
    std::string why;
    const bool ok = build(profileJson.data(), profileJson.size(), mappingJson.data(), mappingJson.size(), src, extra,
                          capacity, out, why);
    signals.close();
    if (!ok) problem = "Profile '" + id + "' cannot be used (" + why + ").";
    return ok;
}

// A built-in profile, from the firmware itself.
bool loadSeed(const seed::Profile& p, const std::vector<dash::ValueSource>& extra, size_t capacity,
              dash::ProfileRuntime& out, std::string& err) {
    const SeedText profileJson(seedFile(p, "profile.json"));
    const SeedText mappingJson(seedFile(p, "mapping.json"));
    const SeedText signalsJson(seedFile(p, "signals.json"));
    dash::MemorySource src(signalsJson.data(), signalsJson.size());
    std::string why;
    if (build(profileJson.data(), profileJson.size(), mappingJson.data(), mappingJson.size(), src, extra, capacity, out, why)) {
        return true;
    }
    err = "The built-in profile cannot be used (" + why + ").";
    return false;
}

// The version of `file` a commit of `files` would leave behind.
std::string effectivePath(const std::string& id, const std::string& file,
                          const std::vector<std::string>& files) {
    return contains(files, file) ? stagedPath(id, file) : filePath(id, file);
}

// Builds the profile as it will be after the commit, to refuse one that cannot load.
bool checkProfile(const std::string& id, const std::vector<std::string>& files,
                  dash::ProfileMeta& meta, std::vector<std::string>& warnings, std::string& err) {
    std::string profileJson;
    std::string mappingJson;
    if (!storage::readFile(effectivePath(id, "profile.json", files).c_str(), profileJson)) {
        err = "The profile has no profile.json.";
        return false;
    }
    if (!storage::readFile(effectivePath(id, "mapping.json", files).c_str(), mappingJson)) {
        err = "The profile has no mapping.json.";
        return false;
    }
    std::string why;
    if (!dash::parseProfileMeta(profileJson.data(), profileJson.size(), meta, why)) {
        err = cannotUse(why);
        return false;
    }
    if (meta.id != id) {
        err = "This profile.json is for profile '" + meta.id + "', not '" + id + "'.";
        return false;
    }
    if (meta.name.size() > dash::kMaxProfileNameBytes) {
        err = "The profile name is longer than 64 bytes.";
        return false;
    }
    const std::string signalsPath = effectivePath(id, "signals.json", files);
    File signals = LittleFS.open(signalsPath.c_str(), "r");
    if (!signals || signals.isDirectory()) {
        err = "The profile has no signals.json.";
        return false;
    }
    storage::FileSource src(signals);
    dash::ProfileRuntime rt;
    const bool ok = build(profileJson.data(), profileJson.size(), mappingJson.data(), mappingJson.size(),
                          src, {}, app::kSlotCount, rt, why);
    signals.close();
    if (ok) warnings = rt.warnings;
    else err = cannotUse(why);
    return ok;
}

// Renames the staged versions of `files` over the current ones. A file without a staged
// version was renamed already (an interrupted commit being finished).
bool applyStaged(const std::string& id, const std::vector<std::string>& files, std::string& err) {
    for (const std::string& f : files) {
        const std::string final = filePath(id, f);
        const std::string staged = stagedPath(id, f);
        if (!storage::isThere(staged.c_str())) continue;  // it was renamed already
        // Over the old file, in one step (storage::writeFileAtomic): removing that first would lose it when the staged one turns
        // out not to be there.
        if (!LittleFS.rename(staged.c_str(), final.c_str())) {
            err = "Cannot rename " + staged + ".";
            return false;
        }
    }
    return true;
}

// Removes staged and temporary files of a profile, except the staged versions of `keep`.
void discardStaged(const std::string& id, const std::vector<std::string>& keep) {
    for (const std::string& path : storage::listDir(dirOf(id).c_str())) {
        const std::string name = baseName(path);
        const bool staged = endsWith(name, kStagedSuffix);
        if (!staged && !endsWith(name, ".tmp")) continue;
        if (staged && contains(keep, name.substr(0, name.size() - std::strlen(kStagedSuffix)))) continue;
        LittleFS.remove(path.c_str());
    }
}

bool writeJournal(const std::string& id, const std::vector<std::string>& files) {
    JsonDocument doc;
    JsonArray list = doc["files"].to<JsonArray>();
    for (const std::string& f : files) list.add(f);
    std::string text;
    serializeJson(doc, text);
    return storage::writeFileAtomic(filePath(id, kJournal).c_str(), text);
}

// The files that a commit was renaming when it stopped. One that is no JSON counts as none: it is written whole or not at all.
storage::Found readJournal(const std::string& id, std::vector<std::string>& files) {
    std::string text;
    const storage::Found found = storage::readOwnFile(filePath(id, kJournal).c_str(), text);
    if (found != storage::Found::Yes) return found;
    JsonDocument doc;
    if (deserializeJson(doc, text)) return storage::Found::No;
    files.clear();
    for (JsonVariantConst v : doc["files"].as<JsonArrayConst>()) {
        const std::string f = v | "";
        if (dash::isProfileFileName(f)) files.push_back(f);
    }
    return storage::Found::Yes;
}

// Adds the profile to the index, or updates its name. Leaves `active` alone.
void upsertIndex(Index& idx, const std::string& id, const std::string& name) {
    const auto entry = findEntry(idx, id);
    if (entry != idx.profiles.end()) entry->name = name;
    else idx.profiles.push_back({id, name});
}

// After a power loss: finishes a commit that wrote its journal, and removes uploads that
// were never committed and profiles that were half deleted.
void recover(Index& idx, std::string& log) {
    bool indexChanged = false;
    std::vector<std::string> journals;  // removed once the index is written
    for (const std::string& dir : storage::listDir(kRoot)) {
        File d = LittleFS.open(dir.c_str(), "r");
        const bool isDir = d && d.isDirectory();
        d.close();
        if (!isDir) continue;
        const std::string id = baseName(dir);
        bool known = inIndex(idx, id);

        std::vector<std::string> files;
        const storage::Found journal = validId(id) ? readJournal(id, files) : storage::Found::No;
        if (journal == storage::Found::Unread) {
            log += "; profile '" + id + "' cannot be read now: left for the next start";
            continue;
        }
        if (journal == storage::Found::Yes) {
            std::string err;
            if (applyStaged(id, files, err)) {
                // The commit may have stopped before the index got the profile or its new name.
                dash::ProfileMeta meta;
                std::string text;
                const storage::Found named = storage::readOwnFile(filePath(id, "profile.json").c_str(), text);
                if (named == storage::Found::Unread) continue;  // the journal stays: the next start goes on with it
                if (named == storage::Found::Yes &&
                    dash::parseProfileMeta(text.data(), text.size(), meta, err) && meta.id == id) {
                    const auto entry = findEntry(idx, id);
                    if (entry == idx.profiles.end() || entry->name != meta.name) {
                        upsertIndex(idx, id, meta.name);
                        indexChanged = true;
                    }
                    known = true;
                }
                journals.push_back(filePath(id, kJournal));
                log += "; finished the interrupted update of profile '" + id + "'";
            } else {
                // Half of it is the new profile now. What is staged and the journal stay: the next start goes on with it.
                log += "; profile '" + id + "': " + err;
                continue;
            }
        }
        if (!known) {
            storage::removeDir(dir.c_str());
            log += "; removed '" + id + "' (upload or delete that did not finish)";
            continue;
        }
        discardStaged(id, {});
    }
    if (indexChanged && !writeIndex(idx)) {
        log += "; cannot write index.json";
        return;  // the journals stay: the next start tries again
    }
    for (const std::string& j : journals) LittleFS.remove(j.c_str());
}

// Adds the seeds this firmware has and the dashboard has never been given (see
// dash::planSeeds): their files first, then the index, then the record. A power loss in
// between leaves a directory that is not in the index (recover() removes it and the next start
// adds the seed again) or a listed seed that is not recorded yet (recorded the next time).
void addNewSeeds(Index& idx, std::string& log) {
    std::vector<std::string> listed;
    for (const IndexEntry& e : idx.profiles) listed.push_back(e.id);
    std::vector<std::string> offered = readOffered();
    const std::vector<dash::SeedStep> steps = dash::planSeeds(seedIds(), listed, offered);
    if (steps.empty()) return;

    std::vector<std::string> done;
    std::string added;
    for (const dash::SeedStep& step : steps) {
        const seed::Profile* p = findSeed(step.id);
        if (step.write && p != nullptr && !roomFor(*p)) {
            // Recorded, so it is not tried at every start; the Profiles tab can add it.
            log += "; built-in profile '" + step.id + "' not added: not enough room";
            done.push_back(step.id);
            continue;
        }
        if (step.write) {
            std::string err;
            if (p == nullptr || !writeSeed(*p, err)) {
                log += "; built-in profile '" + step.id + "' not added: " + err;
                storage::removeDir(dirOf(step.id).c_str());
                continue;  // tried again at the next start
            }
            upsertIndex(idx, step.id, seedName(*p));
            added += (added.empty() ? "" : ", ") + step.id;
        }
        done.push_back(step.id);
    }
    if (!added.empty()) {
        if (!writeIndex(idx)) {
            log += "; cannot write index.json, built-in profiles not added";
            return;  // their directories go at the next start, and they are added again
        }
        log += "; added built-in profiles: " + added;
    }
    offered.insert(offered.end(), done.begin(), done.end());
    if (!writeOffered(offered)) log += "; cannot write builtins.json";
}

// What is in /profiles, or nothing at all while that cannot be said for sure: a look that fails for a moment sees none, or some.
bool surelyListed(std::vector<std::string>& out) {
    constexpr int kTimesTheSame = 3;
    for (int i = 0; i < kTimesTheSame; ++i) {
        if (i > 0) delay(50);
        std::vector<std::string> now = storage::listDir(kRoot);
        if (i > 0 && now != out) return false;
        out = std::move(now);
    }
    return !out.empty() || !storage::isThere(kRoot) || LittleFS.exists(kRoot);
}

// The list again from what is in /profiles, for one that is gone or damaged (`text`: what is left of
// it). Without this the Profiles tab has nothing to show, and recover() would see every profile as
// one that does not belong there. False when there are none.
bool rebuildIndex(const std::string& text, const std::vector<std::string>& dirs, Index& idx) {
    idx = Index{};
    for (const std::string& dir : dirs) {
        const std::string id = baseName(dir);
        if (!validId(id)) continue;
        // Of an upload that did not finish there are only staged files.
        bool stored = false;
        for (const std::string& file : storage::listDir(dir.c_str())) {
            stored = stored || dash::isProfileFileName(baseName(file));
        }
        if (!stored) continue;
        // A seed that was being written when the power went.
        const seed::Profile* const p = findSeed(id);
        std::string err;
        if (p != nullptr) writeSeed(*p, err, /*missingOnly=*/true);  // when that fails the Profiles tab says what is missing

        dash::ProfileMeta meta;
        std::string json;
        const bool named = storage::readOwnFile(filePath(id, "profile.json").c_str(), json) == storage::Found::Yes &&
                           dash::parseProfileMeta(json.data(), json.size(), meta, err) && !meta.name.empty();
        idx.profiles.push_back({id, named ? meta.name : id});
    }
    if (idx.profiles.empty()) return false;
    idx.active = dash::activeBeforeDamage(text, idx.profiles);
    return true;
}

}  // namespace

bool ensureSeeded(std::string& log) {
    std::string text;
    std::string err;
    Index idx;
    int schema = 0;
    std::vector<std::string> dirs;
    const storage::Found found = storage::readOwnFile(kIndexPath, text);
    if (found == storage::Found::No) err = "The profile list (index.json) is missing.";
    const bool readable = found == storage::Found::Yes && dash::parseProfileIndex(text, idx, schema, err);
    // Whatever is made or removed below comes from this list, so without it everything stays as it is until the next start.
    if (found == storage::Found::Unread || (!readable && !surelyListed(dirs))) {
        log = "the profiles cannot be read now: nothing is changed";
        return true;
    }
    if (!readable && rebuildIndex(text, dirs, idx)) {
        log = err + " Made again from the profiles that are there";
        if (!writeIndex(idx)) {
            log += "; cannot write index.json";
            return true;
        }
        log += "; ";
    } else if (!readable) {
        if (!storage::makeDirs(kRoot)) {
            log = "cannot create /profiles";
            return false;
        }
        // The default profile first; the other seeds are added as for a dashboard that has
        // profiles already, so a seed that does not fit does not stop the start.
        const seed::Profile& first = seed::kProfiles[0];
        std::string err;
        if (!writeSeed(first, err)) {
            log = err;
            return false;
        }
        idx = Index{};
        idx.active = first.id;
        idx.profiles.push_back({first.id, seedName(first)});
        if (!writeIndex(idx)) {
            log = "cannot write index.json";
            return false;
        }
        LittleFS.remove(kBuiltinsPath);  // a record without an index is from another life
        log = std::string("seed profile written, active: ") + idx.active;
        addNewSeeds(idx, log);
        return true;
    }
    if (schema > dash::kProfileIndexSchema) {
        log = "index.json is from newer firmware (schema " + std::to_string(schema) +
              ")";
        return true;
    }
    // Migrations from older schema versions go here (none yet: schema 1 is the first).
    log += "active profile: " + idx.active;
    recover(idx, log);
    addNewSeeds(idx, log);
    return true;
}

bool readIndex(Index& out, std::string& err) {
    std::string text;
    if (storage::readOwnFile(kIndexPath, text) != storage::Found::Yes) {
        err = storage::ready() ? "The profile list (/profiles/index.json) is missing." : storage::kNotOpen;
        return false;
    }
    int schema = 0;
    if (!dash::parseProfileIndex(text, out, schema, err)) return false;
    if (schema > dash::kProfileIndexSchema) {
        err = "The profile list was written by newer firmware.";
        return false;
    }
    return true;
}

bool setActive(const std::string& id, std::string& err) {
    Index idx;
    if (!readIndex(idx, err)) return false;
    if (!inIndex(idx, id)) {
        err = noSuchProfile(id);
        return false;
    }
    idx.active = id;
    if (!writeIndex(idx)) {
        err = kListNotSaved;
        return false;
    }
    return true;
}

bool loadActive(const std::vector<dash::ValueSource>& extra, size_t capacity,
                dash::ProfileRuntime& out, bool& fromSeed, std::string& problem) {
    fromSeed = false;
    problem.clear();
    Index idx;
    if (readIndex(idx, problem)) {
        if (!validId(idx.active)) {
            problem = "It is not known which profile was in use.";
        } else if (loadStored(idx.active, extra, capacity, out, problem)) {
            return true;
        }
    }

    // The built-in copy of the same profile, but never another one.
    const seed::Profile* copy = findSeed(idx.active);
    std::string why;
    if (copy == nullptr) return false;
    if (!loadSeed(*copy, extra, capacity, out, why)) {
        problem += " " + why;
        return false;
    }
    fromSeed = true;
    return true;
}

bool list(Index& index, std::vector<Summary>& out, std::string& err) {
    out.clear();
    if (!readIndex(index, err)) return false;
    for (const IndexEntry& e : index.profiles) {
        Summary s;
        s.id = e.id;
        s.active = e.id == index.active;
        std::string text;
        std::string why;
        if (!storage::readFile(filePath(e.id, "profile.json").c_str(), text)) {
            s.problem = "Its profile.json is missing.";
        } else if (!dash::parseProfileSummary(text.data(), text.size(), s.info, why)) {
            s.problem = "Its profile.json cannot be read (" + why + ").";
        }
        if (s.info.meta.name.empty()) s.info.meta.name = e.name.empty() ? e.id : e.name;
        out.push_back(s);
    }
    return true;
}

std::string filePath(const std::string& id, const std::string& file) { return dirOf(id) + "/" + file; }

std::string stagedPath(const std::string& id, const std::string& file) { return filePath(id, file) + kStagedSuffix; }

bool prepareStaging(const std::string& id, std::string& err) {
    if (!validId(id)) {
        err = dash::kProfileIdRule;
        return false;
    }
    if (!storage::makeDirs(dirOf(id).c_str())) {
        err = "Cannot create " + dirOf(id) + ".";
        return false;
    }
    return true;
}

bool commit(const std::string& id, const std::vector<std::string>& files, CommitResult& result,
            std::string& err) {
    result = CommitResult{};
    if (!validId(id)) {
        err = dash::kProfileIdRule;
        return false;
    }
    for (const std::string& f : files) {
        if (!dash::isProfileFileName(f)) {
            err = "'" + f + "' is not a profile file.";
            return false;
        }
        if (!exists(stagedPath(id, f))) {
            err = f + " was not uploaded (or the upload broke off). Try again.";
            return false;
        }
    }
    Index idx;
    if (!readIndex(idx, err)) return false;
    const bool known = inIndex(idx, id);
    if (!known && files.empty()) {
        err = noSuchProfile(id);
        return false;
    }

    dash::ProfileMeta meta;
    if (!checkProfile(id, files, meta, result.warnings, err)) return false;

    discardStaged(id, files);
    if (!files.empty()) {
        if (!writeJournal(id, files)) {
            err = "Cannot write the commit journal; nothing was changed.";
            return false;
        }
        if (!applyStaged(id, files, err)) return false;  // the journal finishes it at the next start
    }
    upsertIndex(idx, id, meta.name);
    if (!writeIndex(idx)) {
        err = "The profile list could not be saved; the dashboard finishes the change at its next start.";
        return false;
    }
    LittleFS.remove(filePath(id, kJournal).c_str());
    result.created = !known;
    return true;
}

bool remove(const std::string& id, std::string& err) {
    Index idx;
    if (!readIndex(idx, err)) return false;
    const auto entry = findEntry(idx, id);
    if (entry == idx.profiles.end()) {
        err = noSuchProfile(id);
        return false;
    }
    if (idx.active == id) {
        err = "This is the active profile. Switch to another profile first.";
        return false;
    }
    if (idx.active.empty()) {  // with the last one gone, the next start would pick the default one
        err = kNoneInUse;
        return false;
    }
    idx.profiles.erase(entry);
    // Index first: a directory that is not in the index is removed at the next start.
    if (!writeIndex(idx)) {
        err = kListNotSaved;
        return false;
    }
    if (!storage::removeDir(dirOf(id).c_str())) {
        err = "Not all files of '" + id + "' could be removed; they go at the next start.";
        return false;
    }
    return true;
}

bool builtins(std::vector<Builtin>& out, std::string& err) {
    out.clear();
    Index idx;
    if (!readIndex(idx, err)) return false;
    for (size_t i = 0; i < seed::kProfileCount; ++i) {
        const seed::Profile& p = seed::kProfiles[i];
        out.push_back({p.id, seedName(p), inIndex(idx, p.id)});
    }
    return true;
}

bool addBuiltin(const std::string& id, CommitResult& result, std::string& err) {
    const seed::Profile* p = findSeed(id);
    if (p == nullptr) {
        err = "There is no built-in profile '" + id + "'.";
        return false;
    }
    Index idx;
    if (!readIndex(idx, err)) return false;
    if (inIndex(idx, id)) {
        err = "A profile '" + id + "' is in the list already.";
        return false;
    }
    std::vector<uint32_t> gone;  // its files are in the firmware: nothing can break off here
    if (!logs::makeRoom(seedBytes(*p) + storage::kSpareBytes, gone)) {
        err = dash::joined(storage::noRoomMessage(), dash::logsGoneText(gone));
        return false;
    }
    if (!prepareStaging(id, err)) return false;
    std::vector<std::string> files;
    for (size_t i = 0; i < p->fileCount; ++i) {
        const seed::File& f = p->files[i];
        if (!writeSeedFile(stagedPath(id, f.name), f)) {
            discardStaged(id, {});
            err = dash::joined("The dashboard's storage is full.", dash::logsGoneText(gone));
            return false;
        }
        files.push_back(f.name);
    }
    if (!commit(id, files, result, err)) return false;
    std::vector<std::string> offered = readOffered();
    offered.push_back(id);
    writeOffered(offered);  // it is in the index now; a missing record entry changes nothing
    return true;
}

bool setCanSettings(uint32_t bitrate, bool autoBitrate, std::string& err) {
    Index idx;
    if (!readIndex(idx, err)) return false;
    if (idx.active.empty()) {
        err = kNoneInUse;
        return false;
    }
    const std::string path = filePath(idx.active, "profile.json");
    std::string text;
    if (!storage::readFile(path.c_str(), text)) {
        err = "Cannot read " + path + ".";
        return false;
    }
    std::string updated;
    std::string why;
    // updatedAt stays as it is: the signals and the mapping did not change.
    if (!dash::updateProfileCan(text, bitrate, autoBitrate, nullptr, updated, why)) {
        err = "The CAN settings cannot be stored in the profile (" + why + ").";
        return false;
    }
    if (!storage::writeFileAtomic(path.c_str(), updated)) {
        err = "Cannot write " + path + ".";
        return false;
    }
    return true;
}

}  // namespace profiles
