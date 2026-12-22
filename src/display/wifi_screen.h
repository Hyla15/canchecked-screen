#pragma once

#include <cstdint>
#include <string>

#include "dashcore/wifi_notice.h"
#include "display_driver.h"

// Shows the dashboard's own Wi-Fi in the place of a page, when dash::WifiNotice says so: the
// password it made for itself with a QR code, or the countdown to a new one. What is wrong with the
// dashboard itself (app::Runtime::notice) stands above the code.
class WifiScreen {
public:
    // Starts the countdown to a new password (app::offersNewPassword).
    void offerNewPassword() { notice_.ask(); }

    // Every update of the screen. True while it has the screen: the page is not drawn then.
    bool update(DisplayDriver& display, uint32_t nowMs);

    // The knob was used: true when that took it off the screen.
    bool dismiss() { return notice_.dismiss(); }

private:
    // What is on the screen, so it is only drawn again when that changes.
    struct Drawn {
        dash::WifiNotice::Shows shows = dash::WifiNotice::Shows::Nothing;
        uint32_t number = 0;  // the seconds, or which password
        uint8_t rotation = 0;
        std::string notice;   // with the password: app::Runtime::notice
        bool operator==(const Drawn& o) const {
            return shows == o.shows && number == o.number && rotation == o.rotation && notice == o.notice;
        }
    };

    static bool draw(DisplayDriver& display, const Drawn& what);

    dash::WifiNotice notice_;
    Drawn drawn_;
};
