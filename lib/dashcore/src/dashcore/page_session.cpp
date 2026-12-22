#include "page_session.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

#include "request_guard.h"

namespace dash {
namespace {

constexpr size_t kDigest = 64;     // hex digits of 32 bytes
constexpr size_t kTimeDigits = 8;  // of a challenge: when it was made, 24 random digits, its code
constexpr size_t kMadeDigits = 32;
constexpr size_t kChallengeDigits = 64;

bool isHex(const std::string& s, size_t digits) {
    return s.size() == digits && std::all_of(s.begin(), s.end(), [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
    });
}

}  // namespace

std::string loginProof(HmacHex hmac, const PageAccess& page, const std::string& challenge) {
    return hmac(page.hash, "mx5dash login\n" + challenge);
}

std::string deviceSecret(HmacHex hmac, const PageAccess& page) {
    if (page.devices.empty()) return "";
    return hmac(page.hash, "mx5dash device\n" + page.devices);
}

std::string sessionProof(HmacHex hmac, const std::string& secret, const std::string& challenge) {
    return hmac(secret, "mx5dash session\n" + challenge);
}

std::string sessionKey(HmacHex hmac, const std::string& secret, const std::string& challenge,
                       const std::string& session) {
    return hmac(secret, "mx5dash key\n" + challenge + "\n" + session);
}

std::string requestCode(HmacHex hmac, const std::string& key, const RequestLine& line, uint32_t counter,
                        const std::string& content) {
    return hmac(key, line.method + "\n" + line.uri + "\n" + line.contentType + "\n" + std::to_string(counter) + "\n" +
                         content);
}

bool parseRequestCode(const std::string& header, RequestCode& out) {
    std::string parts[4];
    size_t from = 0;
    for (size_t i = 0; i < 4; ++i) {
        const size_t dot = i < 3 ? header.find('.', from) : header.size();
        if (dot == std::string::npos) return false;
        parts[i] = header.substr(from, dot - from);
        from = dot + 1;
    }
    const std::string& n = parts[1];
    if (n.empty() || n.size() > 10 || n[0] == '0') return false;
    unsigned long long counter = 0;
    for (const char c : n) {
        if (c < '0' || c > '9') return false;
        counter = counter * 10 + unsigned(c - '0');
    }
    if (counter > 0xFFFFFFFFull) return false;
    if (!isHex(parts[0], kSessionIdBytes * 2) || !isHex(parts[2], kDigest) || !isHex(parts[3], kDigest)) return false;
    out = RequestCode{parts[0], uint32_t(counter), parts[2], parts[3]};
    return true;
}

// ---- Challenges ----------------------------------------------------------------------------------

void Challenges::begin(HmacHex hmac, const std::string& key) {
    hmac_ = hmac;
    key_ = key;
}

std::string Challenges::codeOf(const std::string& text) const {
    return hmac_ == nullptr ? "" : hmac_(key_, "mx5dash challenge\n" + text).substr(0, kChallengeDigits - kMadeDigits);
}

std::string Challenges::make(const std::string& random, uint32_t nowMs) const {
    char at[kTimeDigits + 1];
    std::snprintf(at, sizeof at, "%08lx", static_cast<unsigned long>(nowMs));
    const std::string made = at + random.substr(0, kMadeDigits - kTimeDigits);
    return made + codeOf(made);
}

bool Challenges::open(const std::string& challenge, uint32_t nowMs) const {
    if (!isHex(challenge, kChallengeDigits)) return false;
    const std::string made = challenge.substr(0, kMadeDigits);
    if (!sameSecret(challenge.substr(kMadeDigits), codeOf(made))) return false;
    const uint32_t atMs = uint32_t(std::strtoul(made.substr(0, kTimeDigits).c_str(), nullptr, 16));
    // As a plain difference: an old one stays shut when millis() is halfway round.
    if (nowMs - atMs >= kLifeMs) return false;
    return std::find(std::begin(used_), std::end(used_), challenge) == std::end(used_);
}

void Challenges::use(const std::string& challenge) {
    used_[next_] = challenge;
    next_ = (next_ + 1) % kUsed;
}

// ---- CounterWindow -------------------------------------------------------------------------------

bool CounterWindow::used(uint32_t n) const {
    if (n == 0) return true;
    if (n > top_) return false;
    if (top_ - n >= kSize) return true;
    return (bits_[n % kSize / 32] >> (n % 32)) & 1u;
}

void CounterWindow::use(uint32_t n) {
    if (n > top_) {
        // The places of the numbers between belong to numbers of long ago: free them.
        const uint32_t steps = std::min(n - top_, kSize);
        for (uint32_t i = 0; i < steps; ++i) bits_[(n - i) % kSize / 32] &= ~(1u << ((n - i) % 32));
        top_ = n;
    }
    if (top_ - n < kSize) bits_[n % kSize / 32] |= 1u << (n % 32);
}

// ---- Sessions ------------------------------------------------------------------------------------

void Sessions::open(const std::string& id, const std::string& key) {
    Session* place = &places_[0];
    for (Session& s : places_) {
        if (s.id.empty()) {
            place = &s;
            break;
        }
        if (s.turn < place->turn) place = &s;
    }
    *place = Session{};
    place->id = id;
    place->key = key;
    place->turn = ++turn_;
}

void Sessions::clear() {
    for (Session& s : places_) s = Session{};
}

CodeState Sessions::check(HmacHex hmac, const std::string& header, const RequestLine& line, RequestCode& code) {
    if (header.empty()) return CodeState::None;
    RequestCode given;
    if (!parseRequestCode(header, given)) return CodeState::Unknown;
    for (Session& s : places_) {
        if (s.id != given.session) continue;
        if (!sameSecret(given.code, requestCode(hmac, s.key, line, given.counter, given.content))) return CodeState::Unknown;
        code = given;
        if (s.counters.used(given.counter)) return CodeState::Repeated;
        s.counters.use(given.counter);
        s.turn = ++turn_;
        return CodeState::Right;
    }
    return CodeState::Unknown;
}

// ---- LastAnswers ---------------------------------------------------------------------------------

void LastAnswers::keep(const RequestCode& code, const Answer& answer) {
    if (answer.json.size() > kMaxBytes) return;
    places_[next_] = Place{code.session, code.counter, answer};
    next_ = (next_ + 1) % kPlaces;
}

const LastAnswers::Answer* LastAnswers::find(const RequestCode& code) const {
    for (const Place& p : places_) {
        if (!p.session.empty() && p.session == code.session && p.counter == code.counter) return &p.answer;
    }
    return nullptr;
}

void LastAnswers::clear() {
    for (Place& p : places_) p = Place{};
}

}  // namespace dash
