#include "page_password.h"

#include <esp_random.h>
#include <mbedtls/pkcs5.h>

#include "dashcore/request_guard.h"

namespace net {
namespace {

constexpr uint32_t kRounds = 10000;
constexpr size_t kSaltBytes = 16;
constexpr size_t kHashBytes = 32;
constexpr size_t kKeyBytes = 32;

std::string toHex(const uint8_t* data, size_t len) {
    static const char digits[] = "0123456789abcdef";
    std::string out;
    out.reserve(len * 2);
    for (size_t i = 0; i < len; ++i) {
        out.push_back(digits[data[i] >> 4]);
        out.push_back(digits[data[i] & 15]);
    }
    return out;
}

// The hash as hex, "" when it could not be made. The salt goes in as its hex text.
std::string hashOf(const std::string& password, const std::string& salt, uint32_t rounds) {
    uint8_t hash[kHashBytes];
    if (rounds == 0 || mbedtls_pkcs5_pbkdf2_hmac_ext(
                           MBEDTLS_MD_SHA256, reinterpret_cast<const unsigned char*>(password.data()), password.size(),
                           reinterpret_cast<const unsigned char*>(salt.data()), salt.size(), rounds, sizeof hash,
                           hash) != 0) {
        return "";
    }
    return toHex(hash, sizeof hash);
}

}  // namespace

std::string randomHex(size_t bytes) {
    std::string raw(bytes, '\0');
    esp_fill_random(&raw[0], raw.size());
    return toHex(reinterpret_cast<const uint8_t*>(raw.data()), raw.size());
}

bool setPagePassword(const std::string& password, dash::PageAccess& out) {
    const std::string salt = randomHex(kSaltBytes);
    const std::string hash = hashOf(password, salt, kRounds);
    if (hash.empty()) return false;
    out.salt = salt;
    out.hash = hash;
    out.rounds = kRounds;
    out.key = randomHex(kKeyBytes);
    return true;
}

bool isPagePassword(const std::string& password, const dash::PageAccess& page) {
    return page.hasPassword() && dash::sameSecret(hashOf(password, page.salt, page.rounds), page.hash);
}

}  // namespace net
