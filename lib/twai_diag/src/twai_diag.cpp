#include "twai_diag.h"

#include <atomic>

#include <esp_attr.h>
#include <hal/twai_hal.h>

namespace twai_diag {

namespace {
std::atomic<uint8_t> lastCode{dash::kNoErrorCode};
std::atomic<uint32_t> overruns{0};
dash::ErrorBudget budget;
// The receive buffer of the controller. Only used in its interrupt.
enum class Buffer : uint8_t { Good, RanOver, BeginAgain, Emptying };
Buffer buffer = Buffer::Good;
portMUX_TYPE budgetMux = portMUX_INITIALIZER_UNLOCKED;  // budget, and the bit in the register that goes with it
constexpr uint32_t kBusErrorInterrupt = 1u << 7;        // IER.7, on both chips
twai_node_handle_t kept = nullptr;  // a node that could not be deleted (see releaseNode)

esp_err_t deleteNode(twai_node_handle_t node) {
    esp_err_t err = twai_node_disable(node);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) log_w("twai_node_disable: %s", esp_err_to_name(err));
    err = twai_node_delete(node);
    if (err != ESP_OK) log_e("twai_node_delete: %s", esp_err_to_name(err));
    return err;
}
}  // namespace

void allowErrors() {
    portENTER_CRITICAL(&budgetMux);
    if (budget.refill(millis())) {
        // The code of an error that came while they were off: until it is read, no other one interrupts.
        (void)TWAI.error_code_capture_reg.val;
        TWAI.interrupt_enable_reg.val = TWAI.interrupt_enable_reg.val | kBusErrorInterrupt;
    }
    portEXIT_CRITICAL(&budgetMux);
}

uint8_t lastErrorCode() { return lastCode.load(std::memory_order_relaxed); }

uint32_t bufferOverruns() { return overruns.load(std::memory_order_relaxed); }

bool releaseNode(twai_node_handle_t node) {
    if (kept != nullptr && deleteNode(kept) == ESP_OK) kept = nullptr;
    if (node != nullptr && deleteNode(node) != ESP_OK) {
        if (kept == nullptr) {
            kept = node;
        } else {
            log_e("two TWAI nodes could not be deleted; the controller stays taken until a restart");
        }
    }
    return kept == nullptr;
}

esp_err_t setBitTiming(twai_node_handle_t node, uint32_t bitrate, const dash::BitTiming* timing) {
    dash::BitTiming standard;
    if (timing == nullptr) {
        if (!dash::standardBitTiming(getApbFrequency(), bitrate, standard)) return ESP_OK;
        timing = &standard;
    }
    twai_timing_advanced_config_t t = {};
    t.brp = timing->brp;
    t.tseg_1 = timing->tseg1;
    t.tseg_2 = timing->tseg2;
    t.sjw = timing->sjw;
    const esp_err_t err = twai_node_reconfig_timing(node, &t, nullptr);
    if (err != ESP_OK) log_e("TWAI timing %s refused: %s", timing->text().c_str(), esp_err_to_name(err));
    return err;
}

}  // namespace twai_diag

#if CONFIG_TWAI_ISR_IN_IRAM
#define TWAI_DIAG_ISR_ATTR IRAM_ATTR
#else
#define TWAI_DIAG_ISR_ATTR
#endif

// The driver's interrupt handler starts with twai_hal_get_events(). For a bus error that reads
// the ECC register, which clears it and re-arms the capture, turns the type into the bit, form,
// stuff and ACK flags of hal->errors and forgets the rest. This wrapper reads the register
// first and keeps it, then sets what the HAL would have set from it, because the HAL now reads
// an empty register. That is, in ESP-IDF 5.5 (hal/twai_hal_v1.c, checked in the disassembly of
// pioarduino 55.03.313 for both chips):
// - the flags: bit, form and stuff by the type, ACK for an "other" error in the ACK slot;
// - classic ESP32 only, errata "RX frame invalid": a receive error in the data field, the CRC
//   sequence, or an "other" error in the ACK delimiter asks the driver to reset the controller.
// When the register was still empty (the error came between the two reads) the HAL had the
// code and set the flags itself; the code is then lost: kNoErrorCode.
extern "C" uint32_t __real_twai_hal_get_events(twai_hal_context_t* hal);

