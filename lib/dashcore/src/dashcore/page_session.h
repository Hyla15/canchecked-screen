#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include "wifi_config.h"

// The page on a home network or hotspot, where anybody can listen in (docs/web-api.md, Security):
//
//  1. Logging in, once per device: the page proves that it has the password (loginProof), and then it
//     and the dashboard both work out the same secret for the device (deviceSecret). The page keeps
//     it; it never crosses the network.
//  2. A session, for every tab and after every start of the dashboard: the page answers a challenge
//     with that secret (sessionProof), and both work out the session's key (sessionKey).
//  3. Every request has a code made with that key (requestCode), over all that it asks, its content
//     and a number that counts once. So who overhears a request can send nothing with it, not even the
//     same request again.
//
// The page does the same in web/js/model/page_session.js; test/fixtures/page_session.json has
// examples that both are tested with. Keys, digests and random numbers are lowercase hex texts here.
namespace dash {

// HMAC-SHA256 of `text` with the 32 bytes of `keyHex` as the key, in hex; "" when it cannot be made (also
// for a key that is something else). The ESP32's crypto in the firmware (net::hmacSha256).
using HmacHex = std::string (*)(const std::string& keyHex, const std::string& text);

// Every text begins with what it is for, so that none can pass for another one.
std::string loginProof(HmacHex hmac, const PageAccess& page, const std::string& challenge);
// Another one with every new PageAccess::hash or PageAccess::devices. "" without a password.
std::string deviceSecret(HmacHex hmac, const PageAccess& page);
std::string sessionProof(HmacHex hmac, const std::string& secret, const std::string& challenge);
std::string sessionKey(HmacHex hmac, const std::string& secret, const std::string& challenge, const std::string& session);

// What a request asks, as it is on the wire: "PUT", "/api/profiles/file?id=a&name=b", the header
// Content-Type ("" without one).
struct RequestLine {
    std::string method;
    std::string uri;
    std::string contentType;
};
// `content`: SHA-256 of the request's content, also when that is empty.
std::string requestCode(HmacHex hmac, const std::string& key, const RequestLine& line, uint32_t counter,
                        const std::string& content);

// The header that has it: "<session>.<counter>.<content>.<code>", at most 157 characters.
constexpr const char* kCodeHeader = "X-Dash-Code";
constexpr size_t kSessionIdBytes = 8;
struct RequestCode {
    std::string session;
    uint32_t counter = 0;  // from 1
    std::string content;
    std::string code;
};
// False, with `out` untouched, for anything else than that.
bool parseRequestCode(const std::string& header, RequestCode& out);

// The challenges that logging in and starting a session answer. The dashboard keeps none of those it
// gives out: a challenge says when it was made and has a code of its own, so asking for many of them
// pushes nobody else's out. It counts once, and only for a short while.
class Challenges {
public:
    static constexpr uint32_t kLifeMs = 30000;
    static constexpr size_t kUsed = 16;

    // `key`: 32 random bytes, new at every start.
    void begin(HmacHex hmac, const std::string& key);
    // `random`: 12 random bytes.
    std::string make(const std::string& random, uint32_t nowMs) const;
    // Whether an answer to it can still count.
    bool open(const std::string& challenge, uint32_t nowMs) const;
    // The answer was right. Only then: or anybody could fill the list of those that were used.
    void use(const std::string& challenge);

private:
    std::string codeOf(const std::string& text) const;

    HmacHex hmac_ = nullptr;
    std::string key_;
    std::string used_[kUsed];  // the oldest is written over
    size_t next_ = 0;
};

// Which numbers of a session were used. Requests overtake each other on their way, so a lower number
// than the last one is fine as long as it is new.
class CounterWindow {
public:
    static constexpr uint32_t kSize = 256;

    // True when it was here before, or is too old to know that.
    bool used(uint32_t n) const;
    void use(uint32_t n);

private:
    uint32_t top_ = 0;
    uint32_t bits_[kSize / 32] = {};  // of the kSize numbers up to top_: bit n % kSize
};

enum class CodeState : uint8_t {
    None,      // the request has no code
    Unknown,   // not a code of a session that is open: nothing was done with it
    Repeated,  // right, but its number was used
    Right,
};

// The sessions that are open: one for every tab. A new one takes the place of the one that was used the
// longest ago; the page of that one starts another by itself.
class Sessions {
public:
    static constexpr size_t kPlaces = 16;

    void open(const std::string& id, const std::string& key);
    void clear();
    // Whether the request `line` with this kCodeHeader is one of an open session. When it is Right, its
    // number is used from now on. `code`: what the header says, for Repeated and Right. The content has
    // still to be compared with it.
    CodeState check(HmacHex hmac, const std::string& header, const RequestLine& line, RequestCode& code);

private:
    struct Session {
        std::string id;  // "" when free
        std::string key;
        CounterWindow counters;
        uint32_t turn = 0;  // of the last request
    };
    Session places_[kPlaces];
    uint32_t turn_ = 0;
};

// The answers to the last changes. A browser that finds its connection dead sends a request again by
// itself, with the same number (Chrome does so with a PUT). The dashboard does not carry it out twice,
// but it can say what came of the first.
class LastAnswers {
public:
    static constexpr size_t kPlaces = 8;
    static constexpr size_t kMaxBytes = 512;

    struct Answer {
        bool whole = false;  // false: the content of the first did not arrive, so nothing was done
        std::string status;  // "200 OK"
        std::string json;
    };

    // Not kept when it is long.
    void keep(const RequestCode& code, const Answer& answer);
    const Answer* find(const RequestCode& code) const;
    void clear();

private:
    struct Place {
        std::string session;  // "" when free
        uint32_t counter = 0;
        Answer answer;
    };
    Place places_[kPlaces];
    size_t next_ = 0;
};

}  // namespace dash
