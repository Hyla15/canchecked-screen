#pragma once

// For the native tests: a file of the repository (assets, profiles, test fixtures) as text or
// bytes, whatever the working directory of the test run is. Fails the test when it is missing.

#include <unity.h>

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace testsupport {

inline std::string readRepoFile(const std::string& rel) {
    // This header is two folders below the repository root, as every test is.
    std::string here = __FILE__;
    const size_t slash = here.find_last_of("/\\");
    here = slash == std::string::npos ? std::string(".") : here.substr(0, slash);
    const std::string candidates[] = {rel, "../" + rel, "../../" + rel, here + "/../../" + rel};
    for (const std::string& path : candidates) {
        FILE* f = std::fopen(path.c_str(), "rb");
        if (f == nullptr) continue;
        std::string out;
        char buf[4096];
        size_t n;
        while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) out.append(buf, n);
        std::fclose(f);
        return out;
    }
    const std::string msg = "cannot open " + rel;
    TEST_FAIL_MESSAGE(msg.c_str());
    return "";
}

inline std::vector<uint8_t> readRepoBytes(const std::string& rel) {
    const std::string text = readRepoFile(rel);
    return std::vector<uint8_t>(text.begin(), text.end());
}

}  // namespace testsupport
