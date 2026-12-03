#pragma once

#include <cstdint>

namespace xrt {

int64_t gameClockNs();
void setGamePaused(bool paused);
bool gamePaused();
void waitWhileGamePaused();

}
