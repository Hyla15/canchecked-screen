#pragma once

// Include this last, in a file with loops that run for every pixel of the screen, up to 30
// times a second: they are worth more than the firmware's default, which is to keep the code
// small (-Os).
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif
