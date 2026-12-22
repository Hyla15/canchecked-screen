#include "wifi_screen.h"

#include <algorithm>
#include <string>
#include <vector>

#include "app/app_state.h"
#include "app/runtime.h"
#include "dashcore/alerts.h"
#include "dashcore/engine_run.h"
#include "net/wifi_manager.h"

namespace {

using Shows = dash::WifiNotice::Shows;

constexpr uint16_t kWhite = 0xFFFF;
constexpr uint16_t kGrey = 0xBDF7;
constexpr uint16_t kRed = 0xFACB;  // light enough to read on black
// Longer than the alarm that all data is gone, which comes on when the slowest value is late.
constexpr uint32_t kUnsureMs = dash::kSignalLostShowMs + 5000;

// Also for a while after the RPM stopped coming in: the pages have an alarm for that.
bool engineRuns(uint32_t nowMs) {
    const auto rt = app::runtime();
    const int slot = rt ? rt->profile.catalog.findChannel(dash::Channel::Rpm) : -1;
    if (slot < 0) return false;
    return dash::mayStillTurn(app::values.read(size_t(slot), nowMs, app::kStaleAfterMs), app::framesComeIn(nowMs),
                              kUnsureMs);
}

// `text` in the middle of `place`, smaller when it does not fit.
void drawText(lgfx::LGFX_Sprite& s, const Rect& place, const lgfx::IFont& font, uint16_t color, const std::string& text) {
    s.setFont(&font);
    s.setTextSize(1.0f);
    const float w = std::max<float>(1, s.textWidth(text.c_str()));
    s.setTextSize(std::min({1.0f, float(place.w) / w, float(place.h) / float(s.fontHeight())}));
    s.setTextColor(color);
    s.setTextDatum(lgfx::textdatum_t::middle_center);
    s.drawString(text.c_str(), place.x + place.w / 2, place.y + place.h / 2);
}

}  // namespace

bool WifiScreen::update(DisplayDriver& display, uint32_t nowMs) {
    Drawn now;
    now.shows = notice_.update(nowMs, engineRuns(nowMs), net::passwordToShow());
    if (notice_.takeNewPassword()) net::requestNewPassword();
    if (now.shows == Shows::Countdown) now.number = notice_.secondsLeft(nowMs);
    if (now.shows == Shows::Password) {
        now.number = net::passwordToShow();
        if (const auto rt = app::runtime()) now.notice = rt->notice;
    }
    now.rotation = display.rotation();
    if (now.shows != Shows::Nothing && !(now == drawn_) && !draw(display, now)) {
        app::logf("[display] no memory to show the Wi-Fi password");
        notice_.dismiss();  // nor a new password that nobody saw coming
        now.shows = Shows::Nothing;
    }
    drawn_ = now;
    return now.shows != Shows::Nothing;
}

bool WifiScreen::draw(DisplayDriver& display, const Drawn& what) {
    const Viewport& vp = display.viewport();
    const dash::WifiNoticePlaces at = dash::wifiNoticePlaces(vp);
    lgfx::LGFX_Sprite s;
    if (!display.createSprite(s, vp.width(), vp.height(), true)) return false;
    s.fillScreen(0);
    if (what.shows == Shows::Countdown) {
        const std::vector<Rect> lines = dash::splitRows(at.question, 2, 0);
        drawText(s, lines[0], fonts::DejaVu40, kWhite, "New Wi-Fi");
        drawText(s, lines[1], fonts::DejaVu40, kWhite, "password?");
        drawText(s, at.seconds, fonts::DejaVu72, kWhite, std::to_string(what.number));
        drawText(s, at.how, fonts::DejaVu24, kWhite, "Leave the ignition on");
        drawText(s, at.cancel, fonts::DejaVu18, kGrey, "Switch it off to keep the old one");
    } else {
        const dash::WifiConfig wifi = net::config();
        if (what.notice.empty()) drawText(s, at.title, fonts::DejaVu24, kWhite, "Scan with your phone");
        else drawText(s, at.title, fonts::DejaVu24, kRed, what.notice);
        // Around the code stays a white edge of at least four of its dots.
        const int edge = at.qr.w * 4 / 37;
        s.fillRect(at.qr.x, at.qr.y, at.qr.w, at.qr.h, kWhite);
        s.qrcode(dash::wifiQrText(wifi.apSsid, wifi.apPassword).c_str(), at.qr.x + edge, at.qr.y + edge, at.qr.w - 2 * edge);
        drawText(s, at.name, fonts::DejaVu24, kWhite, "Wi-Fi: " + wifi.apSsid);
        drawText(s, at.label, fonts::DejaVu18, kGrey, "Password");
        drawText(s, at.password, fonts::DejaVu40, kWhite, wifi.apPassword);
    }
    display.push(s, Rect{0, 0, vp.width(), vp.height()});
    return true;
}
