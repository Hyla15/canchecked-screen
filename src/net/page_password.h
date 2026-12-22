#pragma once

#include <string>

#include "dashcore/wifi_config.h"

// The password for the web page on the home network or hotspot (dashcore/request_guard.h). Only
// a salted PBKDF2 hash of it is kept, so nobody can read it from the file.
namespace net {

// A dash::SetPagePassword: new salt, hash and key; `open` stays. Takes seconds, on purpose: not with
// a mutex held that another task waits for.
bool setPagePassword(const std::string& password, dash::PageAccess& out);

// True when `answer` (hex) is HMAC-SHA256 of `challenge`'s text, keyed with the hash `page`
// keeps: the page made it from the right password (dash::LoginChallenges). Quick: the slow part,
// PBKDF2, is done by the phone.
bool isLoginAnswer(const std::string& challenge, const std::string& answer, const dash::PageAccess& page);

// A new key for the page (dash::PageAccess::key): every device that had the old one logs in again.
std::string newPageKey();

// `bytes` random bytes as hex.
std::string randomHex(size_t bytes);

}  // namespace net
