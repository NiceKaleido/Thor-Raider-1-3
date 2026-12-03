#include "xrt/clock.h"

#include <chrono>
#include <condition_variable>
#include <mutex>

namespace xrt {

namespace {
std::mutex gMu;
std::condition_variable gCv;
bool gPaused = false;
int64_t gPausedTotal = 0;
int64_t gPauseStart = 0;

int64_t steadyNs() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
}

int64_t gameClockNs() {
    std::lock_guard g(gMu);
    int64_t now = gPaused ? gPauseStart : steadyNs();
    return now - gPausedTotal;
}

void setGamePaused(bool paused) {
    {
        std::lock_guard g(gMu);
        if (paused == gPaused) return;
        if (paused) gPauseStart = steadyNs();
        else gPausedTotal += steadyNs() - gPauseStart;
        gPaused = paused;
    }
    gCv.notify_all();
}

bool gamePaused() {
    std::lock_guard g(gMu);
    return gPaused;
}

void waitWhileGamePaused() {
    std::unique_lock l(gMu);
    gCv.wait(l, [] { return !gPaused; });
}

}
