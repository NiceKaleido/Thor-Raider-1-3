#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace xrt {

struct InputEvent {
    enum Type { Key, MouseMove, MouseButton, Quit, FocusGained, FocusLost, Resized } type;
    uint32_t vk = 0;
    uint32_t scan = 0;
    bool down = false;
    bool repeat = false;
    int x = 0;
    int y = 0;
    int button = 0;
};

struct PadState {
    bool connected = false;
    uint16_t buttons = 0;
    uint8_t leftTrigger = 0;
    uint8_t rightTrigger = 0;
    int16_t lx = 0, ly = 0, rx = 0, ry = 0;
};

class Platform {
public:
    virtual ~Platform() = default;
    virtual bool createWindow(const std::string& title, int width, int height) = 0;
    virtual void setWindowTitle(const std::string&) {}
    virtual void showWindow(bool) {}
    virtual void windowSize(int& w, int& h) = 0;
    virtual void displaySize(int& w, int& h) = 0;
    virtual int refreshRate() { return 60; }
    virtual bool createGLContext() = 0;
    virtual bool makeCurrent(bool current) = 0;
    virtual void swapBuffers() = 0;
    virtual void setSwapInterval(int) {}
    virtual void* glProc(const char* name) = 0;
    virtual bool isGLES() const = 0;
    virtual bool supportsBptc() const = 0;
    virtual void pollEvents(std::vector<InputEvent>& out) = 0;
    virtual bool audioOpen(int rate, int channels, int bits) = 0;
    virtual void audioQueue(const void* data, size_t bytes) = 0;
    virtual size_t audioQueuedBytes() = 0;
    virtual void audioClose() {}
    virtual PadState pad(int index) = 0;
    virtual void setCursorVisible(bool) {}
    virtual void frameHook() {}
};

Platform& platform();
void postWindowMessage(uint64_t hwnd, uint32_t msg, uint64_t wp, uint64_t lp);
void setPlatform(Platform* p);

}
