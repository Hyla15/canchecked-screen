#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include "page_session.h"
#include "wifi_config.h"

// Which requests the web API answers (docs/web-api.md, Security). Who is asking decides:
//
//  - On the dashboard's own Wi-Fi the Wi-Fi password is the lock. What is left to stop is
//    another website that the phone has open:
//     - Cross-site request forgery: a site can make the browser send a form or a "simple"
//       fetch to http://192.168.4.1/ without asking. Such a request can only carry the content
//       type of a form (application/x-www-form-urlencoded, multipart/form-data, text/plain) or
//       none. A change therefore needs application/json or application/octet-stream: a browser
//       sends those cross-site only after a CORS preflight, which the dashboard never allows.
//     - DNS rebinding: a site points its own name at the dashboard's address, so its requests
//       count as same-origin. The Host header then still names that site, so only the
//       dashboard's own address and names are accepted, also to read.
//  - On a home network or hotspot everybody on it can ask. The page is closed there until it is
//    opened with a password of its own; after that every request needs a code that only a page can
//    make that has logged in, in a header (page_session.h). A browser never adds that header by
//    itself, so it stops other websites too, and the names a router gives the dashboard
//    (mx5dash.fritz.box) can work.
//    That network has no encryption the dashboard can count on, and anybody on it can listen in:
//    what is typed there can be read, and the page itself can be changed while it loads. So every
//    password, and a firmware file, are left to the dashboard's own Wi-Fi.
namespace dash {

// The dashboard's own network: 192.168.4.1 with leases in the same 192.168.4.x.
constexpr uint32_t kOwnWifiAddress = 0xC0A80401u;
constexpr uint32_t kOwnWifiMask = 0xFFFFFF00u;

// IPv4 addresses as numbers, 192.168.4.1 = 0xC0A80401; 0 for what is not IPv4.
//
// True when a connection came in over the dashboard's own Wi-Fi: `local` is the dashboard's side
// of it, `peer` the other. Both count: the network code also accepts a packet for 192.168.4.1
// that comes in from the home network.
bool onOwnWifi(uint32_t local, uint32_t peer);

// True when a network that gave the dashboard `address` with `mask` shares addresses with its
// own Wi-Fi: its devices could pass for phones on the own Wi-Fi, so the dashboard must not stay
// on it.
bool overlapsOwnWifi(uint32_t address, uint32_t mask);

// True for application/json and application/octet-stream (parameters such as
// "; charset=utf-8" allowed, case ignored).
bool isApiContentType(const std::string& contentType);

// True when the Host header (with or without port) names the dashboard on its own Wi-Fi:
// 192.168.4.1, `hostname` or `hostname.local`. An empty header (HTTP/1.0) is accepted too: a
// browser always sends one.
bool isOwnHost(const std::string& hostHeader, const std::string& hostname);

// The Content-Security-Policy of the page: only its own scripts and styles, no text that turns into
// code or style, connections only to the dashboard, and no other site may show it inside its own.
// `hostHeader` is the name it was opened with: "connect-src 'self'" does not cover the WebSocket in
// older versions of Safari, so its address is in there too. As pagePolicy() in tools/mock_server.mjs.
std::string pagePolicy(const std::string& hostHeader);

// Compares two secrets in a time that does not tell how much of them is the same. False when
// `expected` is empty.
bool sameSecret(const std::string& given, const std::string& expected);

// A request for the API.
struct ApiRequest {
    bool ownWifi = false;      // onOwnWifi()
    bool change = false;       // anything but a GET
    std::string route;         // the path as the server knows it, without a query: "/api/wifi"
    std::string host;          // headers; "" when left out
    std::string contentType;
    CodeState code = CodeState::None;  // on another network (Sessions::check)
    bool storage = true;       // the dashboard can save (storage::ready)
};

enum class Verdict : uint8_t {
    Allow,
    WrongHost,     // own Wi-Fi, but under another name than the dashboard's
    WrongType,     // a change with a content type another website can send
    Closed,        // other network: the page is not open there
    NeedsLogin,    // other network: the request has no code
    NeedsSession,  // other network: its code is not of a session that is open, or not right
    Repeated,      // other network: it was here already; not carried out again
    OwnWifiOnly,   // other network: what only the own Wi-Fi may do (onlyOnOwnWifi)
    NoStorage,     // a change that needs the storage, which cannot be opened (worksWithoutStorage)
};

// The routes that answer on another network without a code: logging in, and starting a session.
constexpr const char* kLoginRoute = "/api/login";
constexpr const char* kChallengeRoute = "/api/login/challenge";
constexpr const char* kSessionRoute = "/api/session";
constexpr const char* kFirmwareRoute = "/api/update";      // POST: a firmware file
constexpr const char* kLogOutRoute = "/api/wifi/logout";   // POST: every device logs in again
constexpr const char* kEraseRoute = "/api/storage/erase";  // POST: formats a storage that does not open

// True for a change (not a GET) that another network may not make, also after logging in: what a page
// that somebody changed while it loaded, or a phone that was left unlocked, must not do. A firmware
// file; logging every device out; erasing the storage.
bool onlyOnOwnWifi(const std::string& route);

// True for a change (not a GET) that saves nothing, so it also works while the storage cannot be
// opened. Going back to the previous firmware is not in it: version 0.9.1 and older format such a
// storage without asking.
bool worksWithoutStorage(const std::string& route);

Verdict checkRequest(const ApiRequest& req, const WifiConfig& wifi);

// True when a change of the Wi-Fi settings (applyWifiChange) may only come from the dashboard's
// own Wi-Fi: who may open the page; the dashboard's own Wi-Fi and its name, because that Wi-Fi is
// the way back in; and a network with its password, so no Wi-Fi password crosses another
// network. From there a device can still choose the network to join, turn it off or forget one.
bool wifiChangeNeedsOwnWifi(const char* json, size_t len);

// Slows down guessing the page's password: after five wrong ones in a row every try is refused
// for a minute, also a right one. Only for other networks, so nobody can lock out the
// dashboard's own Wi-Fi. And only for logging in: a wrong code, or a wrong proof for a session, does not
// count, so nobody can keep a device out that has logged in before. Those do not help to guess the
// password either: PageAccess::devices is in them, and only a right password gives that.
class LoginLimit {
public:
    static constexpr uint32_t kTries = 5;
    static constexpr uint32_t kPauseMs = 60000;

