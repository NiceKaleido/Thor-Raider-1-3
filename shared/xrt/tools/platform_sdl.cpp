#include "platform_sdl.h"

#include <SDL3/SDL.h>

#include <cstdio>
#include <map>
#include <tuple>
#include <string>
#include <vector>

namespace xrt {

namespace {

struct KeyMap {
    uint32_t vk;
    uint32_t scan;
};

const std::map<int, KeyMap>& keyTable() {
    static const std::map<int, KeyMap> t = [] {
        std::map<int, KeyMap> m;
        static const uint8_t letterScan[26] = {0x1e, 0x30, 0x2e, 0x20, 0x12, 0x21, 0x22, 0x23, 0x17, 0x24, 0x25, 0x26, 0x32,
                                               0x31, 0x18, 0x19, 0x10, 0x13, 0x1f, 0x14, 0x16, 0x2f, 0x11, 0x2d, 0x15, 0x2c};
        for (int i = 0; i < 26; ++i) m[SDL_SCANCODE_A + i] = {uint32_t('A' + i), letterScan[i]};
        for (int i = 0; i < 9; ++i) m[SDL_SCANCODE_1 + i] = {uint32_t('1' + i), uint32_t(2 + i)};
        m[SDL_SCANCODE_0] = {'0', 0x0b};
        m[SDL_SCANCODE_RETURN] = {0x0d, 0x1c};
        m[SDL_SCANCODE_ESCAPE] = {0x1b, 0x01};
        m[SDL_SCANCODE_BACKSPACE] = {0x08, 0x0e};
        m[SDL_SCANCODE_TAB] = {0x09, 0x0f};
        m[SDL_SCANCODE_SPACE] = {0x20, 0x39};
        for (int i = 0; i < 12; ++i) m[SDL_SCANCODE_F1 + i] = {uint32_t(0x70 + i), uint32_t(i < 10 ? 0x3b + i : 0x57 + i - 10)};
        m[SDL_SCANCODE_RIGHT] = {0x27, 0x14d};
        m[SDL_SCANCODE_LEFT] = {0x25, 0x14b};
        m[SDL_SCANCODE_DOWN] = {0x28, 0x150};
        m[SDL_SCANCODE_UP] = {0x26, 0x148};
        m[SDL_SCANCODE_INSERT] = {0x2d, 0x152};
        m[SDL_SCANCODE_HOME] = {0x24, 0x147};
        m[SDL_SCANCODE_PAGEUP] = {0x21, 0x149};
        m[SDL_SCANCODE_DELETE] = {0x2e, 0x153};
        m[SDL_SCANCODE_END] = {0x23, 0x14f};
        m[SDL_SCANCODE_PAGEDOWN] = {0x22, 0x151};
        m[SDL_SCANCODE_LCTRL] = {0x11, 0x1d};
        m[SDL_SCANCODE_RCTRL] = {0x11, 0x11d};
        m[SDL_SCANCODE_LSHIFT] = {0x10, 0x2a};
        m[SDL_SCANCODE_RSHIFT] = {0x10, 0x36};
        m[SDL_SCANCODE_LALT] = {0x12, 0x38};
        m[SDL_SCANCODE_RALT] = {0x12, 0x138};
        m[SDL_SCANCODE_MINUS] = {0xbd, 0x0c};
        m[SDL_SCANCODE_EQUALS] = {0xbb, 0x0d};
        m[SDL_SCANCODE_PERIOD] = {0xbe, 0x34};
        m[SDL_SCANCODE_COMMA] = {0xbc, 0x33};
        m[SDL_SCANCODE_SLASH] = {0xbf, 0x35};
        m[SDL_SCANCODE_GRAVE] = {0xc0, 0x29};
        return m;
    }();
    return t;
}

}

SdlPlatform::SdlPlatform() {
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD)) fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
}

SdlPlatform::~SdlPlatform() { SDL_Quit(); }

