#pragma once

#include <cstddef>
#include <cstdint>

// The board's I2C bus (GPIO47/48; see docs/hardware.md): the touch controller, the motion sensor and
// the RTC. Every transfer has the bus for itself, so any task may use it; none takes longer than half a
// millisecond.
namespace i2cbus {

// Before anything else here. False when the bus does not start: every transfer fails then.
bool begin();

// `n` bytes from register `reg` of the chip at address `at`. False when it did not answer.
bool read(uint8_t at, uint8_t reg, uint8_t* out, size_t n);
bool write(uint8_t at, uint8_t reg, const uint8_t* data, size_t n);
inline bool write(uint8_t at, uint8_t reg, uint8_t value) { return write(at, reg, &value, 1); }

// Keeps the bus for this task until the end of the block: the transfers of other tasks wait.
class Hold {
public:
    Hold();
    ~Hold();
    Hold(const Hold&) = delete;
    Hold& operator=(const Hold&) = delete;
};

}  // namespace i2cbus
