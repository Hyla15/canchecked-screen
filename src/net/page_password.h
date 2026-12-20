#pragma once

#include <string>

#include "dashcore/wifi_config.h"

// The password for the web page on the home network or hotspot (dashcore/request_guard.h). Only
// a salted PBKDF2 hash of it is kept, so nobody can read it from the file.
namespace net {

// A dash::SetPagePassword: new salt, hash and key. Takes a moment, on purpose.
bool setPagePassword(const std::string& password, dash::PageAccess& out);

// True when `password` is the one `page` was made with. As slow.
bool isPagePassword(const std::string& password, const dash::PageAccess& page);

// `bytes` random bytes as hex.
std::string randomHex(size_t bytes);

}  // namespace net