bool SdlPlatform::createWindow(const std::string& title, int width, int height) {
    if (window_) return true;
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 2);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
    SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    window_ = SDL_CreateWindow(title.c_str(), width, height, SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIDDEN);
    if (!window_) fprintf(stderr, "SDL_CreateWindow: %s\n", SDL_GetError());
    return window_ != nullptr;
}

void SdlPlatform::setWindowTitle(const std::string& t) {
    if (window_) SDL_SetWindowTitle(window_, t.c_str());
}

void SdlPlatform::showWindow(bool show) {
    if (!window_) return;
    if (show) SDL_ShowWindow(window_);
    else SDL_HideWindow(window_);
}

void SdlPlatform::windowSize(int& w, int& h) {
    w = 1920;
    h = 1080;
    if (window_) SDL_GetWindowSizeInPixels(window_, &w, &h);
}

void SdlPlatform::displaySize(int& w, int& h) {
    w = 1920;
    h = 1080;
}

bool SdlPlatform::createGLContext() {
    if (!window_ && !createWindow("Tomb Raider", 1920, 1080)) return false;
    if (context_) return true;
    context_ = SDL_GL_CreateContext(window_);
    if (!context_) {
        fprintf(stderr, "SDL_GL_CreateContext: %s\n", SDL_GetError());
        return false;
    }
    fprintf(stderr, "xrt: GL context %s / %s\n", reinterpret_cast<const char*>(glGetString_ ? glGetString_(0x1f02) : nullptr),
            "core");
    return true;
}

bool SdlPlatform::makeCurrent(bool current) {
    if (!context_) return false;
    return SDL_GL_MakeCurrent(window_, current ? static_cast<SDL_GLContext>(context_) : nullptr);
}

void SdlPlatform::swapBuffers() {
    if (!window_) return;
    ++frame_;
    static const char* shots = getenv("XRT_SCREENSHOT_FRAMES");
    static const char* shotDir = getenv("XRT_SCREENSHOT_DIR");
    if (shots && shotDir) {
        std::string list = std::string(",") + shots + ",";
        if (list.find("," + std::to_string(frame_) + ",") != std::string::npos || shotRequested.exchange(false)) {
            int w, h;
            windowSize(w, h);
            std::vector<uint8_t> px(size_t(w) * size_t(h) * 3);
            auto readPixels = reinterpret_cast<void (*)(int, int, int, int, unsigned, unsigned, void*)>(glProc("glReadPixels"));
            auto bindFb = reinterpret_cast<void (*)(unsigned, unsigned)>(glProc("glBindFramebuffer"));
            auto pixelStore = reinterpret_cast<void (*)(unsigned, int)>(glProc("glPixelStorei"));
            bindFb(0x8ca8, 0);
            pixelStore(0x0d05, 1);
            readPixels(0, 0, w, h, 0x1907, 0x1401, px.data());
            std::string path = std::string(shotDir) + "/frame" + std::to_string(frame_) + ".ppm";
            if (FILE* f = fopen(path.c_str(), "wb")) {
                fprintf(f, "P6\n%d %d\n255\n", w, h);
                for (int y = h - 1; y >= 0; --y) fwrite(px.data() + size_t(y) * size_t(w) * 3, 1, size_t(w) * 3, f);
                fclose(f);
                fprintf(stderr, "xrt: screenshot %s\n", path.c_str());
            }
        }
    }
    SDL_GL_SwapWindow(window_);
    uint64_t now = SDL_GetTicks();
    if (!fpsStart_) fpsStart_ = now;
    if (now - fpsStart_ >= 5000) {
        fprintf(stderr, "xrt: frame %llu, %.1f fps\n", (unsigned long long)frame_, double(frame_ - fpsFrame_) * 1000.0 / double(now - fpsStart_));
        fpsStart_ = now;
        fpsFrame_ = frame_;
    }
}

void SdlPlatform::setSwapInterval(int i) { SDL_GL_SetSwapInterval(i); }

void* SdlPlatform::glProc(const char* name) { return reinterpret_cast<void*>(SDL_GL_GetProcAddress(name)); }

