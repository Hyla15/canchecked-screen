#include "page_password.h"

#include <esp_random.h>
#include <mbedtls/md.h>
#include <mbedtls/pkcs5.h>

#include "dashcore/request_guard.h"
#include "dashcore/text_util.h"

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
    out.key = newPageKey();
    return true;
}

std::string newPageKey() { return randomHex(kKeyBytes); }

bool isLoginAnswer(const std::string& challenge, const std::string& answer, const dash::PageAccess& page) {
    if (!page.hasPassword() || page.hash.size() != kHashBytes * 2 || challenge.empty()) return false;
    uint8_t key[kHashBytes];
    for (size_t i = 0; i < kHashBytes; ++i) {
        const int hi = dash::hexDigit(page.hash[2 * i]), lo = dash::hexDigit(page.hash[2 * i + 1]);
        if (hi < 0 || lo < 0) return false;
        key[i] = uint8_t(hi << 4 | lo);
    }
    uint8_t mac[32];
    if (mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), key, sizeof key,
                        reinterpret_cast<const unsigned char*>(challenge.data()), challenge.size(), mac) != 0) {
        return false;
    }
    return dash::sameSecret(answer, toHex(mac, sizeof mac));
}

}  // namespace net
