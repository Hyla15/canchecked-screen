#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>

namespace dash {

// Byte-at-a-time input, so large files can be read without loading them whole. Implemented
// over a LittleFS file on the device and over memory in tests.
class ByteSource {
public:
    virtual ~ByteSource() = default;
    // Next byte (0..255), or -1 at the end.
    virtual int read() = 0;
};

class MemorySource : public ByteSource {
public:
    MemorySource(const char* data, size_t len) : data_(data), len_(len) {}
    // Keeps a pointer to the string: it must outlive the source.
    explicit MemorySource(const std::string& s) : data_(s.data()), len_(s.size()) {}
    explicit MemorySource(std::string&&) = delete;
    int read() override { return pos_ < len_ ? static_cast<uint8_t>(data_[pos_++]) : -1; }

private:
    const char* data_;
    size_t len_;
    size_t pos_ = 0;
};

// Minimal JSON scanner: walks the top level of a document and captures values as raw text.
// It checks structure (brackets, strings) but not the contents of values; those are parsed
// with ArduinoJson one piece at a time.
class JsonScanner {
public:
    explicit JsonScanner(ByteSource& src, size_t maxValueSize = 64 * 1024)
        : src_(src), maxValueSize_(maxValueSize) {}

    // Next non-whitespace byte without consuming it, or -1.
    int peek();
    int get();
    bool expect(char c);
    // Reads a string (the opening quote must be next). Handles \" and \\; other escapes are
    // kept as they are, which is fine for comparing keys.
    bool readString(std::string& out);
    // Captures one complete value (object, array, string, number or literal) as raw JSON
    // text. Pass nullptr to skip it.
    bool captureValue(std::string* out);

    const std::string& error() const { return error_; }

private:
    int rawPeek();  // the next byte, also a space, without consuming it
    int rawGet();
    bool fail(const char* msg);
    bool append(std::string* out, int c);

    ByteSource& src_;
    size_t maxValueSize_;
    int peeked_ = -2;  // -2 = nothing peeked
    size_t captured_ = 0;
    std::string error_;
};

// Calls `onElement` with the raw JSON text of each element of the array stored under `key`
// in the top-level object. Other keys are skipped. `found` tells whether the key exists.
// Returns false on malformed input or when `onElement` returns false; `err` says why.
bool forEachArrayElement(ByteSource& src, const char* key,
                         const std::function<bool(const std::string&)>& onElement, bool& found,
                         std::string& err);

}  // namespace dash
