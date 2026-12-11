// Bench simulator (docs/simulator.md): a classic ESP32 with a CAN transceiver that sends the
// messages of an ECU from its DBC, so the dashboard can be tested at the kitchen table.
//
// Never connect it to a car's CAN bus: it sends the ECU's own message IDs.

#include <Arduino.h>

#include "dashcore/ms_time.h"
#include "sim_can.h"
#include "sim_console.h"
#include "sim_engine.h"
#include "sim_settings.h"

namespace {

sim::SimCan can;
sim::Engine engine(can);

constexpr uint32_t kTxStack = 6144;
constexpr UBaseType_t kTxPriority = 10;
constexpr BaseType_t kTxCore = 0;  // no Wi-Fi here; the console runs on core 1

constexpr int kBootButtonPin = 0;  // BOOT on every ESP32 devkit: pressed = low
constexpr uint32_t kDebounceMs = 40;
constexpr uint32_t kBlinkHalfMs = 125;

// Sends every message when it is due: woken every millisecond.
void transmitTask(void*) {
    TickType_t last = xTaskGetTickCount();
    const TickType_t period = pdMS_TO_TICKS(1) > 0 ? pdMS_TO_TICKS(1) : 1;
    for (;;) {
        engine.tick(millis());
        vTaskDelayUntil(&last, period);
    }
}

// BOOT button: the next scenario on each press.
void pollButton(uint32_t now) {
    static bool lastPressed = false;
    static uint32_t changedMs = 0;
    const bool pressed = digitalRead(kBootButtonPin) == LOW;
    if (pressed == lastPressed || !dash::msElapsed(now, changedMs, kDebounceMs)) return;
    lastPressed = pressed;
    changedMs = now;
    if (pressed) Serial.printf("Scenario: %s (BOOT button)\n", engine.nextScenario());
}

// LED: blinks while frames go out, on with bus errors, off when stopped.
void updateLed(uint32_t now) {
    static int pin = -1;
    const int want = engine.ledPin();
    if (want != pin) {
        if (pin >= 0) {
            digitalWrite(pin, LOW);
            pinMode(pin, INPUT);
        }
        pin = want;
        if (pin >= 0) pinMode(pin, OUTPUT);
    }
    if (pin < 0) return;
    bool on = false;
    switch (engine.led(now)) {
        case sim::Engine::Led::Off: on = false; break;
        case sim::Engine::Led::On: on = true; break;
        case sim::Engine::Led::Blink: on = (now / kBlinkHalfMs) % 2 == 0; break;
    }
    digitalWrite(pin, on ? HIGH : LOW);
}

}  // namespace

void setup() {
    Serial.begin(115200);
    delay(300);  // let the USB serial adapter settle, or the banner is lost
    Serial.println();
    Serial.println("=== CAN bench simulator ===");
    Serial.printf("Firmware: %s (built %s %s)\n", SIM_VERSION, __DATE__, __TIME__);
    Serial.printf("Chip:     %s rev %d, %d cores\n", ESP.getChipModel(), ESP.getChipRevision(), ESP.getChipCores());
    Serial.println("Never connect the simulator to a car's CAN bus: it sends the ECU's own IDs.");

    pinMode(kBootButtonPin, INPUT_PULLUP);
    engine.begin(sim::loadSettings(), millis());
    xTaskCreatePinnedToCore(transmitTask, "sim_tx", kTxStack, nullptr, kTxPriority, nullptr, kTxCore);

    Serial.print(engine.statusText().c_str());
    Serial.println("Type 'help' for commands.");
}

void loop() {
    const uint32_t now = millis();
    sim::consolePoll(engine);
    pollButton(now);
    updateLed(now);
    delay(5);
}
