#include "request_guard.h"

#include <cstddef>

namespace dash {
namespace {

char lower(char c) { return (c >= 'A' && c <= 'Z') ? char(c - 'A' + 'a') : c; }

std::string trimLower(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t')) --b;
    std::string out;
    out.reserve(b - a);
    for (size_t i = a; i < b; ++i) out.push_back(lower(s[i]));
    return out;
}

bool isIpv4(const std::string& s) {
    int parts = 0;
    size_t i = 0;
    while (i <= s.size()) {
        size_t digits = 0;
        unsigned value = 0;
        while (i < s.size() && s[i] >= '0' && s[i] <= '9') {
            value = value * 10 + unsigned(s[i] - '0');
            if (++digits > 3) return false;
            ++i;
        }
        if (digits == 0 || value > 255) return false;
        ++parts;
        if (i == s.size()) break;
        if (s[i] != '.') return false;
        ++i;
    }
    return parts == 4;
}

}  // namespace

bool isApiContentType(const std::string& contentType) {
    const size_t semi = contentType.find(';');
    const std::string type = trimLower(contentType.substr(0, semi));
    return type == "application/json" || type == "application/octet-stream";
}

bool isOwnHost(const std::string& hostHeader, const std::string& hostname) {
    std::string host = trimLower(hostHeader);
    if (host.empty()) return true;
    if (host[0] == '[') return host.find(']') != std::string::npos;  // IPv6 address
    const size_t colon = host.rfind(':');
    if (colon != std::string::npos) host.resize(colon);
    if (!host.empty() && host.back() == '.') host.pop_back();  // "mx5dash.local."
    if (host.empty()) return false;
    if (isIpv4(host)) return true;
    const std::string name = trimLower(hostname);
    if (name.empty()) return false;
    return host == name || (host.size() > name.size() + 1 && host.compare(0, name.size(), name) == 0 &&
                            host[name.size()] == '.');
}

}  // namespace dash
