#include "json_scan.h"

namespace dash {
namespace {

bool isSpace(int c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

constexpr int kMaxDepth = 32;

}  // namespace

int JsonScanner::rawPeek() {
    if (peeked_ == -2) peeked_ = src_.read();
    return peeked_;
}

int JsonScanner::peek() {
    while (isSpace(rawPeek())) peeked_ = -2;
    return rawPeek();
}

int JsonScanner::get() {
    int c = peek();
    peeked_ = -2;
    return c;
}

bool JsonScanner::fail(const char* msg) {
    if (error_.empty()) error_ = msg;
    return false;
}

bool JsonScanner::expect(char c) {
    if (get() != static_cast<uint8_t>(c)) {
        error_ = std::string("expected '") + c + "'";
        return false;
    }
    return true;
}

bool JsonScanner::append(std::string* out, int c) {
    if (++captured_ > maxValueSize_) return fail("value too large");
    if (out) out->push_back(static_cast<char>(c));
    return true;
}

bool JsonScanner::readString(std::string& out) {
    out.clear();
    if (peek() != '"') return fail("expected a string");
    get();
    for (;;) {
        int c = rawPeek();
        peeked_ = -2;
        if (c < 0) return fail("unterminated string");
        if (c == '"') return true;
        if (c == '\\') {
            int n = rawPeek();
            peeked_ = -2;
            if (n < 0) return fail("unterminated string");
            if (n != '"' && n != '\\') out.push_back('\\');
            out.push_back(static_cast<char>(n));
            continue;
        }
        out.push_back(static_cast<char>(c));
    }
}

bool JsonScanner::captureValue(std::string* out) {
    if (out) out->clear();
    captured_ = 0;
    int c = peek();
    if (c < 0) return fail("unexpected end of input");

    if (c == '{' || c == '[') {
        char stack[kMaxDepth];
        int depth = 0;
        bool inString = false;
        for (;;) {
            int ch = rawPeek();
            peeked_ = -2;
            if (ch < 0) return fail("unexpected end of input");
            if (!append(out, ch)) return false;
            if (inString) {
                if (ch == '\\') {
                    int n = rawPeek();
                    peeked_ = -2;
                    if (n < 0) return fail("unterminated string");
                    if (!append(out, n)) return false;
                } else if (ch == '"') {
                    inString = false;
                }
                continue;
            }
            if (ch == '"') {
                inString = true;
            } else if (ch == '{' || ch == '[') {
                if (depth >= kMaxDepth) return fail("nested too deeply");
                stack[depth++] = static_cast<char>(ch == '{' ? '}' : ']');
            } else if (ch == '}' || ch == ']') {
                if (depth == 0 || stack[depth - 1] != ch) return fail("mismatched bracket");
                if (--depth == 0) return true;
            }
        }
    }

    if (c == '"') {
        get();
        if (!append(out, '"')) return false;
        for (;;) {
            int ch = rawPeek();
            peeked_ = -2;
            if (ch < 0) return fail("unterminated string");
            if (!append(out, ch)) return false;
            if (ch == '"') return true;
            if (ch == '\\') {
                int n = rawPeek();
                peeked_ = -2;
                if (n < 0) return fail("unterminated string");
                if (!append(out, n)) return false;
            }
        }
    }

    // Number or literal: up to the next delimiter.
    bool any = false;
    for (;;) {
        int ch = rawPeek();
        if (ch < 0 || isSpace(ch) || ch == ',' || ch == '}' || ch == ']') break;
        peeked_ = -2;
        if (!append(out, ch)) return false;
        any = true;
    }
    return any ? true : fail("expected a value");
}

bool forEachArrayElement(ByteSource& src, const char* key,
                         const std::function<bool(const std::string&)>& onElement, bool& found,
                         std::string& err) {
    found = false;
    JsonScanner sc(src);
    auto bad = [&](const char* what) {
        err = sc.error().empty() ? what : sc.error();
        return false;
    };

    if (!sc.expect('{')) return bad("expected an object");
    if (sc.peek() == '}') {
        sc.get();
        return true;
    }
    std::string name;
    std::string element;
    for (;;) {
        if (!sc.readString(name)) return bad("expected a key");
        if (!sc.expect(':')) return bad("expected ':'");
        if (name == key) {
            found = true;
            if (!sc.expect('[')) return bad("expected an array");
            if (sc.peek() == ']') {
                sc.get();
            } else {
                for (;;) {
                    if (!sc.captureValue(&element)) return bad("bad array element");
                    if (!onElement(element)) {
                        if (err.empty()) err = "element rejected";
                        return false;
                    }
                    int c = sc.get();
                    if (c == ']') break;
                    if (c != ',') return bad("expected ',' or ']'");
                }
            }
        } else if (!sc.captureValue(nullptr)) {
            return bad("bad value");
        }
        int c = sc.get();
        if (c == '}') return true;
        if (c != ',') return bad("expected ',' or '}'");
    }
}

}  // namespace dash
