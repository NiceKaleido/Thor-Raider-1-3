#include "xrt/clock.h"
#include "xrt/platform.h"
#include "xrt/runtime.h"
#include "xrt/win32.h"

#include <chrono>
#include <cstdio>
#include <deque>
#include <mutex>

namespace xrt {

namespace {

Platform* gPlatform = nullptr;

struct WndClass {
    std::string name;
    uint64_t wndProc = 0;
    uint64_t instance = 0;
    uint32_t extra = 0;
};

struct Window {
    uint64_t hwnd = 0;
    std::string className;
    uint64_t wndProc = 0;
    uint32_t style = 0;
    uint32_t exStyle = 0;
    int x = 0, y = 0, w = 0, h = 0;
    bool real = false;
    bool visible = false;
    std::map<int32_t, uint64_t> longs;
    uint8_t placement[44] = {};
};

struct Msg {
    uint64_t hwnd;
    uint32_t message;
    uint64_t wParam;
    uint64_t lParam;
};

struct UserState {
    std::recursive_mutex mu;
    std::map<std::string, WndClass> classes;
    std::map<uint16_t, std::string> atoms;
    uint16_t nextAtom = 0xc000;
    std::map<uint64_t, Window> windows;
    uint64_t nextHwnd = 0x10010;
    uint64_t mainWindow = 0;
    std::deque<Msg> queue;
    int cursorX = 0, cursorY = 0;
    bool quit = false;
} gUser;

constexpr uint32_t WM_CREATE = 0x1, WM_DESTROY = 0x2, WM_SIZE = 0x5, WM_ACTIVATE = 0x6, WM_SETFOCUS = 0x7,
                   WM_KILLFOCUS = 0x8, WM_CLOSE = 0x10, WM_QUIT = 0x12, WM_SHOWWINDOW = 0x18, WM_ACTIVATEAPP = 0x1c,
                   WM_NCCREATE = 0x81, WM_KEYDOWN = 0x100, WM_KEYUP = 0x101, WM_CHAR = 0x102, WM_SYSKEYDOWN = 0x104,
                   WM_SYSKEYUP = 0x105, WM_MOUSEMOVE = 0x200, WM_LBUTTONDOWN = 0x201, WM_LBUTTONUP = 0x202,
                   WM_RBUTTONDOWN = 0x204, WM_RBUTTONUP = 0x205, WM_MBUTTONDOWN = 0x207, WM_MBUTTONUP = 0x208;

uint64_t sendMessage(uint64_t hwnd, uint32_t msg, uint64_t wp, uint64_t lp) {
    uint64_t proc = 0;
    {
        std::lock_guard g(gUser.mu);
        auto it = gUser.windows.find(hwnd);
        if (it != gUser.windows.end()) proc = it->second.wndProc;
    }
    if (!proc) return 0;
    return Runtime::get().callGuest(proc, {hwnd, msg, wp, lp});
}

void post(uint64_t hwnd, uint32_t msg, uint64_t wp, uint64_t lp) {
    std::lock_guard g(gUser.mu);
    gUser.queue.push_back({hwnd, msg, wp, lp});
}

uint64_t makeKeyLParam(const InputEvent& e) {
    uint64_t lp = 1 | (uint64_t(e.scan & 0xff) << 16);
    if (e.scan & 0x100) lp |= 1ull << 24;
    if (!e.down) lp |= (1ull << 30) | (1ull << 31);
    else if (e.repeat) lp |= 1ull << 30;
    return lp;
}

void pumpPlatform() {
    if (!gPlatform) return;
    std::vector<InputEvent> evs;
    gPlatform->pollEvents(evs);
    uint64_t hwnd = gUser.mainWindow;
    for (const auto& e : evs) {
        switch (e.type) {
        case InputEvent::Key: {
            bool alt = e.vk == 0x12 || e.vk == 0xa4 || e.vk == 0xa5;
            uint32_t m = e.down ? (alt ? WM_SYSKEYDOWN : WM_KEYDOWN) : (alt ? WM_SYSKEYUP : WM_KEYUP);
            post(hwnd, m, e.vk, makeKeyLParam(e));
            break;
        }
        case InputEvent::MouseMove:
            gUser.cursorX = e.x;
            gUser.cursorY = e.y;
            post(hwnd, WM_MOUSEMOVE, 0, uint64_t(uint16_t(e.x)) | (uint64_t(uint16_t(e.y)) << 16));
            break;
        case InputEvent::MouseButton: {
            static const uint32_t downs[3] = {WM_LBUTTONDOWN, WM_RBUTTONDOWN, WM_MBUTTONDOWN};
            static const uint32_t ups[3] = {WM_LBUTTONUP, WM_RBUTTONUP, WM_MBUTTONUP};
            int b = std::min(std::max(e.button, 0), 2);
            post(hwnd, e.down ? downs[b] : ups[b], 0, uint64_t(uint16_t(e.x)) | (uint64_t(uint16_t(e.y)) << 16));
            break;
        }
        case InputEvent::Quit: post(hwnd, WM_CLOSE, 0, 0); break;
        case InputEvent::FocusGained:
            post(hwnd, WM_ACTIVATEAPP, 1, 0);
            post(hwnd, WM_ACTIVATE, 1, 0);
            post(hwnd, WM_SETFOCUS, 0, 0);
            break;
        case InputEvent::FocusLost:
            post(hwnd, WM_ACTIVATEAPP, 0, 0);
            post(hwnd, WM_ACTIVATE, 0, 0);
            post(hwnd, WM_KILLFOCUS, 0, 0);
            break;
        case InputEvent::Resized:
            post(hwnd, WM_SIZE, 0, uint64_t(uint16_t(e.x)) | (uint64_t(uint16_t(e.y)) << 16));
            break;
        }
    }
}

uint32_t systemParametersInfoA(uint32_t action, uint32_t, uint8_t* param, uint32_t) {
    if ((action == 0x3a || action == 0x34 || action == 0x32) && param) {
        uint32_t cb;
        std::memcpy(&cb, param, 4);
        if (cb >= 8) std::memset(param + 4, 0, cb - 4);
    }
    if (action == 0x30 && param) {
        int w, h;
        platform().displaySize(w, h);
        int32_t r[4] = {0, 0, w, h};
        std::memcpy(param, r, 16);
    }
    return 1;
}

int32_t getSystemMetrics(int32_t i) {
    int w = 1920, h = 1080;
    if (gPlatform) gPlatform->displaySize(w, h);
    switch (i) {
    case 0: case 78: return w;
    case 1: case 79: return h;
    case 80: return 1;
    default: return 0;
    }
}

uint32_t adjustWindowRect(int32_t*, uint32_t, uint32_t) { return 1; }
uint64_t loadIconA(uint64_t, const char*) { return 0x20001; }
uint64_t loadCursorA(uint64_t, const char*) { return 0x20002; }
uint64_t setCursor(uint64_t) { return 0x20002; }
uint64_t getStockObject(int32_t) { return 0x30001; }

uint16_t registerClassExA(const uint8_t* wc) {
    WndClass c;
    std::memcpy(&c.wndProc, wc + 8, 8);
    std::memcpy(&c.extra, wc + 20, 4);
    std::memcpy(&c.instance, wc + 24, 8);
    uint64_t namePtr;
    std::memcpy(&namePtr, wc + 64, 8);
    c.name = namePtr < 0x10000 ? "#" + std::to_string(namePtr) : lower(reinterpret_cast<const char*>(namePtr));
    std::lock_guard g(gUser.mu);
    uint16_t atom = gUser.nextAtom++;
    gUser.atoms[atom] = c.name;
    gUser.classes[c.name] = c;
    return atom;
}

uint64_t createWindowExA(uint32_t exStyle, const char* cls, const char* title, uint32_t style, int32_t x, int32_t y, int32_t w,
                         int32_t h, uint64_t, uint64_t, uint64_t instance, uint64_t param) {
    std::string className;
    {
        std::lock_guard g(gUser.mu);
        uint64_t c = reinterpret_cast<uint64_t>(cls);
        className = c < 0x10000 ? gUser.atoms[uint16_t(c)] : lower(cls);
    }
    Window win;
    {
        std::lock_guard g(gUser.mu);
        auto it = gUser.classes.find(className);
        win.hwnd = gUser.nextHwnd;
        gUser.nextHwnd += 0x10;
        win.className = className;
        win.wndProc = it != gUser.classes.end() ? it->second.wndProc : 0;
        win.style = style;
        win.exStyle = exStyle;
        win.x = x;
        win.y = y;
        win.w = w;
        win.h = h;
        win.real = (style & 0x00c00000u) != 0 && gUser.mainWindow == 0;
        if (win.real) gUser.mainWindow = win.hwnd;
        gUser.windows[win.hwnd] = win;
    }
    if (win.real) {
        int dw, dh;
        platform().displaySize(dw, dh);
        if (!platform().createWindow(title ? title : "Tomb Raider", w > 0 && w < 16384 ? w : dw, h > 0 && h < 16384 ? h : dh))
            Runtime::get().fatal("platform window creation failed");
    }
    uint8_t cs[0x50] = {};
    std::memcpy(cs + 0x00, &param, 8);
    std::memcpy(cs + 0x08, &instance, 8);
    std::memcpy(cs + 0x20, &h, 4);
    std::memcpy(cs + 0x24, &w, 4);
    std::memcpy(cs + 0x28, &y, 4);
    std::memcpy(cs + 0x2c, &x, 4);
    std::memcpy(cs + 0x30, &style, 4);
    uint64_t tp = reinterpret_cast<uint64_t>(title), cp = reinterpret_cast<uint64_t>(cls);
    std::memcpy(cs + 0x38, &tp, 8);
    std::memcpy(cs + 0x40, &cp, 8);
    std::memcpy(cs + 0x48, &exStyle, 4);
    sendMessage(win.hwnd, WM_NCCREATE, 0, reinterpret_cast<uint64_t>(cs));
    sendMessage(win.hwnd, WM_CREATE, 0, reinterpret_cast<uint64_t>(cs));
    return win.hwnd;
}

uint32_t destroyWindow(uint64_t hwnd) {
    sendMessage(hwnd, WM_DESTROY, 0, 0);
    std::lock_guard g(gUser.mu);
    gUser.windows.erase(hwnd);
    if (hwnd == gUser.mainWindow) gUser.mainWindow = 0;
    return 1;
}

uint32_t showWindow(uint64_t hwnd, int32_t cmd) {
    bool real;
    {
        std::lock_guard g(gUser.mu);
        auto it = gUser.windows.find(hwnd);
        if (it == gUser.windows.end()) return 0;
        it->second.visible = cmd != 0;
        real = it->second.real;
    }
    if (real) {
        platform().showWindow(cmd != 0);
        int w, h;
        platform().windowSize(w, h);
        sendMessage(hwnd, WM_SHOWWINDOW, cmd != 0, 0);
        sendMessage(hwnd, WM_ACTIVATEAPP, 1, 0);
        sendMessage(hwnd, WM_ACTIVATE, 1, 0);
        sendMessage(hwnd, WM_SETFOCUS, 0, 0);
        sendMessage(hwnd, WM_SIZE, 0, uint64_t(uint16_t(w)) | (uint64_t(uint16_t(h)) << 16));
    }
    return 1;
}

uint32_t peekMessageA(uint8_t* msg, uint64_t, uint32_t, uint32_t, uint32_t remove) {
    pumpPlatform();
    std::lock_guard g(gUser.mu);
    if (gUser.queue.empty()) return 0;
    Msg m = gUser.queue.front();
    if (remove & 1) gUser.queue.pop_front();
    std::memset(msg, 0, 48);
    std::memcpy(msg + 0, &m.hwnd, 8);
    std::memcpy(msg + 8, &m.message, 4);
    std::memcpy(msg + 16, &m.wParam, 8);
    std::memcpy(msg + 24, &m.lParam, 8);
    uint32_t t = uint32_t(gameClockNs() / 1000000);
    std::memcpy(msg + 32, &t, 4);
    return 1;
}

uint32_t translateMessage(const uint8_t*) { return 0; }

uint64_t dispatchMessageA(const uint8_t* msg) {
    uint64_t hwnd, wp, lp;
    uint32_t m;
    std::memcpy(&hwnd, msg, 8);
    std::memcpy(&m, msg + 8, 4);
    std::memcpy(&wp, msg + 16, 8);
    std::memcpy(&lp, msg + 24, 8);
    return sendMessage(hwnd, m, wp, lp);
}

uint64_t defWindowProcA(uint64_t hwnd, uint32_t msg, uint64_t, uint64_t) {
    if (msg == WM_CLOSE) destroyWindow(hwnd);
    if (msg == WM_NCCREATE) return 1;
    return 0;
}

uint64_t getMessageExtraInfo() { return 0; }
uint64_t setCapture(uint64_t) { return 0; }
uint32_t releaseCapture() { return 1; }
uint32_t setCursorPos(int32_t x, int32_t y) {
    gUser.cursorX = x;
    gUser.cursorY = y;
    return 1;
}
uint32_t getCursorPos(int32_t* p) {
    p[0] = gUser.cursorX;
    p[1] = gUser.cursorY;
    return 1;
}

uint32_t getWindowRect(uint64_t hwnd, int32_t* r) {
    std::lock_guard g(gUser.mu);
    auto it = gUser.windows.find(hwnd);
    int w = 0, h = 0;
    if (it != gUser.windows.end() && it->second.real) platform().windowSize(w, h);
    else if (it != gUser.windows.end()) {
        w = it->second.w;
        h = it->second.h;
    }
    r[0] = 0;
    r[1] = 0;
    r[2] = w;
    r[3] = h;
    return 1;
}

uint32_t moveWindow(uint64_t, int32_t, int32_t, int32_t, int32_t, uint32_t) { return 1; }
uint32_t setWindowTextA(uint64_t hwnd, const char* t) {
    if (hwnd == gUser.mainWindow && t) platform().setWindowTitle(t);
    return 1;
}

int32_t getWindowLongA(uint64_t hwnd, int32_t index) {
    std::lock_guard g(gUser.mu);
    auto it = gUser.windows.find(hwnd);
    if (it == gUser.windows.end()) return 0;
    if (index == -16) return int32_t(it->second.style);
    if (index == -20) return int32_t(it->second.exStyle);
    return int32_t(it->second.longs[index]);
}

int32_t setWindowLongA(uint64_t hwnd, int32_t index, int32_t v) {
    std::lock_guard g(gUser.mu);
    auto it = gUser.windows.find(hwnd);
    if (it == gUser.windows.end()) return 0;
    int32_t old;
    if (index == -16) {
        old = int32_t(it->second.style);
        it->second.style = uint32_t(v);
    } else if (index == -20) {
        old = int32_t(it->second.exStyle);
        it->second.exStyle = uint32_t(v);
    } else {
        old = int32_t(it->second.longs[index]);
        it->second.longs[index] = uint32_t(v);
    }
    return old;
}

uint32_t getWindowPlacement(uint64_t hwnd, uint8_t* wp) {
    std::lock_guard g(gUser.mu);
    auto it = gUser.windows.find(hwnd);
    std::memset(wp, 0, 44);
    uint32_t len = 44, show = 1;
    std::memcpy(wp, &len, 4);
    std::memcpy(wp + 8, &show, 4);
    if (it != gUser.windows.end()) {
        int32_t r[4] = {it->second.x, it->second.y, it->second.x + it->second.w, it->second.y + it->second.h};
        std::memcpy(wp + 28, r, 16);
    }
    return 1;
}
uint32_t setWindowPlacement(uint64_t, const uint8_t*) { return 1; }
uint32_t isIconic(uint64_t) { return 0; }
uint64_t monitorFromWindow(uint64_t, uint32_t) { return 0x40001; }

uint32_t getMonitorInfo(uint64_t, uint8_t* mi) {
    int w, h;
    platform().displaySize(w, h);
    int32_t r[4] = {0, 0, w, h};
    std::memcpy(mi + 4, r, 16);
    std::memcpy(mi + 20, r, 16);
    uint32_t primary = 1;
    std::memcpy(mi + 36, &primary, 4);
    uint32_t cb;
    std::memcpy(&cb, mi, 4);
    if (cb >= 72) {
        static const char16_t dev[] = u"\\\\.\\DISPLAY1";
        std::memcpy(mi + 40, dev, sizeof dev);
    }
    return 1;
}

uint32_t enumDisplaySettingsW(const char16_t*, uint32_t mode, uint8_t* dm) {
    if (mode != 0xffffffffu && mode != 0xfffffffeu && mode != 0) return 0;
    int w, h;
    platform().displaySize(w, h);
    uint16_t size = 220;
    std::memcpy(dm + 68, &size, 2);
    uint32_t bpp = 32, fw = uint32_t(w), fh = uint32_t(h), hz = uint32_t(platform().refreshRate()), fields = 0x5c0000;
    std::memcpy(dm + 72, &fields, 4);
    std::memcpy(dm + 168, &bpp, 4);
    std::memcpy(dm + 172, &fw, 4);
    std::memcpy(dm + 176, &fh, 4);
    std::memcpy(dm + 184, &hz, 4);
    return 1;
}

uint64_t getDC(uint64_t hwnd) { return hwnd ? hwnd | 1 : 0x50001; }
int32_t releaseDC(uint64_t, uint64_t) { return 1; }

int32_t choosePixelFormat(uint64_t, const void*) { return 1; }
uint32_t setPixelFormat(uint64_t, int32_t, const void*) { return 1; }
int32_t describePixelFormat(uint64_t, int32_t, uint32_t bytes, uint8_t* pfd) {
    if (pfd && bytes >= 40) {
        std::memset(pfd, 0, 40);
        uint16_t size = 40, ver = 1;
        uint32_t flags = 0x4 | 0x20 | 0x1;
        std::memcpy(pfd, &size, 2);
        std::memcpy(pfd + 2, &ver, 2);
        std::memcpy(pfd + 4, &flags, 4);
        pfd[9] = 32;
        pfd[23] = 24;
        pfd[24] = 8;
    }
    return 1;
}

uint32_t swapBuffers(uint64_t) {
    platform().swapBuffers();
    platform().frameHook();
    return 1;
}

uint32_t shellExecuteExA(uint8_t*) { return 0; }

}

void postWindowMessage(uint64_t hwnd, uint32_t msg, uint64_t wp, uint64_t lp) { post(hwnd, msg, wp, lp); }

Platform& platform() {
    if (!gPlatform) Runtime::get().fatal("no platform installed");
    return *gPlatform;
}

void setPlatform(Platform* p) { gPlatform = p; }

void registerUser32(Runtime& rt) {
    const char* u = "user32.dll";
    rt.def<systemParametersInfoA>(u, "SystemParametersInfoA");
    rt.def<getSystemMetrics>(u, "GetSystemMetrics");
    rt.def<adjustWindowRect>(u, "AdjustWindowRect");
    rt.def<loadIconA>(u, "LoadIconA");
    rt.def<loadCursorA>(u, "LoadCursorA");
    rt.def<setCursor>(u, "SetCursor");
    rt.def<registerClassExA>(u, "RegisterClassExA");
    rt.def<createWindowExA>(u, "CreateWindowExA");
    rt.def<destroyWindow>(u, "DestroyWindow");
    rt.def<showWindow>(u, "ShowWindow");
    rt.def<peekMessageA>(u, "PeekMessageA");
    rt.def<translateMessage>(u, "TranslateMessage");
    rt.def<dispatchMessageA>(u, "DispatchMessageA");
    rt.def<defWindowProcA>(u, "DefWindowProcA");
    rt.def<getMessageExtraInfo>(u, "GetMessageExtraInfo");
    rt.def<setCapture>(u, "SetCapture");
    rt.def<releaseCapture>(u, "ReleaseCapture");
    rt.def<setCursorPos>(u, "SetCursorPos");
    rt.def<getCursorPos>(u, "GetCursorPos");
    rt.def<getWindowRect>(u, "GetWindowRect");
    rt.def<moveWindow>(u, "MoveWindow");
    rt.def<setWindowTextA>(u, "SetWindowTextA");
    rt.def<getWindowLongA>(u, "GetWindowLongA");
    rt.def<setWindowLongA>(u, "SetWindowLongA");
    rt.def<getWindowPlacement>(u, "GetWindowPlacement");
    rt.def<setWindowPlacement>(u, "SetWindowPlacement");
    rt.def<isIconic>(u, "IsIconic");
    rt.def<monitorFromWindow>(u, "MonitorFromWindow");
    rt.def<getMonitorInfo>(u, "GetMonitorInfoW");
    rt.def<getMonitorInfo>(u, "GetMonitorInfoA");
    rt.def<enumDisplaySettingsW>(u, "EnumDisplaySettingsW");
    rt.def<getDC>(u, "GetDC");
    rt.def<releaseDC>(u, "ReleaseDC");
    const char* g = "gdi32.dll";
    rt.def<choosePixelFormat>(g, "ChoosePixelFormat");
    rt.def<setPixelFormat>(g, "SetPixelFormat");
    rt.def<describePixelFormat>(g, "DescribePixelFormat");
    rt.def<swapBuffers>(g, "SwapBuffers");
    rt.def<getStockObject>(g, "GetStockObject");
    rt.def<shellExecuteExA>("shell32.dll", "ShellExecuteExA");
}

}