    // How long until the next try is looked at, 0: now.
    uint32_t waitMs(uint32_t nowMs);
    void wrong(uint32_t nowMs);
    void right() { wrong_ = 0; }

private:
    uint32_t wrong_ = 0;
    uint32_t lastMs_ = 0;  // of the last wrong one
};

// How long the server waits in all for what somebody sends. It handles one request at a time and by itself only limits the
// wait for the next byte, so what comes one byte a second would keep everybody else waiting for as long as it likes.
// Only the waiting counts: not what the dashboard does with it meanwhile (writing to the flash), nor the time between
// two requests of the same connection.
class ReadPace {
public:
    // At most `mostMs` of waiting for each `enough` bytes.
    constexpr ReadPace(uint32_t mostMs, uint32_t enough) : mostMs_(mostMs), enough_(enough) {}

    // Another request, or another connection.
    void begin() { waitedMs_ = bytes_ = 0; }
    // False: it takes too long.
    bool goesOn() const { return waitedMs_ < mostMs_; }
    // After each read: how long it waited, and how much came.
    void read(uint32_t waitedMs, uint32_t bytes);

private:
    uint32_t mostMs_, enough_;
    uint32_t waitedMs_ = 0, bytes_ = 0;
};

// A request's head, a message over the WebSocket, and what is left of a request that was refused. A head is never as long
// as 8 KB (the server's max_req_hdr_len).
constexpr ReadPace kHeadPace{5000, 8192};
// The content of a request: a phone at the edge of the Wi-Fi may stand still for a while.
constexpr ReadPace kContentPace{30000, 4096};

}  // namespace dash
