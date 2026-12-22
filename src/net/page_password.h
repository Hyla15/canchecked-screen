#pragma once

#include <mbedtls/sha256.h>

#include <string>

#include "dashcore/wifi_config.h"

// The password for the web page on the home network or hotspot (dashcore/page_session.h), and the
// crypto of the ESP32 for it. Only a salted PBKDF2 hash of the password is kept, so nobody can read it
// from the file.
namespace net {

// A dash::SetPagePassword: new salt, hash and `devices`; `open` stays. Takes seconds, on purpose: not with
// a mutex held that another task waits for.
bool setPagePassword(const std::string& password, dash::PageAccess& out);

// A new dash::PageAccess::devices: every device that logged in before has to do it again.
std::string newDevices();

// A dash::HmacHex. Quick: the slow part of logging in, PBKDF2, is done by the phone.
std::string hmacSha256(const std::string& keyHex, const std::string& text);

// SHA-256 of what comes in in pieces.
class Sha256 {
public:
    Sha256();
    ~Sha256();
    Sha256(const Sha256&) = delete;
    Sha256& operator=(const Sha256&) = delete;

    void add(const void* data, size_t len);
    // In hex, "" when something went wrong. Nothing can be added after it.
    std::string finish();

private:
    mbedtls_sha256_context ctx_;
    bool ok_ = false;
};

// `bytes` random bytes as hex.
std::string randomHex(size_t bytes);

}  // namespace net
