#pragma once

#include <ArduinoJson.h>

#include <cstdint>
#include <string>

// Updates from GitHub, only when the dashboard has internet through a home network or a
// phone hotspot (Network tab). The dashboard looks for the latest release of RELEASE_REPO
// (platformio.ini) shortly after it gets internet and twice a day after that; the user
// starts the install on the Update page. The download goes through ota::Installer, so it
// gets the same checks and rollback as an uploaded file, plus GitHub's SHA-256 when the
// release lists one.
//
// Checking and downloading run in a short-lived task of their own: TLS and a 1.5 MB
// download take a while, and the net task must keep serving the web page meanwhile.
namespace online {

// At boot, before the tasks start.
void begin();

// Net task, every loop: starts the automatic check when it is due.
void loop(uint32_t nowMs);

// Looks for a new release now. False with a message if that is not possible right now.
bool requestCheck(std::string& error);

// Downloads and installs `version`, which the last check found. The dashboard restarts
// when it is done. False with a message if it cannot start.
bool requestInstall(const std::string& version, std::string& error);

// The version a check found that is newer than this firmware, "" if none. For the live
// message, so the page can mark the Update tab.
std::string availableVersion();

// State for GET /api/update ("online").
void describe(JsonObject out);

// The GitHub repository releases come from, "owner/name".
const char* repository();

}  // namespace online