extern "C" TWAI_DIAG_ISR_ATTR uint32_t __wrap_twai_hal_get_events(twai_hal_context_t* hal) {
    if (twai_diag::buffer == twai_diag::Buffer::RanOver) twai_diag::buffer = twai_diag::Buffer::BeginAgain;  // a frame came after it
    const uint8_t ecc = uint8_t(TWAI.error_code_capture_reg.val & 0xFF);
    uint32_t events = __real_twai_hal_get_events(hal);
    if ((events & TWAI_HAL_EVENT_BUS_ERR) == 0) return events;
    portENTER_CRITICAL_ISR(&twai_diag::budgetMux);
    if (!twai_diag::budget.spend()) TWAI.interrupt_enable_reg.val = TWAI.interrupt_enable_reg.val & ~twai_diag::kBusErrorInterrupt;
    portEXIT_CRITICAL_ISR(&twai_diag::budgetMux);
    twai_diag::lastCode.store(ecc, std::memory_order_relaxed);
    if (ecc == dash::kNoErrorCode) return events;
    const uint8_t type = ecc >> 6;
    const uint8_t segment = dash::errorCodeSegment(ecc);
    hal->errors.bit_err = type == 0;
    hal->errors.form_err = type == 1;
    hal->errors.stuff_err = type == 2;
    hal->errors.ack_err = type == 3 && segment == 0x19;
#if CONFIG_IDF_TARGET_ESP32 && CONFIG_TWAI_ERRATA_FIX_RX_FRAME_INVALID
    if (dash::errorCodeWhileReceiving(ecc) && ((segment & 0x1D) == 0x08 || (segment == 0x1B && type == 3))) {
        events |= TWAI_HAL_EVENT_NEED_PERIPH_RESET;
    }
#endif
    return events;
}

// The controller keeps 64 bytes of received frames, five on average, and counts up to 64 that it had no room for: those come out
// one by one as "missed". On the ESP32-S3 that sometimes leaves the buffer at a wrong place (once in some 1,500 times on a full
// bus). From then on it stays wrong: the first frame after each time that it ran over is made of pieces of others, with an ID and
// values that nobody sent (docs/hardening.md, finding 125). In reset mode the controller begins the buffer again. That comes with
// the interrupt of the next frame, right after its end: at any other moment it can break off the acknowledging of a frame, and
// then its sender has to send it again. The frame after it can be missed. The classic ESP32 has a fault like it, for which the HAL
// resets the controller by itself.
extern "C" bool __real_twai_hal_read_rx_fifo(twai_hal_context_t* hal, twai_hal_frame_t* frame);

extern "C" TWAI_DIAG_ISR_ATTR bool __wrap_twai_hal_read_rx_fifo(twai_hal_context_t* hal, twai_hal_frame_t* frame) {
    using twai_diag::Buffer;
    if (!__real_twai_hal_read_rx_fifo(hal, frame)) {
        if (twai_diag::buffer != Buffer::RanOver) twai_diag::overruns.fetch_add(1, std::memory_order_relaxed);
        twai_diag::buffer = Buffer::RanOver;
        return false;
    }
#if CONFIG_IDF_TARGET_ESP32S3
    const Buffer before = twai_diag::buffer;
    if (before == Buffer::BeginAgain || before == Buffer::Emptying) {
        const bool empty = TWAI.rx_message_counter_reg.val == 0;
        twai_diag::buffer = empty ? Buffer::Good : Buffer::Emptying;
        if (empty && !TWAI.status_reg.bs) {  // bus-off: leaving reset mode would begin the recovery
            TWAI.mode_reg.rm = 1;
            TWAI.mode_reg.rm = 0;
        }
        // More frames wait: it can have run over once more meanwhile, and then the first one is not to be trusted.
        if (!empty && before == Buffer::BeginAgain) return false;
    }
#endif
    return true;
}
