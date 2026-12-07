#include "xrt/runtime.h"
#include "game_state.h"
#include "classic_model.h"
#include "xrt/win32.h"
#include "platform_sdl.h"

#include <climits>
#include <cstdio>
#include <filesystem>
#include <chrono>
#include <string>
#include <thread>

using namespace xrt;
namespace fs = std::filesystem;

static xrt::SdlPlatform& sdlShot() {
    static xrt::SdlPlatform p;
    return p;
}

int main(int argc, char** argv) {
    std::string root, data, cache;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
        if (a == "--data") data = next();
        else if (a == "--cache") cache = next();
        else if (a == "--args") win32::commandLineArgs() = next();
        else root = a;
    }
    if (root.empty()) {
        fprintf(stderr, "usage: thor-host [--data DIR] [--cache DIR] <install dir>\n");
        return 2;
    }
    root = fs::absolute(root).lexically_normal().string();
    if (!root.empty() && root.back() == '/') root.pop_back();
    if (data.empty()) data = fs::absolute("thor-data").string();
    if (cache.empty()) cache = fs::absolute("thor-cache").string();
    fs::create_directories(data);
    fs::create_directories(cache);

    Runtime& rt = Runtime::get();
    registerKernel32(rt);
    registerStubs(rt);
    registerSteam(rt);
    registerUser32(rt);
    registerOpenGL(rt);
    registerWinmm(rt);
    SdlPlatform& sdl = sdlShot();
    setPlatform(&sdl);
    rt.installCrashHandler();
    win32::paths().root = root;
    win32::paths().writable = data;
    TranslationOptions to;
    to.cacheDir = cache;
    to.hookRvas = thor::hudHookRvas();
    if (const char* extra = getenv("XRT_HOOK_EXTRA")) {
        std::string e = extra;
        size_t pos = 0;
        while (pos < e.size()) {
            size_t sep = e.find(',', pos);
            std::string item = e.substr(pos, sep == std::string::npos ? std::string::npos : sep - pos);
            pos = sep == std::string::npos ? e.size() : sep + 1;
            size_t c = item.find(':');
            to.hookRvas[item.substr(0, c)].insert(uint32_t(std::stoul(item.substr(c + 1), nullptr, 16)));
        }
    }
    thor::trackGameFiles();
    to.progress = [](const std::string& m, double p) { fprintf(stderr, "\rxrt: translating %s %3.0f%%", m.c_str(), p * 100); if (p >= 1) fprintf(stderr, "\n"); };
    rt.setTranslationOptions(to);
    rt.setSearchRoot(root);

    std::string err;
    Module* exe = rt.loadModule(root + "/tomb123.exe", &err);
    if (!exe) {
        fprintf(stderr, "load failed: %s\n", err.c_str());
        return 1;
    }
    if (const char* probe = getenv("XRT_PROBE")) {
        std::string spec = probe;
        std::thread([spec] {
            Runtime& r = Runtime::get();
            for (;;) {
                std::this_thread::sleep_for(std::chrono::seconds(2));
                std::string line = "probe:";
                size_t pos = 0;
                while (pos < spec.size()) {
                    size_t comma = spec.find(',', pos);
                    std::string item = spec.substr(pos, comma == std::string::npos ? std::string::npos : comma - pos);
                    pos = comma == std::string::npos ? spec.size() : comma + 1;
                    size_t plus = item.find('+'), colon = item.find(':');
                    if (plus == std::string::npos || colon == std::string::npos) continue;
                    Module* m = r.moduleByName(item.substr(0, plus));
                    if (!m) continue;
                    uint64_t a = m->base + std::stoull(item.substr(plus + 1, colon - plus - 1), nullptr, 16);
                    std::string t = item.substr(colon + 1);
                    long long v = 0;
                    if (t.rfind("p16@", 0) == 0) {
                        uint64_t ptr = *reinterpret_cast<uint64_t*>(a);
                        v = ptr ? *reinterpret_cast<int16_t*>(ptr + std::stoull(t.substr(4), nullptr, 16)) : -99999;
                    } else {
                        v = t == "i16" ? *reinterpret_cast<int16_t*>(a) : t == "i32" ? *reinterpret_cast<int32_t*>(a) : (long long)*reinterpret_cast<uint64_t*>(a);
                    }
                    line += " " + item + "=" + std::to_string(v);
                }
                fprintf(stderr, "%s\n", line.c_str());
            }
        }).detach();
    }
    if (const char* use = getenv("XRT_TEST_USE")) {
        std::string spec = use;
        std::thread([spec] {
            size_t pos = 0;
            int elapsed = 0;
            while (pos < spec.size()) {
                size_t sep = spec.find(',', pos);
                std::string item = spec.substr(pos, sep == std::string::npos ? std::string::npos : sep - pos);
                pos = sep == std::string::npos ? spec.size() : sep + 1;
                size_t colon = item.find(':');
                int at = std::stoi(item.substr(0, colon));
                std::string what = item.substr(colon + 1);
                std::this_thread::sleep_for(std::chrono::seconds(at - elapsed));
                elapsed = at;
                if (what[0] == 'p') { sdlShot().shotRequested = true; continue; }
                if (what[0] == 'h') { thor::setGameHudHidden(what[1] == '1'); continue; }
                if (what[0] == 'H') thor::queueHolster();
                if (what[0] == 'S') { thor::queueQuickSave(std::stoi(what.substr(1))); continue; }
                if (what[0] == 'P') {
                    int game = xrt::currentGame();
                    thor::MapState ms = thor::readMapState();
                    thor::LevelMapImage img;
                    std::string lvl = thor::currentLevelFile(game);
                    if (!lvl.empty() && thor::renderLevelMap(xrt::win32::paths().root + "/" + lvl, game, ms.x, ms.y, ms.z, what.size() > 1 && what[1] == 'i', img)) {
                        if (FILE* f = fopen(what.size() > 2 ? what.substr(2).c_str() : "/tmp/map.ppm", "wb")) {
                            fprintf(f, "P6\n%d %d\n255\n", img.width, img.height);
                            for (uint32_t c : img.rgba) {
                                float a = float(c >> 24) / 255.0f;
                                const uint8_t paper[3] = {0xd9, 0xc4, 0x9a};
                                for (int k = 0; k < 3; ++k) {
                                    float v = float((c >> (16 - 8 * k)) & 0xff) * a + float(paper[k]) * (1 - a);
                                    fputc(int(v), f);
                                }
                            }
                            fclose(f);
                        }
                        fprintf(stderr, "test: map %dx%d tile %.1f lara %d,%d,%d\n", img.width, img.height, img.tile, ms.x, ms.y, ms.z);
                    }
                    continue;
                }
                if (what[0] == 'K') {
                    // K<module>@<rva>: make the function return immediately (needs XRT_HOOK_EXTRA for that RVA).
                    size_t c = what.find('@');
                    Runtime::get().setHook(what.substr(1, c - 1), uint32_t(std::stoul(what.substr(c + 1), nullptr, 16)),
                                           [](xlate::CpuState* st) { st->gpr[xlate::RSP] += 8; });
                    continue;
                }
                if (what[0] == 'O') { thor::queuePhotoMode(what.size() < 2 || what[1] != '0'); continue; }
                if (what[0] == 'V') { size_t e = what.find('='); thor::queuePhotoSet(std::stoi(what.substr(1, e - 1)), std::stoi(what.substr(e + 1))); continue; }
                if (what[0] == 'Z') {
                    for (const auto& o : thor::readPhotoOptions())
                        fprintf(stderr, "test: photo option %d text=%#x type=%d value=%d step=%d range=%d..%d\n", o.index, o.textId, o.type, o.value, o.step, o.min, o.max);
                    continue;
                }
                if (what[0] == 'Y') { fprintf(stderr, "test: photo active=%d\n", int(thor::photoModeActive())); continue; }
                if (what[0] == 'R') {
                    for (const auto& l : thor::debugItems()) fprintf(stderr, "test: raw %s\n", l.c_str());
                    continue;
                }
                if (what[0] == 'I') {
                    for (const auto& mi : thor::readMapItems()) fprintf(stderr, "test: item kind=%d %s state=%d room=%d at %d,%d,%d\n", mi.kind, mi.name.c_str(), mi.state, mi.room, mi.x, mi.y, mi.z);
                    continue;
                }
                if (what[0] == 'G') {
                    thor::MapState ms = thor::readMapState();
                    if (FILE* f = fopen(what.substr(1).c_str(), "w")) {
                        fprintf(f, "lara %d %d %d %d %d\n", ms.x, ms.y, ms.z, ms.yaw, ms.room);
                        for (int r = 0; r < ms.roomCount; ++r) {
                            std::vector<int> v = thor::readRoom(r);
                            fprintf(f, "room %d", r);
                            for (int x : v) fprintf(f, " %d", x);
                            fprintf(f, "\n");
                        }
                        fclose(f);
                    }
                    continue;
                }
                if (what[0] == 'M') {
                    thor::MapState ms = thor::readMapState();
                    fprintf(stderr, "test: map valid=%d level=%d pos=%d,%d,%d yaw=%d room=%d/%d\n", ms.valid, ms.level, ms.x, ms.y, ms.z, ms.yaw, ms.room, ms.roomCount);
                    std::vector<int> r = thor::readRoom(ms.room);
                    if (r.size() >= 5) {
                        int walls = 0, open = 0;
                        for (size_t i = 5; i < r.size(); ++i) (r[i] == INT32_MIN ? walls : open)++;
                        fprintf(stderr, "test: room at %d,%d,%d size %dx%d open=%d walls=%d first=%d\n", r[0], r[1], r[2], r[3], r[4], open, walls, r.size() > 5 + size_t(r[4]) ? r[5 + r[4] + 1] : 0);
                        bool inside = ms.x >= r[0] && ms.x < r[0] + r[3] * 1024 && ms.z >= r[2] && ms.z < r[2] + r[4] * 1024;
                        fprintf(stderr, "test: lara inside room bounds: %d\n", inside);
                    }
                    continue;
                }
                if (what[0] == 'B') {
                    for (const auto& sl : thor::readSaveSlots(std::stoi(what.substr(1))))
                        if (sl.used) fprintf(stderr, "test: slot %d #%d level %d '%s' timer %d\n", sl.slot, sl.number, sl.level, sl.levelName.c_str(), sl.timer);
                    continue;
                }
                if (what[0] == 'C') { thor::setLoadCode(int(std::stoul(what.substr(1), nullptr, 16))); continue; }
                if (what[0] == 'T') { thor::queueTitleLoad(std::stoi(what.substr(1))); continue; }
                if (what[0] == 'L') { thor::queueQuickLoad(std::stoi(what.substr(1))); continue; }
                if (what[0] == 'w') {
                    size_t c = what.find('@'), e = what.find('=');
                    xrt::Module* m = Runtime::get().moduleByName(what.substr(1, c - 1));
                    if (m) *reinterpret_cast<int16_t*>(m->base + std::stoul(what.substr(c + 1, e - c - 1), nullptr, 16)) = int16_t(std::stoi(what.substr(e + 1)));
                    continue;
                }
                if (what[0] == 'X') {
                    size_t c = what.find('@'), plus = what.find('+'), x = what.find('^');
                    xrt::Module* m = Runtime::get().moduleByName(what.substr(1, c - 1));
                    uint64_t host = m ? *reinterpret_cast<uint64_t*>(m->base + std::stoul(what.substr(c + 1, plus - c - 1), nullptr, 16)) : 0;
                    if (host) {
                        auto* b = reinterpret_cast<uint8_t*>(host + std::stoul(what.substr(plus + 1, x - plus - 1), nullptr, 16));
                        fprintf(stderr, "test: byte %02x -> ", *b);
                        *b ^= uint8_t(std::stoul(what.substr(x + 1), nullptr, 16));
                        fprintf(stderr, "%02x\n", *b);
                    }
                    continue;
                }
                if (what[0] == 'W') {
                    size_t c = what.find('@'), e = what.find('=');
                    xrt::Module* m = Runtime::get().moduleByName(what.substr(1, c - 1));
                    uint64_t item = m ? *reinterpret_cast<uint64_t*>(m->base + std::stoul(what.substr(c + 1, e - c - 1), nullptr, 16)) : 0;
                    if (item) *reinterpret_cast<int16_t*>(item + 0x26) = int16_t(std::stoi(what.substr(e + 1)));
                    continue;
                }
                if (what[0] == 'k') {
                    size_t c = what.find('@');
                    static xrt::HostFn pop = [](xrt::CpuState* st) { st->gpr[xlate::RSP] += 8; };
                    bool ok = Runtime::get().setHook(what.substr(1, c - 1), uint32_t(std::stoul(what.substr(c + 1), nullptr, 16)), pop);
                    fprintf(stderr, "test: hide %s %s\n", what.c_str(), ok ? "ok" : "FAILED");
                    continue;
                }
                if (what[0] == 's') thor::queueSound(std::stoi(what.substr(1)));
                else if (what[0] == 'u') thor::queueUseItem(std::stoi(what.substr(1)));
                thor::LaraStatus st = thor::readLaraStatus();
                fprintf(stderr, "test: %s game=%d hp=%d gun=%d\n", what.c_str(), st.game, st.health, st.gunType);
                for (const auto& it : thor::readInventory())
                    fprintf(stderr, "test: inv ring=%d obj=%d qty=%d %s %s\n", it.ring, it.object, it.qty, it.name.c_str(), it.model.c_str());
            }
        }).detach();
    }
    if (const char* dump = getenv("XRT_DUMP")) {
        std::string spec = dump;
        std::thread([spec] {
            size_t colon = spec.find(':');
            std::string dir = spec.substr(colon + 1);
            std::string times = spec.substr(0, colon);
            size_t pos = 0;
            int elapsed = 0;
            while (pos < times.size()) {
                size_t sep = times.find('/', pos);
                int at = std::stoi(times.substr(pos, sep == std::string::npos ? std::string::npos : sep - pos));
                pos = sep == std::string::npos ? times.size() : sep + 1;
                std::this_thread::sleep_for(std::chrono::seconds(at - elapsed));
                elapsed = at;
                for (const auto& m : Runtime::get().modules()) {
                    if (!m->image) continue;
                    std::string file = dir + "/" + m->name + "." + std::to_string(at) + ".bin";
                    if (FILE* f = fopen(file.c_str(), "wb")) {
                        fwrite(reinterpret_cast<const void*>(m->base), 1, m->image->size(), f);
                        fclose(f);
                    }
                }
                fprintf(stderr, "dump: %d\n", at);
            }
        }).detach();
    }
    uint64_t rc = rt.startProcess(*exe);
    fprintf(stderr, "entry returned %llu\n", (unsigned long long)rc);
    return int(rc);
}
