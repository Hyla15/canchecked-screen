#pragma once

#include <string>

// Which requests that change something the web API accepts (POST, PUT, DELETE). The page is
// open to every device on the dashboard Wi-Fi (its password is the lock), but it must not
// be usable from another website that the phone has open:
//
//  - Cross-site request forgery: a site can make the browser send a form or a "simple" fetch
//    to http://192.168.4.1/ without asking. Such a request can only carry the content type
//    of a form (application/x-www-form-urlencoded, multipart/form-data, text/plain) or none.
//    The API therefore requires application/json or application/octet-stream: a browser
//    sends those cross-site only after a CORS preflight, which the dashboard never allows.
//  - DNS rebinding: a site points its own name at the dashboard's address, so its requests
//    count as same-origin. The Host header then still names that site, so only the
//    dashboard's own names and plain IP addresses are accepted.
namespace dash {

// True for application/json and application/octet-stream (parameters such as
// "; charset=utf-8" allowed, case ignored).
bool isApiContentType(const std::string& contentType);

// True when the Host header (with or without port) names the dashboard: an IP address,
// `hostname`, `hostname.local`, or `hostname.<anything>` (the name a home router's DNS
// gives it, such as mx5dash.fritz.box). An empty header (HTTP/1.0) is accepted too.
bool isOwnHost(const std::string& hostHeader, const std::string& hostname);

}  // namespace dash
