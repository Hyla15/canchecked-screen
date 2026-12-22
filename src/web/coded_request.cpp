#include "coded_request.h"

#include <Arduino.h>

#include <memory>

#include "app/app_state.h"
#include "dashcore/request_guard.h"
#include "http.h"
#include "net/page_password.h"
#include "net/wifi_manager.h"

namespace web::coded {
namespace {

dash::Sessions sessions;
dash::LastAnswers answers;
dash::Challenges challenges;
bool begun = false;        // `challenges` has its key
uint32_t accessSeen = 0;   // net::accessGeneration() that `sessions` are of

// The request that is handled now.
struct Current {
    dash::RequestCode code;
    bool active = false;  // its code is right: the rest counts
    bool change = false;
    size_t left = 0;      // of its content
    std::unique_ptr<net::Sha256> hash;
    bool wrong = false;
    bool changed = false;  // wrong, as it is something else than what was sent
};
Current now;

// Whoever may use the page has changed: the sessions of before count no more.
void forgetOldAccess() {
    const uint32_t access = net::accessGeneration();
    if (access == accessSeen) return;
    accessSeen = access;
    sessions.clear();
    answers.clear();
}

void compareContent() {
    now.wrong = now.changed = !dash::sameSecret(now.code.content, now.hash->finish());
    now.hash.reset();
    if (now.wrong) app::logf("[web] refused: the content of a request is not what its code says");
}

void begin() {
    if (begun) return;
    challenges.begin(net::hmacSha256, net::randomHex(32));
    begun = true;
}

}  // namespace

Request::Request() { now = Current{}; }

Request::~Request() {
    // Nothing was done with it, so the page may send it again; not the same request, but a new one.
    if (now.active && now.wrong) answers.keep(now.code, dash::LastAnswers::Answer{});
    now = Current{};
}

dash::CodeState Request::check(httpd_req_t* req) {
    forgetOldAccess();
    const dash::RequestLine line = {http_method_str(static_cast<http_method>(req->method)), req->uri,
                                    header(req, "Content-Type")};
    const dash::CodeState state = sessions.check(net::hmacSha256, header(req, dash::kCodeHeader), line, now.code);
    if (state != dash::CodeState::Right) return state;
    now.active = true;
    now.change = req->method != HTTP_GET;
    now.left = req->content_len;
    now.hash.reset(new net::Sha256());
    if (now.left == 0) compareContent();
    return state;
}

const dash::LastAnswers::Answer* Request::firstAnswer() const { return answers.find(now.code); }

bool contentIsWrong() { return now.active && now.wrong; }

bool contentWasChanged() { return now.active && now.changed; }

bool contentPiece(const void* data, size_t len) {
    if (!now.active || now.left == 0) return !contentIsWrong();
    now.hash->add(data, len);
    now.left -= len < now.left ? len : now.left;
    if (now.left == 0) compareContent();
    return !now.wrong;
}

void contentBrokeOff() {
    if (now.active) now.wrong = true;
}

void contentNotTaken() {
    if (now.active && now.left > 0) now.wrong = now.changed = true;
}

void answered(const char* status, const std::string& json) {
    if (now.active && now.change && !now.wrong) answers.keep(now.code, {true, status, json});
}

std::string newChallenge() {
    begin();
    return challenges.make(net::randomHex(12), millis());
}

bool challengeIsOpen(const std::string& challenge) {
    begin();
    return challenges.open(challenge, millis());
}

void useChallenge(const std::string& challenge) { challenges.use(challenge); }

std::string startSession(const std::string& challenge, const std::string& proof) {
    // In this order: when the access changes meanwhile (on the console), the next request forgets this one.
    forgetOldAccess();
    const std::string secret = dash::deviceSecret(net::hmacSha256, net::config().page);
    if (!dash::sameSecret(proof, dash::sessionProof(net::hmacSha256, secret, challenge))) return "";
    challenges.use(challenge);
    const std::string id = net::randomHex(dash::kSessionIdBytes);
    sessions.open(id, dash::sessionKey(net::hmacSha256, secret, challenge, id));
    return id;
}

}  // namespace web::coded
