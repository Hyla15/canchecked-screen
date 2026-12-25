// Serial console, for the bench and for diagnosis. Type "help" in the serial monitor (115200
// baud, line ending LF or CR+LF).

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <esp_wifi.h>

#include "app/app_state.h"
#include "app/logs.h"
#include "app/own_heat.h"
#include "app/crash_report.h"
#include "app/runtime.h"
#include "app/safe_mode.h"
#include "dashcore/bus_errors.h"
#include "dashcore/crash_guard.h"
#include "dashcore/layout.h"
#include "dashcore/line_reader.h"
#include "dashcore/ms_time.h"
#include "dashcore/nav.h"
#include "input/nav_input.h"
#include "net/wifi_manager.h"
#include "storage/fs_start.h"
#include "storage/fs_util.h"
#include "storage/profile_store.h"
#include "tasks.h"
#include "watchdog.h"

namespace tasks {
namespace {

constexpr size_t kLineMax = 96;

void printHelp() {
    Serial.println(
        "Commands:\n"
        "  help                         this list\n"
        "  stats                        CAN counters, memory, uptime\n"
        "  errors [clear]               every CAN bus error by its code / clear the list\n"
        "  timing <sp permille> <sjw> | default  CAN bit timing until restart (diagnosis)\n"
        "  config                       show device configuration\n"
        "  profile                      active profile, its values and warnings\n"
        "  profile reload               re-read profile and screen config\n"
        "  profile list | use <id>      stored profiles / switch profile\n"
        "  values                       live values with their slots\n"
        "  bitrate <125|250|500|1000|auto>  CAN bitrate of the active profile\n"
        "  listen <on|off>              listen-only (no ACK) or normal mode\n"
        "  pins <tx> <rx>               CAN transceiver pins (restarts CAN)\n"
        "  log <off|summary|raw>        serial output of CAN frames\n"
        "  demo <on|off>                fake values without CAN\n"
        "  layouts                      available layouts\n"
        "  layout <id>                  layout of the current page\n"
        "  page <n>                     show page n\n"
        "  nav <left|right|up|down|click|mark|record>  as the knob and the touch screen\n"
        "  shift <on|off>               pixel shift against burn-in\n"
        "  bright <0-255>               display brightness\n"
        "  touch [on|off]               the touch screen: what it saw / its gestures on or off\n"
        "  motion                       the motion sensor: what it measures, and the G-forces\n"
        "  rotate <0|90|180|270>        turn the picture clockwise (reboots)\n"
        "  panel <auto|co5300|sh8601>   display controller, auto = detect (reboots)\n"
        "  offset <x> <y> | auto        display RAM offset (reboots)\n"
        "  wifi                         Wi-Fi status, with the access point password\n"
        "  wifi reset                   access point MX5-Dash with a new password, home network off\n"
        "  wifi scan                    list the networks the dashboard can see\n"
        "  crash [clear]                the report of the last crash / delete it\n"
        "  storage                      whether the storage (settings, profiles, pictures) works\n"
        "  storage erase yes            format it when it cannot be opened: everything in it is lost\n"
        "  reboot                       restart the dashboard\n"
        "  test canfail <n>             test: the next n CAN starts fail (retry, restart)\n"
        "  test displayfail <n>         test: restart, then the first n starts of the screen fail\n"
        "  test heat <C>|off            test: as if the display itself were so warm\n"
        "  test hang <can|display>      test: that task stops; the watchdog restarts the board\n"
        "  test crash                   test: crash now (3 in a row: safe mode)\n"
        "  test readfail                test: the next piece of a page background that is read fails\n"
        "  test nostorage               test: restart as if the storage cannot be opened, once");
}

const char* errorStateName(CanDriver::ErrorState s) {
    switch (s) {
        case CanDriver::ErrorState::Warning: return "warning";
        case CanDriver::ErrorState::Passive: return "passive";
        case CanDriver::ErrorState::BusOff: return "bus-off";
        case CanDriver::ErrorState::Active: break;
    }
    return "active";
}

void printStats() {
    const CanDriver::Counters c = canCounters();
    size_t ids = 0;
    uint32_t untracked = 0;
    if (const app::Lock lock{app::statsMutex, pdMS_TO_TICKS(20)}) {
        ids = app::frameStats.size();
        untracked = app::frameStats.untracked();
    }
    Serial.printf("Uptime:   %.1f s%s\n", millis() / 1000.0, app::safeMode() ? ", SAFE MODE" : "");
    if (app::safeMode()) Serial.printf("          %s\n", app::safeModeReason().c_str());
    Serial.printf("CAN:      %s, %lu kbit/s%s, controller %s\n",
                  app::canStateName(app::CanState(app::status.canState.load())),
                  (unsigned long)(app::status.bitrate.load() / 1000),
                  app::status.listenOnly.load() ? " listen-only" : "", errorStateName(canErrorState()));
    if (app::CanState(app::status.canState.load()) == app::CanState::Errors) {
        Serial.printf("          too many bus errors: listening only, for at least %lu s more and until the bus is quiet\n",
                      (unsigned long)app::status.canWaitS.load());
        if (app::status.canAlone.load()) Serial.println("          only the ECU and the dashboard are on the bus, so no new values until then");
    }
    const uint32_t startFailures = app::status.canStartFailures.load();
    if (startFailures > 0) Serial.printf("          %lu failed starts of the controller since boot\n", (unsigned long)startFailures);
    Serial.printf("Frames:   %lu received, %lu dropped (RX queue full), %u IDs, %lu untracked; the controller had no room %lu times\n",
                  (unsigned long)c.rxFrames, (unsigned long)c.rxQueueDrops, unsigned(ids),
                  (unsigned long)untracked, (unsigned long)c.overruns);
    Serial.printf("Errors:   %lu since the CAN start (%s)\n", (unsigned long)c.busErrors,
                  dash::busErrorKindsText(c.kinds).c_str());
    dash::MinuteRate::Window minute;
    minute.frames = app::status.minuteFrames.load();
    minute.errors = app::status.minuteErrors.load();
    minute.ms = app::status.minuteMs.load();
    Serial.printf("          last %lu s: %lu errors, %lu frames (%.3f %% of frames)\n",
                  (unsigned long)(minute.ms / 1000), (unsigned long)minute.errors,
                  (unsigned long)minute.frames, minute.percent());
    const CanDiagnostics diag = canDiagnostics();
    if (diag.running) {
        Serial.printf("Bus:      TEC %u, REC %u; %s\n", unsigned(diag.tec), unsigned(diag.rec),
                      diag.timing.text().c_str());
    }
    Serial.printf("Log:      %lu lines/frames dropped\n",
                  (unsigned long)app::status.logDrops.load());
    Serial.printf("Memory:   internal %u free (min %u), PSRAM %u free of %u\n",
                  unsigned(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
                  unsigned(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL)),
                  unsigned(ESP.getFreePsram()), unsigned(ESP.getPsramSize()));
    // The display: its slowest update since the last "stats" and how the background keeps up.
    const uint32_t maxUs = app::status.displayMaxUs.exchange(0);
    Serial.printf("Display:  %lu updates, %lu longer than their period, longest %.1f ms since the last stats; every %u ms now\n",
                  (unsigned long)app::status.displayLoops.load(), (unsigned long)app::status.displayOver.load(),
                  maxUs / 1000.0, unsigned(app::status.displayPeriodMs.load()));
    const float own = app::ownHeat();
    if (std::isfinite(own)) Serial.printf("          %.0f C itself%s\n", double(own), app::status.displayDimmed.load() ? ": hot, the screen is dimmed" : "");
    const uint32_t screenFailures = app::status.displayStartFailures.load();
    if (screenFailures > 0) {
        Serial.printf("          %lu failed starts of the screen since boot%s\n", (unsigned long)screenFailures,
                      app::status.displayLoops.load() == 0 ? ": IT DOES NOT WORK YET" : "");
    }
    Serial.printf("Tasks:    longest pause can %lu ms, display %lu ms since the last stats; %lu and %lu ms since boot\n",
                  (unsigned long)app::status.canBeat.takeWindowMaxMs(), (unsigned long)app::status.displayBeat.takeWindowMaxMs(),
                  (unsigned long)app::status.canBeat.maxGapMs(), (unsigned long)app::status.displayBeat.maxGapMs());
    const uint32_t bg = app::status.bgBytes.load();
    if (bg > 0) {
        Serial.printf("Backdrop: %lu KB PSRAM, %lu GIF frames shown and %lu skipped, %lu waits for the file, "
                      "%lu animal steps\n",
                      (unsigned long)(bg / 1024), (unsigned long)app::status.gifFrames.load(),
                      (unsigned long)app::status.gifSkipped.load(), (unsigned long)app::status.gifWaits.load(),
                      (unsigned long)app::status.animalSteps.load());
    } else {
        Serial.println("Backdrop: a plain colour");
    }
    if (const logs::Work w = logs::work(); w.writes > 0) {
        Serial.printf("Logs:     %lu writes, %lu KB, longest %lu ms, at most %lu samples waiting\n", (unsigned long)w.writes,
                      (unsigned long)(w.bytes / 1024), (unsigned long)w.longestMs, (unsigned long)w.mostWaiting);
    }
    // The least stack each task has had free since the start: a task near 0 needs more.
    Serial.print("Stacks:   least free bytes:");
    for (const char* name : {"can", "display", "draw_help", "net", "httpd", "touch", "motion", "console", "serial_log", "log", "update"}) {
        const TaskHandle_t t = xTaskGetHandle(name);
        if (t != nullptr) Serial.printf(" %s %u", name, unsigned(uxTaskGetStackHighWaterMark(t)));
    }
    Serial.println();
}

bool is(const char* word, const char* name) { return strcasecmp(word, name) == 0; }

bool parseOnOff(const char* arg, bool& out) {
    if (!arg) return false;
    const bool on = is(arg, "on") || is(arg, "1");
    if (!on && !is(arg, "off") && !is(arg, "0")) return false;
    out = on;
    return true;
}

void rebootSoon() {
    Serial.println("Rebooting...");
    Serial.flush();
    delay(200);
    ESP.restart();
}

void saved(bool ok) { Serial.println(ok ? "Saved." : "Could not save the configuration!"); }

// Reads the profile and the screen config again.
void reload() {
    std::string err;
    if (app::reloadRuntime(err)) {
        Serial.println("Reloaded.");
    } else {
        Serial.printf("Reloaded, but there are NO VALUES: %s\n", err.c_str());
    }
}

void printProfile() {
    auto rt = app::runtime();
    const dash::ProfileRuntime& p = rt->profile;
    if (!rt->hasProfile()) {
        Serial.printf("Profile:  NONE, no values: %s\n", rt->profileProblem.c_str());
        return;
    }
    Serial.printf("Profile:  %s (%s)%s\n", p.meta.name.c_str(), p.meta.id.c_str(),
                  rt->profileFromSeed ? " - BUILT-IN COPY" : "");
    if (rt->profileFromSeed) Serial.printf("          stored profile unusable: %s\n", rt->profileProblem.c_str());
    Serial.printf("CAN:      %lu kbit/s, %s\n", (unsigned long)(p.meta.bitrate / 1000),
                  p.meta.autoBitrate ? "auto-detect at start" : "fixed");
    Serial.printf("Decoding: %u signals in %u messages, %u of %u slots\n",
                  unsigned(p.table.entryCount()), unsigned(p.table.messageCount()),
                  unsigned(p.catalog.fromCan()), unsigned(app::kSlotCount));
    for (const dash::CatalogEntry& e : p.catalog.entries()) {
        Serial.printf("  %-24s %-10s %s%s\n", e.source.key().c_str(), e.label.c_str(), e.unit.c_str(),
                      e.available ? "" : "  (not in profile)");
    }
    for (const std::string& w : p.warnings) Serial.printf("Warning:  %s\n", w.c_str());
    for (const std::string& w : rt->screenWarnings) Serial.printf("Screen:   %s\n", w.c_str());
}

void printValues() {
    auto rt = app::runtime();
    const uint32_t now = millis();
    const auto& entries = rt->profile.catalog.entries();
    for (size_t slot = 0; slot < entries.size(); ++slot) {
        const dash::CatalogEntry& e = entries[slot];
        const dash::ValueReading r = app::values.read(slot, now, app::kStaleAfterMs);
        if (r.state == dash::ValueState::Missing) {
            Serial.printf("%2u %-24s --\n", unsigned(slot), e.source.key().c_str());
        } else {
            Serial.printf("%2u %-24s %.*f %s%s\n", unsigned(slot), e.source.key().c_str(),
                          int(e.decimals), double(r.value), e.unit.c_str(),
                          r.state == dash::ValueState::Stale ? "  (stale)" : "");
        }
    }
}

void printWifi() {
    const net::Status s = net::status();
    const dash::WifiConfig c = net::config();
    Serial.printf("Access point: %s, '%s', password '%s', %u connected\n", s.apOn ? "on" : "off",
                  c.apSsid.c_str(), c.apPassword.c_str(), unsigned(s.apClients));
    Serial.printf("Web page:     http://%s/  or  http://%s.local/\n", s.apIp.c_str(), s.hostname.c_str());
    if (!s.staEnabled) {
        Serial.println("Network:      not used");
    } else {
        Serial.printf("Network:      '%s' %s %s%s\n", s.staSsid.c_str(), net::staStateName(s.sta),
                      s.staIp.c_str(), s.staProblem.empty() ? "" : (" - " + s.staProblem).c_str());
        Serial.printf("On the list:  %u network%s%s\n", unsigned(c.networks.size()), c.networks.size() == 1 ? "" : "s",
                      s.staWaitsForPhones ? "; no tries while a phone is on the access point" : "");
    }
    // What the radio itself reports, to tell a settings problem from a radio problem.
    wifi_mode_t mode = WIFI_MODE_NULL;
    esp_wifi_get_mode(&mode);
    uint8_t primary = 0;
    wifi_second_chan_t second = WIFI_SECOND_CHAN_NONE;
    esp_wifi_get_channel(&primary, &second);
    int8_t power = 0;
    esp_wifi_get_max_tx_power(&power);
    wifi_config_t ap = {};
    esp_wifi_get_config(WIFI_IF_AP, &ap);
    wifi_country_t country = {};
    esp_wifi_get_country(&country);
    const char* modeName = mode == WIFI_MODE_AP ? "AP" : mode == WIFI_MODE_STA ? "STA" : mode == WIFI_MODE_APSTA ? "AP+STA" : "off";
    Serial.printf("Radio:        %s, channel %u, max power %.1f dBm, country %.2s ch %u-%u, AP '%.32s' (%s, hidden %u)\n",
                  modeName, unsigned(primary), power / 4.0, country.cc, unsigned(country.schan),
                  unsigned(country.schan + country.nchan - 1), reinterpret_cast<const char*>(ap.ap.ssid),
                  ap.ap.authmode == WIFI_AUTH_OPEN ? "open" : "WPA2", unsigned(ap.ap.ssid_hidden));
}

void scanWifi() {
    net::requestScan();
    Serial.println("Scanning (a few seconds)...");
    bool running = true;
    uint32_t age = 0;
    std::vector<net::ScanEntry> list;
    const uint32_t start = millis();
    delay(500);
    while (!dash::msElapsed(millis(), start, 12000)) {
        list = net::scanResults(running, age);
        if (!running && age < 15000) break;
        delay(250);
    }
    if (list.empty()) {
        Serial.println("No networks seen. The radio or its antenna may not work.");
        return;
    }
    for (const net::ScanEntry& e : list) {
        Serial.printf("  %4d dBm  %s%s\n", int(e.rssi), e.ssid.c_str(), e.open ? "  (open)" : "");
    }
}

void printLayouts() {
    auto rt = app::runtime();
    const std::string current = rt->screen.pages[app::shownPage(*rt)].layout;
    for (const dash::Layout* l : dash::LayoutRegistry::all()) {
        const dash::LayoutMeta& m = l->meta();
        Serial.printf("%s %-12s %s: %s (%u values)\n", current == m.id ? "*" : " ", m.id, m.name,
                      m.description, unsigned(m.slots.size()));
    }
}

// `test ...`: faults on purpose, to see that the dashboard recovers (docs/simulator.md).
void runTest(const char* what, const char* arg) {
    const bool can = is(arg, "can");
    if (is(what, "crash")) {
        Serial.printf("Crashing now (%lu in a row so far; safe mode after %lu, without values after %lu).\n",
                      (unsigned long)app::crashesInARow(), (unsigned long)dash::CrashGuard::kSafeModeAfter,
                      (unsigned long)dash::CrashGuard::kNoValuesAfter);
        Serial.flush();
        delay(100);
        abort();
    } else if (is(what, "hang") && (can || is(arg, "display"))) {
        watchdog::requestHang(can ? watchdog::Task::Can : watchdog::Task::Display);
        Serial.printf("The %s task stops for 30 s; the watchdog should restart the dashboard after %lu s.\n",
                      can ? "CAN" : "display", (unsigned long)(watchdog::kTimeoutMs / 1000));
    } else if (is(what, "canfail")) {
        const long n = strtol(arg, nullptr, 10);
        if (n < 1 || n > 100) {
            Serial.println("Give 1 to 100 starts.");
            return;
        }
        canFailStarts(uint32_t(n));
        app::requests.canRestart.store(true);
        Serial.printf("The next %ld CAN starts fail; CAN starts again now.\n", n);
    } else if (is(what, "displayfail")) {
        const long n = strtol(arg, nullptr, 10);
        if (n < 1 || n > 100) {
            Serial.println("Give 1 to 100 starts.");
            return;
        }
        displayFailStarts(uint32_t(n));
        Serial.printf("After the restart the first %ld starts of the screen fail.\n", n);
        rebootSoon();
    } else if (is(what, "heat")) {
        const bool off = is(arg, "off");
        const float c = strtof(arg, nullptr);
        if (!off && !(c > 0 && c < 150)) {
            Serial.println("Use: test heat <C>|off");
            return;
        }
        app::testOwnHeat(off ? NAN : c);
        if (off) Serial.println("The display's own temperature comes from its sensor again.");
        else Serial.printf("The display does as if it were %.0f C itself. It dims when that is switched on (Display tab, Screen).\n", double(c));
    } else if (is(what, "readfail")) {
        app::requests.failPieceRead.store(true);
        Serial.println("The next piece of a page background that is read fails, as when its file is gone.");
    } else if (is(what, "nostorage")) {
        storage::failNextStart();
        Serial.println("The next start does as if the storage cannot be opened. Your settings stay, unless you erase it "
                       "then; the start after that is normal again.");
        rebootSoon();
    } else {
        Serial.println("Use: test canfail <n>, test displayfail <n>, test hang can|display, test crash, test heat <C>|off, test readfail, test nostorage");
    }
}

// Applies a change to the screen config, saves it and reloads.
template <typename Fn>
void changeScreen(Fn fn) {
    if (app::safeMode()) {  // the screen shown is the standard one, not yours: never save it
        Serial.println("Safe mode: change the screen on the web page (it edits your stored settings), or restart.");
        return;
    }
    const auto rt = app::runtime();
    if (rt->screenUnread) {
        Serial.println("Your screen settings cannot be read, and this would be saved over them. Restart, or put a backup back on the web page.");
        return;
    }
    dash::ScreenConfig cfg = rt->screen;
    fn(cfg);
    std::string err;
    if (app::saveScreen(cfg, err)) {
        Serial.println("Saved.");
    } else {
        Serial.printf("Could not save: %s\n", err.c_str());
    }
}

// The commands. Each gets the two words after it (nullptr: not given) and returns false when
// it cannot do anything with them: the console then says it does not know the command.

bool cmdHelp(char*, char*) {
    printHelp();
    return true;
}

bool cmdStats(char*, char*) {
    printStats();
    return true;
}

bool cmdErrors(char* what, char*) {
    if (what && is(what, "clear")) {
        canClearErrorCodes();
        Serial.println("Error codes cleared.");
        return true;
    }
    const std::string codes = canErrorCodesText("  ", 0);
    Serial.print(codes.empty() ? "No bus errors since the CAN start or 'errors clear'.\n"
                               : ("Bus errors by code (count, code, kind, sending or receiving, where):\n" + codes).c_str());
    return true;
}

bool cmdConfig(char*, char*) {
    config::print(app::getConfig(), Serial);
    return true;
}

void listProfiles() {
    std::string err;
    profiles::Index idx;
    if (!profiles::readIndex(idx, err)) {
        Serial.printf("No profile index: %s\n", err.c_str());
        return;
    }
    for (const profiles::IndexEntry& e : idx.profiles) {
        Serial.printf("%s %-12s %s\n", e.id == idx.active ? "*" : " ", e.id.c_str(), e.name.c_str());
    }
}

bool cmdProfile(char* what, char* id) {
    if (what == nullptr) {
        printProfile();
    } else if (is(what, "reload")) {
        reload();
    } else if (is(what, "list")) {
        listProfiles();
    } else if (is(what, "use") && id) {
        std::string err;
        if (profiles::setActive(id, err)) {
            reload();
        } else {
            Serial.printf("Cannot switch: %s\n", err.c_str());
        }
    } else {
        Serial.println("Use: profile [reload|list|use <id>]");
    }
    return true;
}

bool cmdValues(char*, char*) {
    printValues();
    return true;
}

bool cmdBitrate(char* kbit, char*) {
    if (!kbit) return false;
    const dash::ProfileMeta meta = app::runtime()->profile.meta;
    uint32_t rate = meta.bitrate;  // kept as fallback when switching to auto
    const bool autoRate = is(kbit, "auto");
    if (!autoRate) {
        const long k = strtol(kbit, nullptr, 10);
        if (k <= 0 || !dash::isCanBitrate(uint32_t(k) * 1000)) {
            Serial.println("Use 125, 250, 500, 1000 or auto.");
            return true;
        }
        rate = uint32_t(k) * 1000;
    }
    std::string err;
    if (!profiles::setCanSettings(rate, autoRate, err)) {
        Serial.printf("Could not save: %s\n", err.c_str());
        return true;
    }
    Serial.printf("Profile %s: %lu kbit/s %s. ", meta.id.c_str(), (unsigned long)(rate / 1000),
                  autoRate ? "(auto)" : "(fixed)");
    reload();
    app::requests.canRestart.store(true);
    return true;
}

bool cmdTiming(char* sample, char* width) {
    if (!sample) return false;
    if (is(sample, "default")) {
        canSetTiming(0, 0);
        Serial.println("CAN restarts with the driver's bit timing.");
        return true;
    }
    const long sp = strtol(sample, nullptr, 10);
    const long sjw = width ? strtol(width, nullptr, 10) : 0;
    if (sp < 500 || sp > 950 || sjw < 1 || sjw > 4) {
        Serial.println("Use: timing <500-950> <1-4> (sample point in permille, SJW) or timing default");
        return true;
    }
    canSetTiming(uint16_t(sp), uint8_t(sjw));
    Serial.println("CAN restarts with this bit timing until the next restart; 'stats' shows it.");
    return true;
}

bool cmdListen(char* onOff, char*) {
    bool on;
    if (!parseOnOff(onOff, on)) {
        Serial.println("Use: listen on|off");
        return true;
    }
    saved(app::updateConfig([&](DeviceConfig& c) { c.can.listenOnly = on; }));
    app::requests.canRestart.store(true);
    return true;
}

bool cmdPins(char* txText, char* rxText) {
    if (!txText || !rxText) return false;
    const int tx = atoi(txText);
    const int rx = atoi(rxText);
    if (tx < 0 || tx > 48 || rx < 0 || rx > 48 || tx == rx) {
        Serial.println("Invalid pins.");
        return true;
    }
    saved(app::updateConfig([&](DeviceConfig& c) {
        c.can.txPin = int8_t(tx);
        c.can.rxPin = int8_t(rx);
    }));
    app::requests.canRestart.store(true);
    return true;
}

bool cmdLog(char* mode, char*) {
    if (!mode) return false;
    if (is(mode, "off")) app::requests.logMode.store(uint8_t(app::LogMode::Off));
    else if (is(mode, "summary")) app::requests.logMode.store(uint8_t(app::LogMode::Summary));
    else if (is(mode, "raw")) app::requests.logMode.store(uint8_t(app::LogMode::Raw));
    else Serial.println("Use: log off|summary|raw");
    return true;
}

bool cmdDemo(char* onOff, char*) {
    bool on;
    if (!parseOnOff(onOff, on)) {
        Serial.println("Use: demo on|off");
        return true;
    }
    app::requests.demo.store(on);
    Serial.println(on ? "Demo on: fake values." : "Demo off: values go stale until CAN data arrives.");
    return true;
}

bool cmdLayouts(char*, char*) {
    printLayouts();
    return true;
}

bool cmdLayout(char* id, char*) {
    if (!id) return false;
    const dash::Layout* l = dash::LayoutRegistry::find(id);
    if (l == nullptr) {
        Serial.println("Unknown layout. Type 'layouts'.");
        return true;
    }
    // Keeps the old layout's setup for later.
    const uint8_t page = app::shownPage(*app::runtime());
    changeScreen([&](dash::ScreenConfig& c) { c.pages[page < c.pages.size() ? page : 0].switchLayout(l->meta().id); });
    return true;
}

bool cmdPage(char* number, char*) {
    if (!number) return false;
    const long n = strtol(number, nullptr, 10);
    const size_t pages = app::runtime()->screen.pages.size();
    if (n < 1 || size_t(n) > pages) {
        Serial.printf("Use 1..%u.\n", unsigned(pages));
        return true;
    }
    Serial.println(!app::showPage(uint8_t(n - 1)) ? "Busy, try again."
                   : app::safeMode()              ? "Shown (safe mode: not saved)."
                   : app::runtime()->screenUnread ? "Shown (not saved: your screen settings cannot be read)."
                                                  : "Shown (saved in a moment).");
    return true;
}

bool cmdNav(char* name, char*) {
    if (!name) return false;
    dash::NavAction action;
    if (!dash::navActionFromName(name, action)) {
        Serial.println("Use: nav left|right|up|down|click");
        return true;
    }
    if (!input::post(action)) Serial.println("Input queue full.");
    return true;
}

bool cmdShift(char* onOff, char*) {
    bool on;
    if (!parseOnOff(onOff, on)) {
        Serial.println("Use: shift on|off");
        return true;
    }
    changeScreen([&](dash::ScreenConfig& c) { c.pixelShift = on; });
    return true;
}

bool cmdBright(char* level, char*) {
    if (!level) return false;
    const long v = strtol(level, nullptr, 10);
    if (v < 0 || v > 255) {
        Serial.println("Use 0..255.");
        return true;
    }
    app::requests.brightness.store(int16_t(v));
    saved(app::updateConfig([&](DeviceConfig& c) { c.display.brightness = uint8_t(v); }));
    return true;
}

bool cmdTouch(char* onOff, char*) {
    if (onOff) {
        bool on;
        if (!parseOnOff(onOff, on)) {
            Serial.println("Use: touch [on|off]");
            return true;
        }
        saved(app::updateConfig([&](DeviceConfig& c) { c.display.touch = on; }));
        return true;
    }
    const TouchStatus t = touchStatus();
    Serial.printf("Touch:    %s, the controller %s\n", app::getConfig().display.touch ? "on" : "off",
                  t.found ? "answers" : "does not answer (no touch)");
    Serial.printf("          %lu actions, %lu readings without an answer", (unsigned long)t.gestures,
                  (unsigned long)t.readFailures);
    if (t.gestures > 0) Serial.printf("; the last: %s, %.1f s ago", dash::gestureName(t.last), t.lastAgoMs / 1000.0);
    Serial.println();
    return true;
}

bool cmdMotion(char*, char*) {
    const MotionStatus m = motionStatus();
    if (m.address == 0) {
        Serial.println("Motion:   no sensor found");
        return true;
    }
    Serial.printf("Motion:   the sensor at 0x%02X %s; %lu readings, %lu without an answer\n", m.address,
                  m.works ? "answers" : "does not answer", (unsigned long)m.readings, (unsigned long)m.readFailures);
    Serial.printf("          it measures x %.3f, y %.3f, z %.3f g: %s\n", m.measured.x, m.measured.y, m.measured.z,
                  m.still ? "still" : "it moves");
    if (m.hasForces) {
        Serial.printf("          to the right %.2f g, forwards %.2f g, together %.2f g\n", m.forces.g[size_t(dash::Motion::Lateral)],
                      m.forces.g[size_t(dash::Motion::Longitudinal)], m.forces.g[size_t(dash::Motion::Total)]);
    } else {
        Serial.println("          not levelled: no G-forces (web page: Display, Motion sensor)");
    }
    return true;
}

bool cmdPanel(char* name, char*) {
    if (!name) return false;
    PanelType panel;
    if (!panelTypeFromName(name, panel)) {
        Serial.println("Use: panel auto|co5300|sh8601");
        return true;
    }
    saved(app::updateConfig([&](DeviceConfig& c) { c.display.panel = panel; }));
    rebootSoon();
    return true;
}

bool cmdRotate(char* degrees, char*) {
    if (!degrees) return false;
    const long deg = strtol(degrees, nullptr, 10);
    if (deg != 0 && deg != 90 && deg != 180 && deg != 270) {
        Serial.println("Use: rotate 0|90|180|270");
        return true;
    }
    saved(app::updateConfig([&](DeviceConfig& c) { c.display.rotation = uint8_t(deg / 90); }));
    rebootSoon();
    return true;
}

bool cmdOffset(char* xText, char* yText) {
    const bool autoOffset = xText && is(xText, "auto");
    if (!xText || (!yText && !autoOffset)) return false;
    const int x = autoOffset ? -1 : atoi(xText);
    const int y = autoOffset ? -1 : atoi(yText);
    if (!autoOffset && (x < 0 || x > 64 || y < 0 || y > 64)) {
        Serial.println("Use 0..64, or 'offset auto'.");
        return true;
    }
    saved(app::updateConfig([&](DeviceConfig& c) {
        c.display.offsetX = int16_t(x);
        c.display.offsetY = int16_t(y);
    }));
    rebootSoon();
    return true;
}

bool cmdWifi(char* what, char*) {
    if (what && is(what, "reset")) {
        std::string err;
        Serial.println(net::resetToDefaults(err) ? "Wi-Fi back to MX5-Dash, with a new password: see the screen, or 'wifi'." : err.c_str());
    } else if (what && is(what, "scan")) {
        scanWifi();
    } else {
        printWifi();
    }
    return true;
}

bool cmdCrash(char* what, char*) {
    if (what && is(what, "clear")) {
        app::clearCrashReport();
        Serial.println("Crash report deleted.");
        return true;
    }
    const std::string text = app::crashReport().text;
    Serial.print(text.empty() ? "No crash report.\n" : text.c_str());
    return true;
}

bool cmdStorage(char* what, char* sure) {
    if (!what) {
        if (storage::ready()) {
            Serial.printf("The storage works: %u KB free.\n", unsigned(storage::freeBytes() / 1024));
        } else {
            Serial.printf("%s Nothing was erased, and nothing can be saved.\n"
                          "A restart may help ('reboot'). If not, 'storage erase yes' formats it: ALL your settings,\n"
                          "profiles and pictures are lost, and the dashboard starts as a new one.\n",
                          storage::kNotOpen);
        }
        return true;
    }
    if (!is(what, "erase")) return false;
    if (!sure || !is(sure, "yes")) {
        Serial.println("This erases ALL your settings, profiles and pictures. If you are sure: storage erase yes");
        return true;
    }
    std::string err;
    if (!storage::erase(err)) {
        Serial.println(err.c_str());
        return true;
    }
    Serial.println("Erased. The dashboard starts as a new one, with a new Wi-Fi password.");
    rebootSoon();
    return true;
}

bool cmdReboot(char*, char*) {
    rebootSoon();
    return true;
}

bool cmdTest(char* what, char* arg) {
    if (!what) return false;
    runTest(what, arg ? arg : "");
    return true;
}

// printHelp() says what each does.
const struct {
    const char* name;
    bool (*run)(char* a1, char* a2);
} kCommands[] = {
    {"help", cmdHelp},       {"?", cmdHelp},           {"stats", cmdStats},   {"errors", cmdErrors},
    {"config", cmdConfig},   {"profile", cmdProfile},  {"values", cmdValues}, {"bitrate", cmdBitrate},
    {"timing", cmdTiming},   {"listen", cmdListen},    {"pins", cmdPins},     {"log", cmdLog},
    {"demo", cmdDemo},       {"layouts", cmdLayouts},  {"layout", cmdLayout}, {"page", cmdPage},
    {"nav", cmdNav},         {"shift", cmdShift},      {"bright", cmdBright}, {"touch", cmdTouch},
    {"panel", cmdPanel},     {"rotate", cmdRotate},    {"offset", cmdOffset}, {"wifi", cmdWifi},
    {"reboot", cmdReboot},   {"crash", cmdCrash},      {"storage", cmdStorage}, {"test", cmdTest},
    {"motion", cmdMotion},
};

void handle(char* line) {
    char* save = nullptr;
    char* name = strtok_r(line, " \t", &save);
    if (name == nullptr) return;
    char* a1 = strtok_r(nullptr, " \t", &save);
    char* a2 = strtok_r(nullptr, " \t", &save);
    for (const auto& command : kCommands) {
        if (is(name, command.name) && command.run(a1, a2)) return;
    }
    Serial.printf("Unknown command '%s'. Type 'help'.\n", name);
}

void consoleTask(void*) {
    dash::LineReader<kLineMax> reader;
    for (;;) {
        while (Serial.available() > 0) {
            char* line = reader.feed(Serial.read());
            if (line == nullptr) continue;
            Serial.printf("> %s\n", line);
            handle(line);
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

}  // namespace

void startConsole() {
    xTaskCreatePinnedToCore(consoleTask, "console", 8192, nullptr, kConsolePriority, nullptr,
                            kConsoleCore);
}

}  // namespace tasks
