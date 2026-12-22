#include "page_password.h"

#include <esp_random.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <mbedtls/md.h>
#include <mbedtls/pkcs5.h>

#include "app/app_state.h"
#include "dashcore/ms_time.h"
#include "dashcore/text_util.h"

namespace net {
namespace {

// For a new password. One that was set before keeps the rounds it was made with (PageAccess::rounds).
// Every guess costs this much; the phone does them to log in (web/js/profile/sha256.js).
constexpr uint32_t kRounds = 100000;
constexpr size_t kSaltBytes = 16;
constexpr size_t kHashBytes = 32;
constexpr size_t kDevicesBytes = 16;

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
    // Seconds of work on the web server's task: let the other tasks of this core go first.
    const UBaseType_t priority = uxTaskPriorityGet(nullptr);
    const uint32_t start = millis();
    vTaskPrioritySet(nullptr, tskIDLE_PRIORITY + 1);
    const std::string hash = hashOf(password, salt, kRounds);
    vTaskPrioritySet(nullptr, priority);
    app::logf("[wifi] hashing the page's password took %lu ms (%lu rounds)", (unsigned long)dash::msAge(millis(), start),
              (unsigned long)kRounds);
    if (hash.empty()) return false;
    out.salt = salt;
    out.hash = hash;
    out.rounds = kRounds;
    out.devices = newDevices();
    return true;
}

std::string newDevices() { return randomHex(kDevicesBytes); }

std::string hmacSha256(const std::string& keyHex, const std::string& text) {
    uint8_t key[kHashBytes];
    if (keyHex.size() != sizeof key * 2) return "";
    for (size_t i = 0; i < sizeof key; ++i) {
        const int hi = dash::hexDigit(keyHex[2 * i]), lo = dash::hexDigit(keyHex[2 * i + 1]);
        if (hi < 0 || lo < 0) return "";
        key[i] = uint8_t(hi << 4 | lo);
    }
    uint8_t mac[32];
    if (mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), key, sizeof key,
                        reinterpret_cast<const unsigned char*>(text.data()), text.size(), mac) != 0) {
        return "";
    }
    return toHex(mac, sizeof mac);
}

Sha256::Sha256() {
    mbedtls_sha256_init(&ctx_);
    ok_ = mbedtls_sha256_starts(&ctx_, 0) == 0;
}

Sha256::~Sha256() { mbedtls_sha256_free(&ctx_); }

void Sha256::add(const void* data, size_t len) {
    ok_ = ok_ && mbedtls_sha256_update(&ctx_, static_cast<const unsigned char*>(data), len) == 0;
}

std::string Sha256::finish() {
    uint8_t digest[32];
    ok_ = ok_ && mbedtls_sha256_finish(&ctx_, digest) == 0;
    return ok_ ? toHex(digest, sizeof digest) : "";
}

}  // namespace net
