#pragma once

#include "xrt/platform.h"

#include <EGL/egl.h>
#include <aaudio/AAudio.h>
#include <android/native_window.h>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <vector>

namespace thor {

class AndroidPlatform : public xrt::Platform {
    std::mutex captureMu_;
    std::atomic<int> captureCountdown_{0};
    std::vector<uint32_t> capture_;
    int captureW_ = 0, captureH_ = 0;
    bool captureReady_ = false;
    void captureFrame();
    void drawVignette(float strength);
    unsigned vignetteProgram_ = 0, vignetteVao_ = 0;
    int vignetteStrengthLoc_ = -1, vignetteAspectLoc_ = -1;

public:
    void setWindow(ANativeWindow* w);
    void pushEvent(const xrt::InputEvent& e);
    void setPad(const xrt::PadState& p);
    // Upper-screen screenshot: request, then poll takeCapture() for the image (ARGB, top row first).
    void requestCapture();
    bool takeCapture(std::vector<uint32_t>& argb, int& w, int& h);
    void setDriverMode(int mode) { driverMode_ = mode; }
    void setFpsLimit(int fps) { fps_ = fps; }

    bool createWindow(const std::string&, int, int) override { return true; }
    void windowSize(int& w, int& h) override;
    void displaySize(int& w, int& h) override;
    int refreshRate() override { return 60; }
    bool createGLContext() override;
    bool makeCurrent(bool current) override;
    void swapBuffers() override;
    void setSwapInterval(int i) override;
    void* glProc(const char* name) override;
    bool isGLES() const override { return true; }
    bool supportsBptc() const override { return bptc_; }
    void pollEvents(std::vector<xrt::InputEvent>& out) override;
    bool audioOpen(int rate, int channels, int bits) override;
    void audioQueue(const void* data, size_t bytes) override;
    size_t audioQueuedBytes() override;
    void audioClose() override;
    xrt::PadState pad(int index) override;

    std::string glInfo() const { return glInfo_; }
    void recreateSurfaceIfNeeded();

private:
    static aaudio_data_callback_result_t audioCallback(AAudioStream*, void* user, void* data, int32_t frames);
    static void audioError(AAudioStream*, void* user, aaudio_result_t error);
    bool openStream();
    void reopenStream();

    std::mutex windowMu_;
    std::condition_variable windowCv_;
    ANativeWindow* window_ = nullptr;
    bool windowChanged_ = false;
    EGLDisplay display_ = EGL_NO_DISPLAY;
    EGLSurface surface_ = EGL_NO_SURFACE;
    EGLContext context_ = EGL_NO_CONTEXT;
    EGLConfig config_ = nullptr;
    bool bptc_ = false;
    int driverMode_ = 0;
    std::atomic<int> fps_{60};
    int appliedFps_ = -1;
    int64_t nextFrameNs_ = 0;
    std::string glInfo_;
    void* gles_ = nullptr;

    std::mutex eventMu_;
    std::deque<xrt::InputEvent> events_;
    std::mutex padMu_;
    xrt::PadState pad_;
    uint16_t latched_ = 0;

    std::mutex audioMu_;
    std::vector<uint8_t> ring_;
    size_t ringRead_ = 0, ringFill_ = 0;
    int frameBytes_ = 4;
    AAudioStream* stream_ = nullptr;
    std::mutex streamMu_;
    std::atomic<bool> reopening_{false};
    int rate_ = 0;
    int channels_ = 0;
};

AndroidPlatform& androidPlatform();

}
