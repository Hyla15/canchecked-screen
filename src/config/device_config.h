#pragma once

#include <Arduino.h>

#include <string>

#include "dashcore/hot_dimmer.h"
#include "dashcore/motion.h"

// Device-level settings (hardware, CAN mode). Stored as /config/device.json on LittleFS.
// What the screen shows is in /config/display.json (dash::ScreenConfig).
// Missing fields fall back to the defaults below, so older files keep working; the
// `schema` field allows explicit migrations when the format changes.
//
// Defaults are for the Waveshare ESP32-S3-Touch-AMOLED-1.43 with an SN65HVD230
// transceiver on GPIO17 (CTX) / GPIO18 (CRX). See docs/hardware.md.

// Auto reads the controller ID at start-up (register 0xDA: 0x86 = SH8601, otherwise CO5300),
// as the vendor demo does; the board ships with either controller.
enum class PanelType : uint8_t { Auto, CO5300, SH8601 };

const char* panelTypeName(PanelType t);
bool panelTypeFromName(const char* name, PanelType& out);

// The bitrate belongs to the ECU, so it lives in the profile (profile.json "can"), not here.
struct CanConfig {
    int8_t txPin = 17;
    int8_t rxPin = 18;
    bool listenOnly = false;  // false = normal mode (ACKs frames, never transmits)
};

struct DisplayConfig {
    PanelType panel = PanelType::Auto;
    int8_t pinCs = 9;
    int8_t pinSclk = 10;
    int8_t pinIo0 = 11;
    int8_t pinIo1 = 12;
    int8_t pinIo2 = 13;
    int8_t pinIo3 = 14;
    int8_t pinRst = 21;
    // AMOLED_EN (GPIO42 on the Waveshare board). -1 = leave it alone: the vendor demo never
    // drives it and the panel works that way.
    int8_t pinEnable = -1;
    uint16_t width = 466;
    uint16_t height = 466;
    // Controller RAM offset of the visible area; -1 = the controller's default
    // (CO5300: 6,0; SH8601: 0,0).
    int16_t offsetX = -1;
    int16_t offsetY = -1;
    // Quarter turns clockwise (0..3). 1 = upright when the image is otherwise a quarter
    // turn anticlockwise, as on the Waveshare board (its demo rotates by software too).
    uint8_t rotation = 1;
    bool round = true;
    uint32_t spiFreq = 40000000;
    uint8_t brightness = 200;  // 0..255, panel command (no PWM backlight on AMOLED)
    // The touch screen's gestures: pages, brightness and a double tap as a knob click
    // (tasks/touch_task.cpp, dashcore/touch_gestures.h).
    bool touch = true;
    dash::HotConfig hot;  // dims the screen when the dashboard itself gets too hot
};

// The time zone of the clock, as the phone last sent it (see clock/wallclock.h). The time
// itself is kept by the RTC chip, in UTC.
struct ClockConfig {
    std::string tz;    // POSIX TZ, e.g. "CET-1CEST,M3.5.0,M10.5.0/3"; "" = UTC
    std::string zone;  // its name on the phone, e.g. "Europe/Amsterdam", for the web page
};

// How the dashboard sits in the car, for the G-forces (tasks/motion_task.cpp, dashcore/motion.h).
struct MotionConfig {
    dash::MotionFilter filter = dash::MotionFilter::Calm;
    int16_t turn = 0;       // degrees the screen is turned away from looking straight back: to the right is positive
    bool levelled = false;  // `rest` was measured
    dash::Vec3 rest;        // what the sensor measures while the car stands still on a flat place, in g
};

struct DeviceConfig {
    static constexpr uint16_t kSchema = 2;
    uint16_t schema = kSchema;
    CanConfig can;
    DisplayConfig display;
    ClockConfig clock;
    MotionConfig motion;
};

namespace config {

// Loads /config/device.json into `cfg`; missing file or fields keep the defaults. Without a storage
// (storage::ready) the defaults, only listening on the CAN bus.
bool load(DeviceConfig& cfg);

// Saves `cfg` atomically (write to a temp file, then rename). False without a storage.
bool save(const DeviceConfig& cfg);

// Prints the configuration in a readable form.
void print(const DeviceConfig& cfg, Print& out);

}  // namespace config
