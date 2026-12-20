#pragma once

#include <cstdint>

// The way out when the Wi-Fi password is forgotten (dash::ShortStarts): counts the short starts
// in flash.
namespace app {

// setup(): counts this start. After the settings are loaded.
void beginShortStarts();

// Whether this start comes after five short ones, so the screen offers a new password.
bool offersNewPassword();

// Net task: after dash::ShortStarts::kShortMs this start was not a short one.
void shortStartsTick(uint32_t nowMs);

}  // namespace app