void SdlPlatform::pollEvents(std::vector<InputEvent>& out) {
    static const std::vector<std::tuple<uint64_t, uint32_t, uint64_t>> script = [] {
        std::vector<std::tuple<uint64_t, uint32_t, uint64_t>> v;
        if (const char* s = getenv("XRT_INPUT")) {
            std::string all = s;
            size_t pos = 0;
            while (pos < all.size()) {
                size_t comma = all.find(',', pos);
                std::string item = all.substr(pos, comma == std::string::npos ? std::string::npos : comma - pos);
                size_t colon = item.find(':');
                if (colon != std::string::npos) {
                    size_t colon2 = item.find(':', colon + 1);
                    uint64_t hold = colon2 == std::string::npos ? 120 : std::stoull(item.substr(colon2 + 1));
                    v.emplace_back(std::stoull(item.substr(0, colon)), uint32_t(std::stoul(item.substr(colon + 1, colon2 - colon - 1), nullptr, 16)), hold);
                }
                if (comma == std::string::npos) break;
                pos = comma + 1;
            }
        }
        return v;
    }();
    static const uint64_t t0 = SDL_GetTicks();
    uint64_t now = SDL_GetTicks() - t0;
    for (size_t i = 0; i < script.size(); ++i) {
        const auto& [f, vk, hold] = script[i];
        if (scriptState_.size() < script.size()) scriptState_.resize(script.size(), 0);
        bool press = scriptState_[i] == 0 && now >= f;
        bool release = scriptState_[i] == 1 && now >= f + hold;
        if (!press && !release) continue;
        scriptState_[i] = press ? 1 : 2;
        InputEvent ev{InputEvent::Key};
        ev.vk = vk;
        for (const auto& [sc, km] : keyTable())
            if (km.vk == vk) {
                ev.scan = km.scan;
                break;
            }
        ev.down = press;
        out.push_back(ev);
        if (press) fprintf(stderr, "xrt: script key %#x at %llu ms (frame %llu)\n", vk, (unsigned long long)now, (unsigned long long)frame_);
    }
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        switch (e.type) {
        case SDL_EVENT_QUIT: out.push_back({InputEvent::Quit}); break;
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP: {
            auto it = keyTable().find(int(e.key.scancode));
            if (it == keyTable().end()) break;
            InputEvent ev{InputEvent::Key};
            ev.vk = it->second.vk;
            ev.scan = it->second.scan;
            ev.down = e.type == SDL_EVENT_KEY_DOWN;
            ev.repeat = e.key.repeat;
            out.push_back(ev);
            break;
        }
        case SDL_EVENT_MOUSE_MOTION: {
            InputEvent ev{InputEvent::MouseMove};
            ev.x = int(e.motion.x);
            ev.y = int(e.motion.y);
            out.push_back(ev);
            break;
        }
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP: {
            InputEvent ev{InputEvent::MouseButton};
            ev.down = e.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
            ev.button = e.button.button == 1 ? 0 : e.button.button == 3 ? 1 : 2;
            ev.x = int(e.button.x);
            ev.y = int(e.button.y);
            out.push_back(ev);
            break;
        }
        case SDL_EVENT_WINDOW_FOCUS_GAINED: out.push_back({InputEvent::FocusGained}); break;
        case SDL_EVENT_WINDOW_FOCUS_LOST: out.push_back({InputEvent::FocusLost}); break;
        case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED: {
            InputEvent ev{InputEvent::Resized};
            ev.x = e.window.data1;
            ev.y = e.window.data2;
            out.push_back(ev);
            break;
        }
        case SDL_EVENT_GAMEPAD_ADDED:
            if (!gamepad_) gamepad_ = SDL_OpenGamepad(e.gdevice.which);
            break;
        case SDL_EVENT_GAMEPAD_REMOVED:
            if (gamepad_ && SDL_GetGamepadID(static_cast<SDL_Gamepad*>(gamepad_)) == e.gdevice.which) {
                SDL_CloseGamepad(static_cast<SDL_Gamepad*>(gamepad_));
                gamepad_ = nullptr;
            }
            break;
        default: break;
        }
    }
}

