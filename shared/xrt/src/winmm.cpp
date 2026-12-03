#include "xrt/clock.h"
#include "xrt/platform.h"
#include "xrt/runtime.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <deque>
#include <mutex>
#include <thread>

namespace xrt {

namespace {

constexpr uint32_t WHDR_DONE = 1, WHDR_PREPARED = 2, WHDR_INQUEUE = 0x10;

struct Pending {
    uint8_t* hdr;
    uint64_t end;
};

struct WaveOut {
    std::mutex mu;
    std::deque<Pending> pending;
    uint64_t pushed = 0;
    uint64_t callback = 0;
    uint64_t instance = 0;
    uint32_t mode = 0;
    bool open = false;
    std::atomic<bool> running{false};
    std::thread monitor;
} gWave;

uint32_t& hdrFlags(uint8_t* hdr) { return *reinterpret_cast<uint32_t*>(hdr + 24); }

void completeUpTo(uint64_t consumed) {
    std::vector<uint8_t*> done;
    {
        std::lock_guard g(gWave.mu);
        while (!gWave.pending.empty() && gWave.pending.front().end <= consumed) {
            done.push_back(gWave.pending.front().hdr);
            gWave.pending.pop_front();
        }
    }
    for (uint8_t* h : done) {
        __atomic_fetch_and(&hdrFlags(h), ~WHDR_INQUEUE, __ATOMIC_SEQ_CST);
        __atomic_fetch_or(&hdrFlags(h), WHDR_DONE, __ATOMIC_SEQ_CST);
        if (gWave.mode == 0x10000 && gWave.callback) postWindowMessage(gWave.callback, 0x3bd, 0x60001, reinterpret_cast<uint64_t>(h));
        else if (gWave.mode == 0x30000 && gWave.callback)
            Runtime::get().callGuest(gWave.callback, {0x60001, 0x3bd, gWave.instance, reinterpret_cast<uint64_t>(h), 0});
    }
}

void monitorLoop() {
    while (gWave.running) {
        uint64_t queued = platform().audioQueuedBytes();
        uint64_t pushed;
        {
            std::lock_guard g(gWave.mu);
            pushed = gWave.pushed;
        }
        completeUpTo(pushed > queued ? pushed - queued : 0);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
}

uint32_t waveOutOpen(uint64_t* hwo, uint32_t, const uint8_t* fmt, uint64_t callback, uint64_t instance, uint32_t flags) {
    uint16_t tag, channels, bits;
    uint32_t rate;
    std::memcpy(&tag, fmt, 2);
    std::memcpy(&channels, fmt + 2, 2);
    std::memcpy(&rate, fmt + 4, 4);
    std::memcpy(&bits, fmt + 14, 2);
    if (flags & 1) return 0;
    if (!platform().audioOpen(int(rate), channels, bits)) return 2;
    gWave.callback = callback;
    gWave.instance = instance;
    gWave.mode = flags & 0x70000;
    gWave.open = true;
    if (!gWave.running.exchange(true)) gWave.monitor = std::thread(monitorLoop);
    if (hwo) *hwo = 0x60001;
    fprintf(stderr, "xrt: waveOut %u Hz, %u ch, %u bit, mode %#x\n", rate, channels, bits, gWave.mode);
    return 0;
}

uint32_t waveOutPrepareHeader(uint64_t, uint8_t* hdr, uint32_t) {
    hdrFlags(hdr) |= WHDR_PREPARED;
    hdrFlags(hdr) &= ~WHDR_DONE;
    return 0;
}

uint32_t waveOutUnprepareHeader(uint64_t, uint8_t* hdr, uint32_t) {
    if (hdrFlags(hdr) & WHDR_INQUEUE) return 33;
    hdrFlags(hdr) &= ~WHDR_PREPARED;
    return 0;
}

uint32_t waveOutWrite(uint64_t, uint8_t* hdr, uint32_t) {
    uint64_t data;
    uint32_t len;
    std::memcpy(&data, hdr, 8);
    std::memcpy(&len, hdr + 8, 4);
    __atomic_fetch_and(&hdrFlags(hdr), ~WHDR_DONE, __ATOMIC_SEQ_CST);
    __atomic_fetch_or(&hdrFlags(hdr), WHDR_INQUEUE, __ATOMIC_SEQ_CST);
    static std::atomic<uint64_t> writes{0};
    uint64_t n = ++writes;
    if (getenv("XRT_TRACE_AUDIO") && (n < 5 || n % 200 == 0)) fprintf(stderr, "xrt: waveOutWrite #%llu len %u\n", (unsigned long long)n, len);
    std::lock_guard g(gWave.mu);
    platform().audioQueue(reinterpret_cast<void*>(data), len);
    gWave.pushed += len;
    gWave.pending.push_back({hdr, gWave.pushed});
    return 0;
}

uint32_t waveOutReset(uint64_t) {
    uint64_t pushed;
    {
        std::lock_guard g(gWave.mu);
        pushed = gWave.pushed;
    }
    completeUpTo(pushed);
    return 0;
}

uint32_t waveOutClose(uint64_t) {
    gWave.running = false;
    if (gWave.monitor.joinable()) gWave.monitor.join();
    platform().audioClose();
    gWave.open = false;
    return 0;
}

uint32_t timeGetTime() {
    static int64_t start = gameClockNs();
    return uint32_t((gameClockNs() - start) / 1000000) + 100000;
}
uint32_t timePeriod(uint32_t) { return 0; }
uint32_t timeGetDevCaps(uint32_t* caps, uint32_t size) {
    if (size >= 8) {
        caps[0] = 1;
        caps[1] = 1000000;
    }
    return 0;
}

uint32_t xinputGetState(uint32_t index, uint8_t* state) {
    static bool logged = false;
    if (!logged) {
        logged = true;
        fprintf(stderr, "xrt: game polls XInput\n");
    }
    PadState p = platform().pad(int(index));
    if (!p.connected) return 1167;
    static uint32_t packet = 0;
    ++packet;
    std::memcpy(state, &packet, 4);
    std::memcpy(state + 4, &p.buttons, 2);
    state[6] = p.leftTrigger;
    state[7] = p.rightTrigger;
    std::memcpy(state + 8, &p.lx, 2);
    std::memcpy(state + 10, &p.ly, 2);
    std::memcpy(state + 12, &p.rx, 2);
    std::memcpy(state + 14, &p.ry, 2);
    return 0;
}

uint32_t xinputSetState(uint32_t index, void*) { return platform().pad(int(index)).connected ? 0 : 1167; }

uint32_t xinputGetCapabilities(uint32_t index, uint32_t, uint8_t* caps) {
    if (!platform().pad(int(index)).connected) return 1167;
    std::memset(caps, 0, 20);
    caps[0] = 1;
    caps[1] = 1;
    uint16_t all = 0xf3ff;
    std::memcpy(caps + 4, &all, 2);
    caps[6] = caps[7] = 255;
    int16_t full = int16_t(0xffc0);
    for (int i = 0; i < 4; ++i) std::memcpy(caps + 8 + i * 2, &full, 2);
    return 0;
}

void xinputEnable(uint32_t) {}

}

void registerWinmm(Runtime& rt) {
    const char* w = "winmm.dll";
    rt.def<waveOutOpen>(w, "waveOutOpen");
    rt.def<waveOutPrepareHeader>(w, "waveOutPrepareHeader");
    rt.def<waveOutUnprepareHeader>(w, "waveOutUnprepareHeader");
    rt.def<waveOutWrite>(w, "waveOutWrite");
    rt.def<waveOutReset>(w, "waveOutReset");
    rt.def<waveOutClose>(w, "waveOutClose");
    rt.def<timeGetTime>(w, "timeGetTime");
    rt.def<timePeriod>(w, "timeBeginPeriod");
    rt.def<timePeriod>(w, "timeEndPeriod");
    rt.def<timeGetDevCaps>(w, "timeGetDevCaps");
    for (const char* x : {"xinput1_4.dll", "xinput1_3.dll", "xinput9_1_0.dll"}) {
        rt.def<xinputGetState>(x, "XInputGetState");
        rt.def<xinputSetState>(x, "XInputSetState");
        rt.def<xinputGetCapabilities>(x, "XInputGetCapabilities");
        rt.def<xinputEnable>(x, "XInputEnable");
        rt.def<xinputGetState>(x, "#100");
    }
}

}
