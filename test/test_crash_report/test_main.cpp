// Unit tests for dashcore/crash_report.h: the text of a crash report, and what never gets in it.

#include <unity.h>

#include "dashcore/crash_report.h"

using namespace dash;

void setUp() {}
void tearDown() {}

namespace {

const std::vector<CodeRange> kCode = {{0x42000020, 0x42140cfc}, {0x40374404, 0x40388c00}};

CrashFacts facts() {
    CrashFacts f;
    f.crashedVersion = "0.9.0";
    f.runningVersion = "0.9.0";
    f.kind = CrashKind::Crash;
    f.inARow = 1;
    f.task = "display";
    f.hasCause = true;
    f.cause = 28;
    f.places = {0x42012345, 0x40374500};
    return f;
}

void has(const std::string& text, const char* what) {
    TEST_ASSERT_TRUE_MESSAGE(text.find(what) != std::string::npos, (std::string(what) + " not in:\n" + text).c_str());
}

void hasNot(const std::string& text, const char* what) {
    TEST_ASSERT_TRUE_MESSAGE(text.find(what) == std::string::npos, (std::string(what) + " in:\n" + text).c_str());
}

}  // namespace

void test_a_normal_crash() {
    TEST_ASSERT_EQUAL_STRING(
        "MX5 Dash crash report\n"
        "Firmware that crashed:  0.9.0\n"
        "Firmware that runs now: 0.9.0\n"
        "Restarted by: a crash\n"
        "Crashes in a row: 1\n"
        "Task: display\n"
        "Reason: read from an address that does not exist (LoadProhibited)\n"
        "Places in the program, the last one first:\n"
        "  0x42012345\n"
        "  0x40374500\n",
        crashReportText(facts(), kCode).c_str());
}

void test_a_failed_check_says_where() {
    CrashFacts f = facts();
    f.reason = "assert failed: xQueueSemaphoreTake queue.c:1709 (( pxQueue ))";
    f.cause = 0;  // how the code stops itself; the words say more
    const std::string text = crashReportText(f, kCode);
    has(text, "Reason: assert failed: xQueueSemaphoreTake queue.c:1709 (( pxQueue ))\n");
    hasNot(text, "IllegalInstruction");
}

void test_an_address_outside_the_program_is_left_out() {
    CrashFacts f = facts();
    // In RAM, four letters of a text, and just past the end of the program.
    f.places = {0x42012345, 0x3fcab120, 0x68636574, 0x42140cfc, 0x42000020};
    f.placesBrokeOff = true;
    const std::string text = crashReportText(f, kCode);
    has(text, "first:\n  0x42012345\n  0x42000020\n  (the list broke off here)\n");
    f.places = {0x3fcab120};
    has(crashReportText(f, kCode), "first:\n  none\n");
}

void test_an_unknown_version() {
    CrashFacts f = facts();
    f.crashedVersion = "";
    has(crashReportText(f, kCode), "Firmware that crashed:  unknown\n");
    f.crashedVersion = "0.9.0/../x";
    has(crashReportText(f, kCode), "Firmware that crashed:  unknown\n");
    TEST_ASSERT_EQUAL_STRING("0.9.1-dev", crashVersion("0.9.1-dev").c_str());
    TEST_ASSERT_EQUAL_STRING("unknown", crashVersion("my password").c_str());
}

// The copy of the memory can be damaged, and then anything can stand where a text should be.
void test_what_could_be_something_else_is_left_out() {
    CrashFacts f = facts();
    f.task = "hunter2hunter2";
    f.reason = "hunter2";
    std::string text = crashReportText(f, kCode);
    hasNot(text, "hunter2");
    has(text, "Task: unknown\n");
    has(text, "Reason: the firmware stopped by itself");

    f.reason = "Task watchdog got triggered.\n - display\x01\xff";
    text = crashReportText(f, kCode);
    has(text, "Reason: Task watchdog got triggered. - display \n");
    f.reason = "assert failed: " + std::string(1000, 'x');
    TEST_ASSERT_LESS_THAN_size_t(600, crashReportText(f, kCode).size());
}

void test_a_task_that_hung() {
    CrashFacts f = facts();
    f.kind = CrashKind::TaskWatchdog;
    f.task = "can";
    f.reason = "Task watchdog got triggered. The following tasks/users did not reset the watchdog in time:\n - display (CPU 1)";
    has(crashReportText(f, kCode),
        "Restarted by: the watchdog: a task hung\n"
        "Crashes in a row: 1\n"
        "Task at that moment: can\n"
        "Reason: Task watchdog got triggered. The following tasks/users did not reset the watchdog in time: - display (CPU 1)\n");
}

void test_a_crash_of_which_little_is_known() {
    CrashFacts f;
    f.runningVersion = "0.9.0";
    const std::string text = crashReportText(f, kCode);
    has(text, "Restarted by: not known");
    hasNot(text, "in a row");
    has(text, "Task: unknown\nReason: unknown\n");
    f.hasCause = true;
    f.cause = 70;
    has(crashReportText(f, kCode), "on core 1 (interrupt watchdog)");
    f.cause = 33;
    has(crashReportText(f, kCode), "Reason: exception 33\n");
    f.cause = 0xA5A5A5A5;
    has(crashReportText(f, kCode), "Reason: unknown\n");
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_a_normal_crash);
    RUN_TEST(test_a_failed_check_says_where);
    RUN_TEST(test_an_address_outside_the_program_is_left_out);
    RUN_TEST(test_an_unknown_version);
    RUN_TEST(test_what_could_be_something_else_is_left_out);
    RUN_TEST(test_a_task_that_hung);
    RUN_TEST(test_a_crash_of_which_little_is_known);
    return UNITY_END();
}
