#pragma once

#include "sim_engine.h"

namespace sim {

// The serial console (115200 baud; a line ends with CR or LF). Call often from loop().
void consolePoll(Engine& engine);

void printHelp();

}  // namespace sim
