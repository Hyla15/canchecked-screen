#pragma once

// For the native tests that give everything that reads a file or a message broken input: a crash, a hang
// or a wrong answer is a failure. The input is made up, but the same at every run:
//
//   FUZZ_ROUNDS=100   a hundred times as many rounds (1: as many as in the normal test run)
//   FUZZ_SEED=7       other input
//   FUZZ_READER=...   only this reader, and
//   FUZZ_ONLY=1234    only this round, as a failure names them
//   FUZZ_SAVE=<file>  where the input of a failure goes, all of it
//
// tools/fuzz.mjs runs them for longer, side by side, and with the checks of the compiler on.

#include <unity.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#undef near
#undef far
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace testsupport {

// The memory that `new` has given out, in a program that includes heap_watch.h.
struct HeapWatch {
    static inline std::atomic<size_t> now{0}, most{0};  // bytes
    static void begin() { most = now.load(); }
    static size_t taken(size_t before) { return most > before ? most - before : 0; }
};

// Random numbers that are the same everywhere (those of <random> differ between compilers).
class Random {
public:
    explicit Random(uint64_t seed) : state_(seed) {}
    uint64_t next() {  // splitmix64
        uint64_t z = (state_ += 0x9E3779B97F4A7C15ull);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return z ^ (z >> 31);
    }
    // 0 to `count` - 1; 0 for none.
    size_t below(size_t count) { return count == 0 ? 0 : size_t(next() % count); }
    int between(int from, int to) { return from + int(below(size_t(to - from) + 1)); }
    bool oneIn(size_t n) { return below(n) == 0; }
    template <class T>
    const T& of(const std::vector<T>& list) { return list[below(list.size())]; }

private:
    uint64_t state_;
};

namespace fuzzing {

inline uint64_t setting(const char* name, uint64_t otherwise) {
    const char* text = std::getenv(name);
    return text != nullptr && *text != '\0' ? std::strtoull(text, nullptr, 10) : otherwise;
}

// What is being read now, for whoever finds it broken.
struct Now {
    const char* reader = "";
    uint64_t round = 0;
    const char* data = nullptr;
    size_t size = 0;
};
inline Now now;
inline std::atomic<uint32_t> steps{0};  // goes on with every input: the watchdog looks at it
inline std::atomic<bool> busy{false};

inline void report(const char* what) {
    std::printf("\n%s: %s in round %llu (FUZZ_SEED=%llu FUZZ_ONLY=%llu), input of %zu bytes:\n", now.reader, what,
                 (unsigned long long)now.round, (unsigned long long)setting("FUZZ_SEED", 1), (unsigned long long)now.round, now.size);
    const size_t shown = std::min<size_t>(now.size, 4000);
    for (size_t i = 0; i < shown; ++i) {
        const unsigned char c = (unsigned char)now.data[i];
        if (c >= 0x20 && c < 0x7F && c != '\\') std::putchar(c);
        else std::printf("\\x%02x", c);
    }
    std::printf("%s\n", shown < now.size ? "..." : "");
    if (const char* path = std::getenv("FUZZ_SAVE")) {  // the whole of it
        if (FILE* f = std::fopen(path, "wb")) {
            std::fwrite(now.data, 1, now.size, f);
            std::fclose(f);
        }
    }
    std::fflush(stdout);
}

inline void onSignal(int sig) {
    report(sig == SIGABRT ? "stopped itself" : (sig == SIGILL ? "undefined behaviour" : "crash"));
    std::_Exit(3);
}

// One for the whole program: says so when a reader does not come back.
inline void startWatchdog() {
    static bool started = false;
    if (started) return;
    started = true;
    for (const int sig : {SIGSEGV, SIGILL, SIGABRT, SIGFPE}) std::signal(sig, onSignal);
    std::thread([] {
        constexpr int kMostSeconds = 20;
        uint32_t last = 0;
        int same = 0;
        for (;;) {
            std::this_thread::sleep_for(std::chrono::seconds(1));
            const uint32_t s = steps.load();
            same = busy.load() && s == last ? same + 1 : 0;
            last = s;
            if (same < kMostSeconds) continue;
            report("does not come back");
            std::_Exit(4);
        }
    }).detach();
}

}  // namespace fuzzing

// A copy of some bytes with nothing behind it: reading one too many is a crash.
class AtTheEdge {
public:
    explicit AtTheEdge(size_t most) {
#ifdef _WIN32
        SYSTEM_INFO info;
        GetSystemInfo(&info);
        const size_t page = info.dwPageSize;
        room_ = (most + page) / page * page;
        base_ = static_cast<char*>(VirtualAlloc(nullptr, room_ + page, MEM_RESERVE, PAGE_NOACCESS));
        if (base_ == nullptr || VirtualAlloc(base_, room_, MEM_COMMIT, PAGE_READWRITE) == nullptr) std::abort();
#else
        const size_t page = size_t(sysconf(_SC_PAGESIZE));
        room_ = (most + page) / page * page;
        void* const at = mmap(nullptr, room_ + page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (at == MAP_FAILED || mprotect(static_cast<char*>(at) + room_, page, PROT_NONE) != 0) std::abort();
        base_ = static_cast<char*>(at);
#endif
    }
    AtTheEdge(const AtTheEdge&) = delete;
    AtTheEdge& operator=(const AtTheEdge&) = delete;
    // Valid until the next one. They stay for as long as the program runs.
    const char* put(const void* data, size_t size) {
        if (size > room_) std::abort();
        char* const to = base_ + room_ - size;
        if (size > 0) std::memcpy(to, data, size);
        return to;
    }

private:
    char* base_ = nullptr;
    size_t room_ = 0;
};

// The rounds of one reader:
//
//   for (Fuzz f("wifi.json", 4000); f.next();) { const std::string text = ...f.random...; f.input(text); ... }
class Fuzz {
public:
    Fuzz(const char* reader, uint64_t rounds)
        : reader_(reader), rounds_(rounds * std::max<uint64_t>(1, fuzzing::setting("FUZZ_ROUNDS", 1))),
          only_(fuzzing::setting("FUZZ_ONLY", UINT64_MAX)), seed_(fuzzing::setting("FUZZ_SEED", 1)) {
        fuzzing::startWatchdog();
        for (const char* c = reader; *c != '\0'; ++c) seed_ = seed_ * 131 + uint8_t(*c);
        const char* const name = std::getenv("FUZZ_READER");
        if (name != nullptr && *name != '\0' && std::strcmp(name, reader) != 0) rounds_ = 0;
        round_ = only_ == UINT64_MAX || rounds_ == 0 ? UINT64_MAX : only_ - 1;
        fuzzing::busy = true;
    }
    ~Fuzz() {
        took();
        fuzzing::busy = false;
        if (std::getenv("FUZZ_ROUNDS") != nullptr) std::printf("%s: %llu inputs, at most %zu bytes of memory and %.0f ms\n", reader_, (unsigned long long)inputs_, mostMemory_, slowest_);
    }

    bool next() {
        took();
        ++round_;
        if (rounds_ == 0 || (only_ != UINT64_MAX ? round_ != only_ : round_ >= rounds_)) return false;
        random = Random(seed_ + round_ * 0x100000001B3ull);  // of this round alone, so that it can be done again
        fuzzing::now = fuzzing::Now{reader_, round_, nullptr, 0};
        return true;
    }
    uint64_t round() const { return round_; }

    // What the reader gets now, at the edge of what it may read.
    const char* input(const std::string& text) { return input(text.data(), text.size()); }
    const uint8_t* input(const std::vector<uint8_t>& bytes) {
        return reinterpret_cast<const uint8_t*>(input(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
    }
    void check(bool ok, const char* what) {
        if (ok) return;
        fuzzing::report(what);
        TEST_FAIL_MESSAGE(what);
    }
    // What the reader took since input(), at the most, for that input: `each` bytes for one of the input, and `more`.
    void memory(size_t each, size_t more) {
        const size_t taken = HeapWatch::taken(before_);
        mostMemory_ = std::max(mostMemory_, taken);
        if (taken > each * fuzzing::now.size + more) std::printf("%s: %zu bytes of memory for %zu\n", reader_, taken, fuzzing::now.size);
        check(taken <= each * fuzzing::now.size + more, "takes too much memory");
    }

    Random random{0};

private:
    // The time since input(), with what the test itself does.
    void took() {
        if (inputs_ == 0) return;
        slowest_ = std::max(slowest_, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - since_).count());
    }
    const char* input(const char* data, size_t size) {
        took();
        static AtTheEdge edge(kMostInput);
        const char* const at = edge.put(data, size);
        fuzzing::now.data = at;
        fuzzing::now.size = size;
        ++fuzzing::steps;
        ++inputs_;
        before_ = HeapWatch::now;
        HeapWatch::begin();
        since_ = std::chrono::steady_clock::now();
        return at;
    }
    static constexpr size_t kMostInput = 8 * 1024 * 1024;

    const char* reader_;
    uint64_t rounds_, only_, seed_;
    uint64_t round_;
    uint64_t inputs_ = 0;
    size_t before_ = 0, mostMemory_ = 0;
    std::chrono::steady_clock::time_point since_;
    double slowest_ = 0;  // ms
};

// ---- making something broken of something good ------------------------------------------------

// Changes some bytes, or takes out, doubles, moves or cuts off a piece. For any file.
template <class Bytes>
void damage(Random& r, Bytes& b) {
    using Byte = typename Bytes::value_type;
    const auto piece = [&](size_t& from, size_t& size) {
        from = r.below(b.size());
        size = std::min(b.size() - from, r.oneIn(4) ? r.below(b.size()) : 1 + r.below(16));
    };
    for (int n = r.between(1, r.oneIn(4) ? 12 : 3); n > 0; --n) {
        size_t from = 0, size = 0;
        if (b.empty()) {
            b.insert(b.end(), 1 + r.below(8), Byte(r.next()));
            continue;
        }
        piece(from, size);
        switch (r.below(8)) {
            case 0: b[from] = Byte(uint8_t(b[from]) ^ (1u << r.below(8))); break;
            case 1: b[from] = Byte(r.next()); break;
            case 2: b[from] = Byte(r.of(std::vector<int>{0, 0xFF, 0x7F, 0x80, 1})); break;
            case 3: b.resize(from); break;
            case 4: b.erase(b.begin() + ptrdiff_t(from), b.begin() + ptrdiff_t(from + size)); break;
            case 5: {
                const Bytes copy(b.begin() + ptrdiff_t(from), b.begin() + ptrdiff_t(from + size));
                b.insert(b.begin() + ptrdiff_t(r.below(b.size() + 1)), copy.begin(), copy.end());
                break;
            }
            case 6: b.insert(b.begin() + ptrdiff_t(from), 1 + r.below(8), Byte(r.next())); break;
            default:  // a number of two or four bytes that is very large or very small
                for (size_t i = from; i < std::min(b.size(), from + (r.oneIn(2) ? 2 : 4)); ++i) b[i] = Byte(r.oneIn(2) ? 0xFF : 0);
                break;
        }
    }
}

// Bytes that mean nothing.
template <class Bytes>
Bytes noise(Random& r, size_t most) {
    Bytes b(r.below(most + 1), typename Bytes::value_type{});
    for (auto& c : b) c = typename Bytes::value_type(r.next());
    return b;
}

// The places of the values (and of the members of objects) in a JSON text. In one that is not right they are somewhere in it.
struct JsonPlaces {
    struct Piece {
        size_t from, to;
    };
    std::vector<Piece> values;   // every value
    std::vector<Piece> members;  // every "key": value, and every element of a list
    std::vector<Piece> keys;

    explicit JsonPlaces(const std::string& text) : t_(text) { value(); }

private:
    void space() {
        while (at_ < t_.size() && std::strchr(" \t\r\n", t_[at_]) != nullptr) ++at_;
    }
    void string() {
        for (step(); at_ < t_.size() && t_[at_] != '"'; step()) {
            if (t_[at_] == '\\') step();
        }
        step();
    }
    void step() { at_ = std::min(at_ + 1, t_.size()); }
    void value() {
        space();
        const size_t from = at_;
        const char first = at_ < t_.size() ? t_[at_] : '\0';
        if (first == '{' || first == '[') {
            const bool object = first == '{';
            const char end = object ? '}' : ']';
            step();
            for (space(); at_ < t_.size() && t_[at_] != end; space()) {
                const size_t member = at_;
                if (object) {
                    string();
                    keys.push_back({member, at_});
                    space();
                    step();  // the colon
                }
                value();
                members.push_back({member, at_});
                space();
                if (at_ < t_.size() && (t_[at_] == ',' || at_ == member)) ++at_;  // always on, also past what is not right
            }
            step();
        } else if (first == '"') {
            string();
        } else {
            while (at_ < t_.size() && std::strchr(",]} \t\r\n", t_[at_]) == nullptr) ++at_;
        }
        values.push_back({from, at_});
    }
    const std::string& t_;
    size_t at_ = 0;
};

// A value that nobody expects.
inline std::string oddJson(Random& r) {
    static const std::vector<std::string> kOdd = {
        "null", "true", "false", "0", "-1", "1", "0.5", "-0", "2", "7", "8", "16", "31", "32", "33", "63", "64", "65", "100", "127", "128", "255", "256", "257",
        "1000", "2047", "2048", "32767", "32768", "65535", "65536", "-32769", "2147483647", "2147483648", "-2147483648", "4294967295", "4294967296",
        "9223372036854775807", "18446744073709551616", "1e9", "1e10", "1e30", "-1e30", "3.4e38", "-3.4e38", "3.5e38", "1e39", "1e300", "-1e300", "1e308", "1e999", "-1e999", "1e-45", "1e-300",
        "0.1", "0.30000000000000004", "123456789.123456789", "\"\"", "\"a\"", "\"0\"", "\"-1\"", "\"rpm\"", "\"diff1\"", "\"g_lat\"", "\"768:RPM\"", "\"x1:a\"", "\"custom\"",
        "\"99999999999999999999\"", "\"\\u0000\"", "\"a\\u0000b\"", "\"\\ud800\"", "\"\xC3\"", "\"\xF0\x9F\x98\x80\"", "\"\xFF\xFE\"", "\"%s%n\"", "\"#GGGGGG\"", "\"#12345\"", "\"__proto__\"",
        "[]", "{}", "[[]]", "[null]", "[1,2,3]", "[{}]", "{\"a\":1}", "NaN", "Infinity", "-Infinity", "nul", "'a'", "\"", "[", "{", "1.2.3", "--1", "0x10",
    };
    if (r.oneIn(20)) return "\"" + std::string(1 + r.below(3000), r.oneIn(2) ? 'x' : '\\') + "\"";
    if (r.oneIn(40)) {
        const size_t deep = 1 + r.below(200);
        return std::string(deep, '[') + std::string(r.oneIn(4) ? deep - 1 : deep, ']');
    }
    return r.of(kOdd);
}

// Changes a JSON text where it counts: another value, a value from elsewhere, a member that is gone, twice there or
// there very often, another key. Now and then also a few bytes.
inline std::string damageJson(Random& r, const std::string& good) {
    std::string t = good;
    for (int n = r.between(1, r.oneIn(5) ? 8 : 3); n > 0; --n) {
        const JsonPlaces p(t);
        const JsonPlaces::Piece v = r.of(p.values);
        const JsonPlaces::Piece from = r.of(p.values);
        const JsonPlaces::Piece m = p.members.empty() ? v : r.of(p.members);
        const std::string member = t.substr(m.from, m.to - m.from);
        switch (r.below(10)) {
            case 0:
            case 1:
            case 2:
            case 3: {
                const std::string odd = oddJson(r);
                t.replace(v.from, v.to - v.from, odd);
                // Only what is right can be changed again.
                if (odd.find_first_of("NIn'") == 0 || odd == "\"" || odd == "[" || odd == "{" || odd.size() > 20) n = 0;
                break;
            }
            case 4: t.replace(v.from, v.to - v.from, t.substr(from.from, from.to - from.from)); break;
            case 5: {  // gone, with the comma behind it or before it
                size_t start = m.from, end = m.to;
                const auto space = [&](size_t i) { return i < t.size() && std::strchr(" \t\r\n", t[i]) != nullptr; };
                while (space(end)) ++end;
                if (end < t.size() && t[end] == ',') {
                    ++end;
                } else {
                    end = m.to;
                    while (start > 0 && space(start - 1)) --start;
                    start = start > 0 && t[start - 1] == ',' ? start - 1 : m.from;
                }
                t.erase(start, end - start);
                break;
            }
            case 6: t.insert(m.from, member + ","); break;
            case 7: {
                std::string many;
                const size_t most = std::min<size_t>(r.oneIn(10) ? 2000 : 40, 200000 / (member.size() + 1));
                for (size_t i = r.below(most + 1); i > 0; --i) many += member + ",";
                t.insert(m.from, many);
                break;
            }
            case 8:
                if (p.keys.size() > 1) {
                    const JsonPlaces::Piece k = r.of(p.keys), other = r.of(p.keys);
                    t.replace(k.from, k.to - k.from, t.substr(other.from, other.to - other.from));
                }
                break;
            default:
                if (r.oneIn(3)) {
                    damage(r, t);
                    return t;
                }
                break;
        }
        if (t.size() > 300000) break;
    }
    return t;
}

// A JSON text that is right, made as long as it may be with one thing: a member that is there over and over (in an
// object each with a name of its own), something small many times in a list, or one long text.
inline std::string fillJson(Random& r, const std::string& good, size_t most) {
    const JsonPlaces p(good);
    if (good.size() + 100 >= most) return good;
    const size_t room = most - good.size();
    std::string more;
    if (r.oneIn(5)) {
        const JsonPlaces::Piece& text = r.oneIn(3) ? r.of(p.keys) : r.of(p.values);
        more = "\"" + std::string(room, 'x') + "\"";
        return good.substr(0, text.from) + more + good.substr(text.to);
    }
    const JsonPlaces::Piece& m = r.of(p.members);
    const std::string member = good.substr(m.from, m.to - m.from);
    const bool named = std::any_of(p.keys.begin(), p.keys.end(), [&](const JsonPlaces::Piece& k) { return k.from == m.from; });
    const std::string value = named ? member.substr(member.find(':') + 1) : member;
    static const std::vector<std::string> kSmall = {"1", "{}", "[]", "\"\"", "null", "\"rpm\"", "{\"key\":\"rpm\"}", "{\"name\":\"RPM\"}"};
    const std::string each = r.oneIn(2) ? value : r.of(kSmall);
    more.reserve(room);
    for (size_t i = 0; more.size() + each.size() + 20 < room; ++i) {
        if (named) more += "\"k" + std::to_string(i) + "\":";
        more += each;
        more += ',';
    }
    return good.substr(0, m.from) + more + good.substr(m.from);
}

}  // namespace testsupport
