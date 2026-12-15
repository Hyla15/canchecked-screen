#include "text_util.h"

#include <cctype>

namespace dash {

bool equalsIgnoreCase(const char* a, const char* b) {
    const auto lower = [](char c) { return std::tolower(static_cast<unsigned char>(c)); };
    for (; *a && *b; ++a, ++b) {
        if (lower(*a) != lower(*b)) return false;
    }
    return *a == *b;
}

int hexDigit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool parseHexColor(const char* text, uint32_t& rgb) {
    if (text == nullptr || text[0] != '#') return false;
    uint32_t value = 0;
    for (int i = 1; i <= 6; ++i) {
        const int digit = hexDigit(text[i]);  // the end of a short text is no digit either
        if (digit < 0) return false;
        value = (value << 4) | uint32_t(digit);
    }
    if (text[7] != '\0') return false;
    rgb = value;
    return true;
}

void cutUtf8(std::string& text, size_t maxBytes) {
    if (text.size() <= maxBytes) return;
    size_t cut = maxBytes;
    while (cut > 0 && (static_cast<unsigned char>(text[cut]) & 0xC0) == 0x80) --cut;
    text.resize(cut);
}

}  // namespace dash
