// Bench simulator (docs/simulator.md): a classic ESP32 with a CAN transceiver that sends the
// messages of an ECU from its DBC, so the dashboard can be tested at the kitchen table.
//
// Never connect it to a car's CAN bus: it sends the ECU's own message IDs.

#include <Arduino.h>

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

// Sends every message when it is due: woken every millisecond.
void transmitTask(void*) {
    TickType_t last = xTaskGetTickCount();
    const TickType_t period = pdMS_TO_TICKS(1) > 0 ? pdMS_TO_TICKS(1) : 1;
    for (;;) {
        engine.tick(millis());
        vTaskDelayUntil(&last, period);
    }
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

    engine.begin(sim::loadSettings(), millis());
    xTaskCreatePinnedToCore(transmitTask, "sim_tx", kTxStack, nullptr, kTxPriority, nullptr, kTxCore);

    Serial.print(engine.statusText().c_str());
    Serial.println("Type 'help' for commands.");
}

void loop() {
    sim::consolePoll(engine);
    delay(5);
}
