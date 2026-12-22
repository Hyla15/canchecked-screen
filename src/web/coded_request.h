#pragma once

#include <esp_http_server.h>

#include <cstddef>
#include <string>

#include "dashcore/page_session.h"

// The code that a request from another network than the dashboard's own Wi-Fi carries
// (dashcore/page_session.h): the sessions that are open, and the request that is handled now. On the own
// Wi-Fi there is none, and everything here lets the request pass. Server task only.
namespace web::coded {

// Around every request for the API.
class Request {
public:
    Request();
    ~Request();
    Request(const Request&) = delete;
    Request& operator=(const Request&) = delete;

    // Looks at the header of a request from another network. When its code is right, the content is
    // compared with it as it comes in (contentPiece).
    dash::CodeState check(httpd_req_t* req);
    // What came of the first one, after CodeState::Repeated; nullptr when that is not known any more.
    const dash::LastAnswers::Answer* firstAnswer() const;
};

// True when the content of this request was compared with a code and is something else, or did not
// arrive: nothing may be done with it.
bool contentIsWrong();
// The first of the two.
bool contentWasChanged();

// Every piece of the content as it comes in (web::receivePiece). False when that was the last one and
// the whole is not what the code says.
bool contentPiece(const void* data, size_t len);
// The rest does not come.
void contentBrokeOff();
// It has content that nothing reads (web::route), and so nothing compares.
void contentNotTaken();

// The answer that is sent now, for when the browser asks the same again.
void answered(const char* status, const std::string& json);

// A challenge for logging in or for starting a session.
std::string newChallenge();
bool challengeIsOpen(const std::string& challenge);
void useChallenge(const std::string& challenge);

// Starts a session with a device that proves that it has logged in: its id. "" when `proof` is not right.
// `challenge` must be open.
std::string startSession(const std::string& challenge, const std::string& proof);

}  // namespace web::coded
