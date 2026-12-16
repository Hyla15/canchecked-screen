#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>

// Small text rules that several files of dashcore share: the names of enum values in the
// JSON files and on the console, "#RRGGBB" colours, and cutting text to a length.

namespace dash {

// ASCII letters only.
bool equalsIgnoreCase(const char* a, const char* b);

enum class NameCase : uint8_t { Exact, Ignore };

// The enum value called `name`: `nameOf` gives the name of each, and those from `first` up to
// (not including) `end` are tried. False, with `out` as it was, when none is (or `name` is null).
template <class E>
bool enumFromName(const char* name, const char* (*nameOf)(E), size_t first, size_t end, E& out,
                  NameCase match = NameCase::Exact) {
    if (name == nullptr) return false;
    for (size_t i = first; i < end; ++i) {
        const char* known = nameOf(E(i));
        if (match == NameCase::Ignore ? equalsIgnoreCase(name, known) : std::strcmp(name, known) == 0) {
            out = E(i);
            return true;
        }
    }
    return false;
}

// The value of a hexadecimal digit (either case); -1 for any other character.
int hexDigit(char c);

// "#RRGGBB" as 0xRRGGBB. False, with `rgb` as it was, for anything else (also null).
bool parseHexColor(const char* text, uint32_t& rgb);

// Cuts UTF-8 text to at most `maxBytes`, never in the middle of a character.
void cutUtf8(std::string& text, size_t maxBytes);

// For the screen, whose fonts only have ASCII: curved quotes become straight ones (an iPhone's
// name often has one), any other character outside ASCII a '?'.
std::string asciiText(const std::string& utf8);

}  // namespace dash
