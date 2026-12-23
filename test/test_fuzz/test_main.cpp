// Everything that reads a file or a message gets broken input here (../support/fuzz.h): files that are damaged, cut off
// or made up, and numbers that nobody expects. None of it may crash, hang, or take more memory than there is.
// test/js/fuzz.test.mjs does the same for the web page.

#include <unity.h>

#include "../support/heap_watch.h"

void setUp() {}
void tearDown() {}

// profile_files.cpp
void test_json_text();
void test_profile_json();
void test_a_whole_profile();
void test_value_keys();
void test_can_frames();
void test_small_lists();
void test_a_profile_as_large_as_it_may_be();
// screen_files.cpp
void test_display_json();
void test_display_json_as_large_as_it_may_be();
void test_display_json_on_the_screen();
// binary_files.cpp
void test_animation();
void test_map_file();
void test_log_segments();
void test_log_names();
void test_firmware_file();
void test_byte_reader();
// messages.cpp
void test_wifi_json();
void test_release_json();
void test_request_headers();
void test_request_codes();
void test_serial_lines();
void test_clock_and_texts();

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_json_text);
    RUN_TEST(test_profile_json);
    RUN_TEST(test_a_whole_profile);
    RUN_TEST(test_value_keys);
    RUN_TEST(test_can_frames);
    RUN_TEST(test_small_lists);
    RUN_TEST(test_a_profile_as_large_as_it_may_be);
    RUN_TEST(test_display_json);
    RUN_TEST(test_display_json_as_large_as_it_may_be);
    RUN_TEST(test_display_json_on_the_screen);
    RUN_TEST(test_animation);
    RUN_TEST(test_map_file);
    RUN_TEST(test_log_segments);
    RUN_TEST(test_log_names);
    RUN_TEST(test_firmware_file);
    RUN_TEST(test_byte_reader);
    RUN_TEST(test_wifi_json);
    RUN_TEST(test_release_json);
    RUN_TEST(test_request_headers);
    RUN_TEST(test_request_codes);
    RUN_TEST(test_serial_lines);
    RUN_TEST(test_clock_and_texts);
    return UNITY_END();
}
