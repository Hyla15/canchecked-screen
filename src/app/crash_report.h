#pragma once

#include <string>

// The report of the last crash (dash::crashReportText), for the Update tab and the console. After
// a crash the chip leaves a copy of part of its memory in the coredump partition; a password can
// be in it. The first start after it takes the few facts for the report out of it and erases it.
// Nothing gives that copy itself: not the page, not the API, not the console.
namespace app {

// setup(), after beginSafeMode(): makes the report when there was a crash. In safe mode it is kept
// in memory only, as no file is written then; the crash before it has left the same one.
void beginCrashReport();

struct CrashReport {
    std::string version;  // the firmware that crashed, "unknown" when it is not known
    std::string text;     // "" when there is no report
};
CrashReport crashReport();

void clearCrashReport();

}  // namespace app
