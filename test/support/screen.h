#pragma once

// For the native tests: a dashboard with the given channels in its profile, in that order in the
// value table, and a display.json.

#include <unity.h>

#include <string>
#include <vector>

#include <dashcore/layout.h>
#include <dashcore/screen_config.h>

namespace testsupport {

inline dash::CatalogEntry channelEntry(const char* id) {
    dash::CatalogEntry e;
    dash::Channel ch = dash::Channel::Rpm;
    TEST_ASSERT_TRUE_MESSAGE(dash::channelFromId(id, ch), id);
    e.source = dash::ValueSource::ofChannel(ch);
    e.available = true;
    describeChannel(e, ch);
    return e;
}

struct Screen {
    dash::ScreenConfig cfg;
    dash::ValueCatalog catalog;
    std::vector<std::string> warnings;

    Screen(const std::string& json, const std::vector<const char*>& channels) {
        std::string err;
        TEST_ASSERT_TRUE_MESSAGE(parseScreenConfig(json.data(), json.size(), cfg, warnings, err), err.c_str());
        for (const char* id : channels) catalog.mutableEntries().push_back(channelEntry(id));
    }
    dash::ValueDisplay display(const char* key) const {
        dash::AssignedValue a;
        a.slot = catalog.findKey(key);
        for (size_t i = 0; i < cfg.values.size(); ++i) {
            if (cfg.values[i].key == key) a.screenValue = int(i);
        }
        return displayFor(a, cfg, catalog);
    }
};

}  // namespace testsupport
