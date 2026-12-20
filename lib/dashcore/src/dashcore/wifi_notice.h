#pragma once

#include <cstdint>
#include <string>

#include "viewport.h"

// What the screen shows about the dashboard's own Wi-Fi, in the place of a page:
//  - the password the dashboard made for itself, with a QR code, until a phone has used it;
//  - "New Wi-Fi password?" with a countdown, after five short starts (short_starts.h).
// The pages go first while the engine runs.

namespace dash {

class WifiNotice {
public:
    enum class Shows : uint8_t { Nothing, Countdown, Password };

    static constexpr uint32_t kCountdownMs = 30000;
    // Then the page comes back: a still picture burns into an AMOLED screen. It shows again after
    // the next start, as long as no phone has used the password.
    static constexpr uint32_t kPasswordMs = 10 * 60 * 1000;

    // Starts the countdown, at the next update().
    void ask() { countdown_ = Countdown::Asked; }

    // Every time the screen is drawn. `password` counts the passwords to show: 0 for none,
    // another number for another one.
    Shows update(uint32_t nowMs, bool engineRuns, uint32_t password);

    // Takes it off the screen until there is something new: the knob was used. False when there
    // was nothing.
    bool dismiss();

    // True once, when the countdown got to its end: the dashboard needs a new password.
    bool takeNewPassword();

    // Seconds to go in the countdown, 30 at first and never 0.
    uint32_t secondsLeft(uint32_t nowMs) const;

private:
    enum class Countdown : uint8_t { Off, Asked, Runs };

    Countdown countdown_ = Countdown::Off;
    uint32_t countdownMs_ = 0;  // when it started
    bool newPassword_ = false;
    uint32_t password_ = 0;
    uint32_t passwordMs_ = 0;  // since when it is on the screen
    bool passwordSeen_ = false;
    Shows shows_ = Shows::Nothing;
};

// What a phone's camera reads from the QR code to join the network. The characters that mean
// something in it are escaped.
std::string wifiQrText(const std::string& ssid, const std::string& password);

// Where it all goes, on any screen. The QR code is a square.
struct WifiNoticePlaces {
    Rect title, qr, name, label, password;  // Shows::Password
    Rect question, seconds, how, cancel;    // Shows::Countdown; the question has two lines
};

WifiNoticePlaces wifiNoticePlaces(const Viewport& vp);

}  // namespace dash