bool SdlPlatform::audioOpen(int rate, int channels, int bits) {
    if (audio_) return true;
    SDL_AudioSpec spec{bits == 8 ? SDL_AUDIO_U8 : SDL_AUDIO_S16LE, channels, rate};
    audio_ = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
    if (!audio_) {
        fprintf(stderr, "SDL audio: %s\n", SDL_GetError());
        return false;
    }
    // The harness is muted unless XRT_AUDIO=1: the stream still plays (the game paces itself on the queue),
    // just at zero gain, so test runs on the Mac stay silent.
    if (!getenv("XRT_AUDIO")) SDL_SetAudioStreamGain(static_cast<SDL_AudioStream*>(audio_), 0.0f);
    SDL_ResumeAudioStreamDevice(static_cast<SDL_AudioStream*>(audio_));
    return true;
}

void SdlPlatform::audioQueue(const void* data, size_t bytes) {
    if (audio_) SDL_PutAudioStreamData(static_cast<SDL_AudioStream*>(audio_), data, int(bytes));
}

size_t SdlPlatform::audioQueuedBytes() {
    if (!audio_) return 0;
    int q = SDL_GetAudioStreamQueued(static_cast<SDL_AudioStream*>(audio_));
    return q > 0 ? size_t(q) : 0;
}

void SdlPlatform::audioClose() {
    if (audio_) SDL_DestroyAudioStream(static_cast<SDL_AudioStream*>(audio_));
    audio_ = nullptr;
}

PadState SdlPlatform::pad(int index) {
    PadState p;
    auto* g = static_cast<SDL_Gamepad*>(gamepad_);
    if (index != 0 || !g) return p;
    p.connected = true;
    struct B {
        SDL_GamepadButton b;
        uint16_t x;
    };
    static const B map[] = {{SDL_GAMEPAD_BUTTON_DPAD_UP, 0x1},        {SDL_GAMEPAD_BUTTON_DPAD_DOWN, 0x2},
                            {SDL_GAMEPAD_BUTTON_DPAD_LEFT, 0x4},      {SDL_GAMEPAD_BUTTON_DPAD_RIGHT, 0x8},
                            {SDL_GAMEPAD_BUTTON_START, 0x10},         {SDL_GAMEPAD_BUTTON_BACK, 0x20},
                            {SDL_GAMEPAD_BUTTON_LEFT_STICK, 0x40},    {SDL_GAMEPAD_BUTTON_RIGHT_STICK, 0x80},
                            {SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, 0x100}, {SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, 0x200},
                            {SDL_GAMEPAD_BUTTON_SOUTH, 0x1000},       {SDL_GAMEPAD_BUTTON_EAST, 0x2000},
                            {SDL_GAMEPAD_BUTTON_WEST, 0x4000},        {SDL_GAMEPAD_BUTTON_NORTH, 0x8000}};
    for (const auto& m : map)
        if (SDL_GetGamepadButton(g, m.b)) p.buttons |= m.x;
    auto trig = [&](SDL_GamepadAxis a) { return uint8_t(std::max(0, int(SDL_GetGamepadAxis(g, a))) * 255 / 32767); };
    auto inv = [](int16_t v) { return int16_t(v == -32768 ? 32767 : -v); };
    p.leftTrigger = trig(SDL_GAMEPAD_AXIS_LEFT_TRIGGER);
    p.rightTrigger = trig(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER);
    p.lx = SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_LEFTX);
    p.ly = inv(SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_LEFTY));
    p.rx = SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_RIGHTX);
    p.ry = inv(SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_RIGHTY));
    return p;
}

void SdlPlatform::setCursorVisible(bool v) {
    if (v) SDL_ShowCursor();
    else SDL_HideCursor();
}

}
