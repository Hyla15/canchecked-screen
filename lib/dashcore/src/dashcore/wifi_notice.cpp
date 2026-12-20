#include "wifi_notice.h"

#include <algorithm>

#include "ms_time.h"

namespace dash {

WifiNotice::Shows WifiNotice::update(uint32_t nowMs, bool engineRuns, uint32_t password) {
    if (password != password_) {
        password_ = password;
        passwordMs_ = nowMs;
        passwordSeen_ = false;
    }

    if (countdown_ == Countdown::Asked) {
        countdown_ = Countdown::Runs;
        countdownMs_ = nowMs;
    }
    if (countdown_ == Countdown::Runs) {
        if (engineRuns) {
            countdown_ = Countdown::Off;  // it was a car that starts badly
        } else if (msElapsed(nowMs, countdownMs_, kCountdownMs)) {
            countdown_ = Countdown::Off;
            newPassword_ = true;
        } else {
            return shows_ = Shows::Countdown;
        }
    }
    if (password_ == 0 || passwordSeen_ || engineRuns) return shows_ = Shows::Nothing;
    if (shows_ != Shows::Password) passwordMs_ = nowMs;  // it was not on the screen until now
    passwordSeen_ = msElapsed(nowMs, passwordMs_, kPasswordMs);
    return shows_ = passwordSeen_ ? Shows::Nothing : Shows::Password;
}

bool WifiNotice::dismiss() {
    if (shows_ == Shows::Nothing) return false;
    if (shows_ == Shows::Countdown) countdown_ = Countdown::Off;
    else passwordSeen_ = true;
    shows_ = Shows::Nothing;
    return true;
}

bool WifiNotice::takeNewPassword() {
    const bool wanted = newPassword_;
    newPassword_ = false;
    return wanted;
}

uint32_t WifiNotice::secondsLeft(uint32_t nowMs) const {
    const uint32_t gone = std::min(msAge(nowMs, countdownMs_), kCountdownMs - 1);
    return (kCountdownMs - gone + 999) / 1000;
}

std::string wifiQrText(const std::string& ssid, const std::string& password) {
    const auto escaped = [](const std::string& s) {
        std::string out;
        for (char c : s) {
            if (c == '\\' || c == ';' || c == ',' || c == ':' || c == '"') out.push_back('\\');
            out.push_back(c);
        }
        return out;
    };
    return "WIFI:T:WPA;S:" + escaped(ssid) + ";P:" + escaped(password) + ";;";
}

WifiNoticePlaces wifiNoticePlaces(const Viewport& vp) {
    const auto row = [&vp](float y, float h) {
        return vp.bandPx(int16_t(float(vp.height()) * y), int16_t(float(vp.height()) * h));
    };
    const int16_t side = int16_t(int(float(std::min(vp.width(), vp.height())) * 0.48f) & ~1);
    WifiNoticePlaces p;
    p.title = row(0.075f, 0.065f);
    p.qr = Rect{int16_t((vp.cx() - side / 2) & ~1), int16_t(int(float(vp.height()) * 0.15f) & ~1), side, side};
    p.name = row(0.645f, 0.065f);
    p.label = row(0.715f, 0.05f);
    p.password = row(0.77f, 0.1f);
    p.question = row(0.13f, 0.22f);
    p.seconds = row(0.37f, 0.24f);
    p.how = row(0.65f, 0.08f);
    p.cancel = row(0.74f, 0.065f);
    return p;
}

}  // namespace dash
