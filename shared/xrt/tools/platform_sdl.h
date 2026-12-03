#pragma once

#include <atomic>

#include "xrt/platform.h"

#include <cstdint>
#include <string>
#include <vector>

struct SDL_Window;

namespace xrt {

class SdlPlatform : public Platform {
public:
    std::atomic<bool> shotRequested{false};
    SdlPlatform();
    ~SdlPlatform() override;
    bool createWindow(const std::string& title, int width, int height) override;
    void setWindowTitle(const std::string& t) override;
    void showWindow(bool show) override;
    void windowSize(int& w, int& h) override;
    void displaySize(int& w, int& h) override;
    bool createGLContext() override;
    bool makeCurrent(bool current) override;
    void swapBuffers() override;
    void setSwapInterval(int i) override;
    void* glProc(const char* name) override;
    bool isGLES() const override { return false; }
    bool supportsBptc() const override { return false; }
    void pollEvents(std::vector<InputEvent>& out) override;
    bool audioOpen(int rate, int channels, int bits) override;
    void audioQueue(const void* data, size_t bytes) override;
    size_t audioQueuedBytes() override;
    void audioClose() override;
    PadState pad(int index) override;
    void setCursorVisible(bool v) override;

private:
    SDL_Window* window_ = nullptr;
    void* context_ = nullptr;
    void* audio_ = nullptr;
    void* gamepad_ = nullptr;
    uint64_t frame_ = 0;
    uint64_t fpsStart_ = 0;
    uint64_t fpsFrame_ = 0;
    std::vector<int> scriptState_;
    const unsigned char* (*glGetString_)(unsigned) = nullptr;
};

}
