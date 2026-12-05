#include "game_state.h"

#include "xrt/runtime.h"
#include "xrt/win32.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <climits>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>

namespace thor {

namespace {

struct Profile {
    const char* module;
    uint32_t lara;
    int ammoSlots[9];
    bool hasSprint;
    uint32_t mainList, mainCount, mainQty;
    uint32_t keysList, keysCount, keysQty;
    uint32_t names;
    uint32_t useItem;
    uint32_t sound;
    uint32_t frameHook;
    std::vector<uint32_t> hud;
    uint32_t ammo, ammoText, textCount;
    uint32_t hostPtr;
    uint32_t stats;
    uint32_t buildSave, saveGame, slotGlobal, loadFlag, controlPhase;
    uint32_t saveBase, levelNames;
    uint32_t rooms, roomCount;
    uint32_t chosen;
    uint32_t ringControl;
    int passport;
};

constexpr uint32_t kRoomSize = 0xa8;
constexpr uint32_t kSectorSize = 12;
constexpr uint32_t kItemRoom = 0x1c;
constexpr uint32_t kItemPos = 0x58;
constexpr uint32_t kItemYaw = 0x66;
constexpr uint32_t kItemFlags = 0x1e4;

constexpr int kSlotsPerGame = 32;
constexpr size_t kSlotSize = 0x6800;
constexpr size_t kSaveHeader = 0x2004;

constexpr uint32_t kHostGraphics = 0x854;

constexpr uint32_t kGunType = 0x04;
constexpr uint32_t kAir = 0x16;
constexpr uint32_t kSprint = 0x34;
constexpr uint32_t kLaraItem = 0x1b0;
constexpr uint32_t kHitPoints = 0x26;
constexpr int kRingCapacity = 23;

const Profile kProfiles[4] = {
    {},
    {"tomb1.dll", 0x33e8e0, {-1, 0x140, 0x148, 0x150, 0x158, -1, -1, -1, -1}, false,
     0x11bd10, 0x105abc, 0x11bdc8, 0x11c590, 0x120d44, 0x11bfe0, 0xc7ea0, 0x2a620, 0x88480, 0x6ff60, {0x70ba0, 0x71300}, 0x1b5c0, 0x120d10, 0x12664c, 0x420d70, 0x4f4bd0, 0x3c3c0, 0x1aac0, 0x120d94, 0x120d90, 0x8cf0, 0x4f45c0, 0x2c58b8, 0x420d68, 0x420c30, 0x106b28, 0x1b7b0, 0x47},
    {"tomb2.dll", 0x37ca00, {-1, 0x140, 0x148, 0x150, 0x158, 0x178, 0x168, 0x160, -1}, false,
     0x15a5f0, 0x13fedc, 0x15a6a8, 0x15a8f0, 0x15f254, 0x15a8c0, 0xfb2a0, 0x54420, 0xa6dd0, 0xa11c0, {0xa1e00, 0xa2560}, 0x365f0, 0x15f220, 0x16512c, 0x434eb0, 0x532d2c, 0x67f00, 0x26720, 0x15f2ac, 0x15f2a8, 0xc7d0, 0x532720, 0x303a50, 0x45eee0, 0x434d30, 0x13ff14, 0x36910, 0x78},
    {"tomb3.dll", 0x3d6920, {-1, 0x140, 0x148, 0x150, 0x158, 0x178, 0x168, 0x170, 0x160}, true,
     0x1b3930, 0x1933f8, 0x1b39e8, 0x1b3c30, 0x1b888c, 0x1b3c00, 0x14b650, 0x77970, 0xf2ad0, 0xee1b0, {0xeedf0, 0xef750, 0xeff10, 0xefc50}, 0x49fe0, 0x1b8858, 0x1be90c, 0x496c58, 0x594e28, 0xa3ec0, 0x3e540, 0x1b88e4, 0x1b88e0, 0x21390, 0x594580, 0x35d9b0, 0x496d00, 0x495e30, 0x194d98, 0x4ac70, 0x91},
};

template <typename T> T peek(uint64_t a) {
    T v;
    std::memcpy(&v, reinterpret_cast<const void*>(a), sizeof v);
    return v;
}

enum class CommandKind { Use, Sound, Holster, QuickSave, Choose };

struct Command {
    int game;
    CommandKind kind;
    int value;
    std::chrono::steady_clock::time_point at = std::chrono::steady_clock::now();
};

constexpr auto kCommandTtl = std::chrono::milliseconds(1500);

constexpr uint32_t kGunStatus = 0x02;
constexpr int16_t kGunReady = 4;
constexpr int16_t kGunUndraw = 3;

std::mutex gMu;
std::deque<Command> gQueue;
std::atomic<bool> gHidden{false};
xrt::HostFn gOriginal[4][8] = {};
std::atomic<int> gPendingTitleLoad{-1};
std::atomic<int> gPendingLoad{-1};
int gChosenObject = -1;
std::chrono::steady_clock::time_point gChosenAt;
constexpr auto kChosenTtl = std::chrono::seconds(2);
std::atomic<int> gLoadCode{1};
uint64_t gInstalledBase[4] = {};
std::mutex gFilesMu;
std::vector<std::string> gItemFiles[4];
std::string gLevelFile[4];

void popReturn(xrt::CpuState* s) { s->gpr[xlate::RSP] += 8; }

void drainCommands(int game) {
    std::deque<Command> todo;
    {
        std::lock_guard g(gMu);
        todo.swap(gQueue);
    }
    xrt::Runtime& rt = xrt::Runtime::get();
    const Profile& p = kProfiles[game];
    xrt::Module* m = rt.moduleByName(p.module);
    if (!m) return;
    auto now = std::chrono::steady_clock::now();
    if (gChosenObject >= 0 && now - gChosenAt > kChosenTtl) {
        auto* chosen = reinterpret_cast<int16_t*>(m->base + p.chosen);
        if (*chosen == gChosenObject) *chosen = -1;
        gChosenObject = -1;
    }
    for (const Command& c : todo) {
        if (c.game != game || now - c.at > kCommandTtl) continue;
        switch (c.kind) {
        case CommandKind::Sound: rt.callGuest(m->base + p.sound, {uint64_t(c.value), 0, 2}); break;
        case CommandKind::Use: rt.callGuest(m->base + p.useItem, {uint64_t(uint16_t(c.value))}); break;
        case CommandKind::Choose:
            *reinterpret_cast<int16_t*>(m->base + p.chosen) = int16_t(c.value);
            gChosenObject = c.value;
            gChosenAt = now;
            break;
        case CommandKind::QuickSave:
            rt.callGuest(m->base + p.buildSave, {0});
            rt.callGuest(m->base + p.saveGame, {uint64_t(c.value)});
            break;
        case CommandKind::Holster: {
            auto* status = reinterpret_cast<int16_t*>(m->base + p.lara + kGunStatus);
            if (*status == kGunReady) *status = kGunUndraw;
            break;
        }
        }
    }
}

template <int G, int I> void hudHook(xrt::CpuState* s) {
    if (I == 0) {
        drainCommands(G);
        gOriginal[G][I](s);
        return;
    }
    if (gHidden) popReturn(s);
    else gOriginal[G][I](s);
}

template <int G> void ammoHook(xrt::CpuState* s) {
    if (!gHidden) {
        gOriginal[G][5](s);
        return;
    }
    const Profile& p = kProfiles[G];
    xrt::Module* m = xrt::Runtime::get().moduleByName(p.module);
    auto* text = reinterpret_cast<uint64_t*>(m->base + p.ammoText);
    if (*text) {
        auto* flags = reinterpret_cast<uint32_t*>(*text);
        if (*flags & 1) {
            *flags &= ~1u;
            --*reinterpret_cast<int16_t*>(m->base + p.textCount);
        }
        *text = 0;
    }
    s->gpr[xlate::RAX] = 0;
    popReturn(s);
}

template <int G> void controlHook(xrt::CpuState* s) {
    int slot = gPendingLoad.exchange(-1);
    if (slot < 0) {
        gOriginal[G][6](s);
        static const bool trace = getenv("XRT_TRACE_CONTROL") != nullptr;
        if (trace && s->gpr[xlate::RAX]) {
            const Profile& p = kProfiles[G];
            xrt::Module* m = xrt::Runtime::get().moduleByName(p.module);
            fprintf(stderr, "control: returned %#llx loadflag=%d slot=%d\n", (unsigned long long)s->gpr[xlate::RAX],
                    *reinterpret_cast<int32_t*>(m->base + p.loadFlag), *reinterpret_cast<int32_t*>(m->base + p.slotGlobal));
        }
        return;
    }
    const Profile& p = kProfiles[G];
    xrt::Module* m = xrt::Runtime::get().moduleByName(p.module);
    *reinterpret_cast<int32_t*>(m->base + p.loadFlag) = 0;
    *reinterpret_cast<int32_t*>(m->base + p.slotGlobal) = slot;
    s->gpr[xlate::RAX] = uint64_t(gLoadCode.load());
    popReturn(s);
}

template <int G> void ringHook(xrt::CpuState* s) {
    int slot = gPendingTitleLoad.exchange(-1);
    if (slot < 0) {
        gOriginal[G][7](s);
        return;
    }
    const Profile& p = kProfiles[G];
    xrt::Module* m = xrt::Runtime::get().moduleByName(p.module);
    *reinterpret_cast<int16_t*>(m->base + p.chosen) = int16_t(p.passport);
    *reinterpret_cast<int32_t*>(m->base + p.loadFlag) = 0;
    *reinterpret_cast<int32_t*>(m->base + p.slotGlobal) = slot;
    s->gpr[xlate::RAX] = 1;
    popReturn(s);
}

template <int G> xrt::HostFn hookFor(int i) {
    switch (i) {
    case 0: return &hudHook<G, 0>;
    case 1: return &hudHook<G, 1>;
    case 2: return &hudHook<G, 2>;
    case 3: return &hudHook<G, 3>;
    case 4: return &hudHook<G, 4>;
    case 6: return &controlHook<G>;
    case 7: return &ringHook<G>;
    default: return &ammoHook<G>;
    }
}

xrt::HostFn hookFn(int game, int i) {
    switch (game) {
    case 1: return hookFor<1>(i);
    case 2: return hookFor<2>(i);
    default: return hookFor<3>(i);
    }
}

void installHooks() {
    xrt::Runtime& rt = xrt::Runtime::get();
    for (int g = 1; g <= 3; ++g) {
        const Profile& p = kProfiles[g];
        xrt::Module* m = rt.moduleByName(p.module);
        if (!m || gInstalledBase[g] == m->base) continue;
        std::vector<std::pair<int, uint32_t>> rvas = {{0, p.frameHook}, {5, p.ammo}};
        if (p.controlPhase) rvas.push_back({6, p.controlPhase});
        if (p.ringControl) rvas.push_back({7, p.ringControl});
        for (size_t i = 0; i < p.hud.size(); ++i) rvas.push_back({int(i) + 1, p.hud[i]});
        bool ok = true;
        for (auto [slot, rva] : rvas) {
            xrt::HostFn orig = rt.lookup(m->base + rva);
            if (!orig) {
                ok = false;
                break;
            }
            gOriginal[g][slot] = orig;
        }
        if (!ok) continue;
        for (auto [slot, rva] : rvas) rt.setHook(p.module, rva, hookFn(g, slot));
        gInstalledBase[g] = m->base;
    }
}

std::string upper(std::string s) {
    for (char& c : s) c = char(std::toupper(uint8_t(c)));
    return s;
}

std::string objectName(const Profile& p, uint64_t base, int object) {
    if (object < 0 || object > 512) return {};
    uint64_t ptr = peek<uint64_t>(base + p.names + uint64_t(object) * 8);
    if (!ptr) return {};
    const char* c = reinterpret_cast<const char*>(ptr);
    return std::string(c, strnlen(c, 64));
}

std::string modelFor(int game, const std::string& name) {
    if (name.empty()) return {};
    std::lock_guard g(gFilesMu);
    const auto& files = gItemFiles[game];
    for (auto it = files.rbegin(); it != files.rend(); ++it)
        if (*it == name) return std::to_string(game) + "/ITEM/" + *it + ".TRM";
    std::string prefix = name + "_";
    for (auto it = files.rbegin(); it != files.rend(); ++it)
        if (it->rfind(prefix, 0) == 0) return std::to_string(game) + "/ITEM/" + *it + ".TRM";
    return {};
}

}

std::map<std::string, std::set<uint32_t>> hudHookRvas() {
    std::map<std::string, std::set<uint32_t>> out;
    for (int g = 1; g <= 3; ++g) {
        auto& s = out[kProfiles[g].module];
        s.insert(kProfiles[g].frameHook);
        s.insert(kProfiles[g].ammo);
        if (kProfiles[g].controlPhase) s.insert(kProfiles[g].controlPhase);
        if (kProfiles[g].ringControl) s.insert(kProfiles[g].ringControl);
        s.insert(kProfiles[g].hud.begin(), kProfiles[g].hud.end());
    }
    return out;
}

void setGameHudHidden(bool hidden) {
    gHidden = hidden;
    installHooks();
}

void trackGameFiles() {
    xrt::win32::onFileOpened() = [](const std::string& win) {
        std::string u = upper(win);
        for (char& c : u)
            if (c == '/') c = '\\';
        if (u.size() > 11 && u[1] == '\\' && u.compare(2, 5, "DATA\\") == 0 && u.find("TITLE") == std::string::npos &&
            (u.compare(u.size() - 4, 4, ".PHD") == 0 || u.compare(u.size() - 4, 4, ".TR2") == 0)) {
            int game = u[0] - '0';
            if (game >= 1 && game <= 3) {
                std::string rel = win;
                for (char& c : rel)
                    if (c == '\\') c = '/';
                std::lock_guard g(gFilesMu);
                gLevelFile[game] = rel;
            }
            return;
        }
        if (u.size() < 12 || u[1] != '\\' || u.compare(2, 5, "ITEM\\") != 0) return;
        int game = u[0] - '0';
        if (game < 1 || game > 3 || u.size() < 4 || u.compare(u.size() - 4, 4, ".TRM") != 0) return;
        std::string name = u.substr(7, u.size() - 11);
        std::lock_guard g(gFilesMu);
        auto& files = gItemFiles[game];
        files.erase(std::remove(files.begin(), files.end(), name), files.end());
        files.push_back(name);
        if (files.size() > 600) files.erase(files.begin(), files.begin() + 100);
    };
}

std::string currentLevelFile(int game) {
    if (game < 1 || game > 3) return {};
    std::lock_guard g(gFilesMu);
    return gLevelFile[game];
}

void queueUseItem(int object) {
    int game = xrt::currentGame();
    if (game < 1 || game > 3) return;
    installHooks();
    std::lock_guard g(gMu);
    gQueue.push_back({game, CommandKind::Use, object});
}

void queueSound(int sfx) {
    int game = xrt::currentGame();
    if (game < 1 || game > 3) return;
    installHooks();
    std::lock_guard g(gMu);
    if (gQueue.size() < 8) gQueue.push_back({game, CommandKind::Sound, sfx});
}

void queueHolster() {
    int game = xrt::currentGame();
    if (game < 1 || game > 3) return;
    installHooks();
    std::lock_guard g(gMu);
    gQueue.push_back({game, CommandKind::Holster, 0});
}

void queueChooseItem(int object) {
    int game = xrt::currentGame();
    if (game < 1 || game > 3) return;
    installHooks();
    std::lock_guard g(gMu);
    gQueue.push_back({game, CommandKind::Choose, object});
}

void queueQuickSave(int slot) {
    int game = xrt::currentGame();
    if (game < 1 || game > 3) return;
    installHooks();
    std::lock_guard g(gMu);
    gQueue.push_back({game, CommandKind::QuickSave, slot});
}

void setLoadCode(int code) { gLoadCode = code; }

void queueTitleLoad(int slot) {
    int game = xrt::currentGame();
    if (game < 1 || game > 3) return;
    installHooks();
    gPendingTitleLoad = slot;
}

void queueQuickLoad(int slot) {
    int game = xrt::currentGame();
    if (game < 1 || game > 3 || !kProfiles[game].controlPhase) return;
    installHooks();
    gPendingLoad = slot;
}

std::vector<InventoryItem> readInventory() {
    std::vector<InventoryItem> out;
    int game = xrt::currentGame();
    if (game < 1 || game > 3) return out;
    const Profile& p = kProfiles[game];
    xrt::Module* m = xrt::Runtime::get().moduleByName(p.module);
    if (!m || !peek<uint64_t>(m->base + p.lara + kLaraItem)) return out;
    struct Ring {
        uint32_t list, count, qty;
    } rings[2] = {{p.mainList, p.mainCount, p.mainQty}, {p.keysList, p.keysCount, p.keysQty}};
    for (int r = 0; r < 2; ++r) {
        int n = peek<int16_t>(m->base + rings[r].count);
        if (n < 0 || n > kRingCapacity) continue;
        for (int i = 0; i < n; ++i) {
            uint64_t item = peek<uint64_t>(m->base + rings[r].list + uint64_t(i) * 8);
            if (!item) continue;
            InventoryItem it;
            it.ring = r;
            it.object = peek<int16_t>(item + 8);
            it.ringPitch = peek<int16_t>(item + 0x18);
            it.itemPitch = peek<int16_t>(item + 0x1c);
            it.itemYaw = peek<int16_t>(item + (game == 1 ? 0x20 : 0x22));
            it.qty = peek<int16_t>(m->base + rings[r].qty + uint64_t(i) * 2);
            it.name = objectName(p, m->base, it.object);
            it.model = modelFor(game, it.name);
            out.push_back(std::move(it));
        }
    }
    return out;
}

namespace {

std::string findSaveFile() {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path root = fs::path(xrt::win32::paths().writable) / "AppData" / "Roaming" / "TRX";
    for (auto& e : fs::directory_iterator(root, ec))
        if (e.is_directory() && fs::exists(e.path() / "savegame.dat")) return (e.path() / "savegame.dat").string();
    return {};
}

}

std::vector<SaveSlot> readSaveSlots(int game) {
    std::vector<SaveSlot> out;
    if (game < 1 || game > 3) return out;
    const Profile& p = kProfiles[game];
    std::string path = findSaveFile();
    if (path.empty()) return out;
    std::ifstream in(path, std::ios::binary);
    std::vector<uint8_t> d((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    xrt::Module* m = xrt::Runtime::get().moduleByName(p.module);
    uint32_t statsOff = p.stats - p.saveBase;
    uint32_t levelOff = game == 1 ? 0x628 : game == 2 ? 0x624 : 0x8d2;
    for (int i = 0; i < kSlotsPerGame; ++i) {
        SaveSlot sl;
        sl.slot = i;
        size_t b = kSaveHeader + (size_t(game - 1) * kSlotsPerGame + size_t(i)) * kSlotSize;
        if (b + kSlotSize <= d.size() && d[b] == 1) {
            sl.used = true;
            std::memcpy(&sl.number, &d[b + 8], 4);
            std::memcpy(&sl.timer, &d[b + statsOff], 4);
            int16_t lvl;
            std::memcpy(&lvl, &d[b + levelOff], 2);
            sl.level = lvl;
            if (m && lvl >= 0 && lvl < 64) {
                uint64_t name = peek<uint64_t>(m->base + p.levelNames + uint64_t(lvl) * 8);
                if (name) sl.levelName = std::string(reinterpret_cast<const char*>(name), strnlen(reinterpret_cast<const char*>(name), 64));
            }
        }
        out.push_back(sl);
    }
    return out;
}

namespace {
int levelOffset(int game) { return game == 1 ? 0x628 : game == 2 ? 0x624 : 0x8d2; }
}

MapState readMapState() {
    MapState st;
    int game = xrt::currentGame();
    if (game < 1 || game > 3) return st;
    const Profile& p = kProfiles[game];
    xrt::Module* m = xrt::Runtime::get().moduleByName(p.module);
    if (!m) return st;
    uint64_t item = peek<uint64_t>(m->base + p.lara + kLaraItem);
    uint64_t rooms = peek<uint64_t>(m->base + p.rooms);
    if (!item || !rooms) return st;
    st.roomCount = peek<int16_t>(m->base + p.roomCount);
    st.room = peek<int16_t>(item + kItemRoom);
    if (st.roomCount <= 0 || st.roomCount > 1024 || st.room < 0 || st.room >= st.roomCount) return st;
    st.valid = true;
    st.level = peek<int16_t>(m->base + p.saveBase + uint32_t(levelOffset(game)));
    st.x = peek<int32_t>(item + kItemPos);
    st.y = peek<int32_t>(item + kItemPos + 4);
    st.z = peek<int32_t>(item + kItemPos + 8);
    st.yaw = peek<int16_t>(item + kItemYaw);
    return st;
}

std::vector<MapItem> readMapItems() {
    std::vector<MapItem> out;
    int game = xrt::currentGame();
    if (game < 1 || game > 3) return out;
    const Profile& p = kProfiles[game];
    xrt::Module* m = xrt::Runtime::get().moduleByName(p.module);
    if (!m) return out;
    static const uint32_t kItems[4] = {0, 0x420d78, 0x532700, 0x4c0d28};
    uint64_t items = peek<uint64_t>(m->base + kItems[game]);
    constexpr int kMaxItems = 256;
    int count = game == 2 ? peek<int16_t>(m->base + p.roomCount + 4) : kMaxItems;
    int rooms = peek<int16_t>(m->base + p.roomCount);
    if (!items || count <= 0 || count > kMaxItems) count = kMaxItems;
    uint64_t roomBase = peek<uint64_t>(m->base + p.rooms);
    std::vector<bool> present(size_t(kMaxItems), false);
    if (roomBase)
        for (int r = 0; r < rooms; ++r) {
            int n = peek<int16_t>(roomBase + uint64_t(r) * kRoomSize + 0x60);
            for (int guard = 0; n >= 0 && n < kMaxItems && guard < kMaxItems; ++guard) {
                if (present[size_t(n)]) break;
                present[size_t(n)] = true;
                n = peek<int16_t>(items + uint64_t(n) * 0xe50 + 0x1e);
            }
        }
    for (int i = 0; i < count; ++i) {
        uint64_t it = items + uint64_t(i) * 0xe50;
        MapItem mi;
        mi.object = peek<int16_t>(it + 0x10);
        mi.room = peek<int16_t>(it + kItemRoom);
        if (mi.object < 0 || mi.object > 512 || mi.room < 0 || mi.room >= rooms) continue;
        mi.name = objectName(p, m->base, mi.object);
        const std::string& n = mi.name;
        if (n.rfind("DOOR", 0) == 0 || n.rfind("TRAPDOOR", 0) == 0) mi.kind = 1;
        else if (n.rfind("KEY_HOLE", 0) == 0) mi.kind = 2;
        else if (n.rfind("PUZZLE_HOLE", 0) == 0) mi.kind = 3;
        else if (n.rfind("SWITCH", 0) == 0 || n.find("_SWITCH") != std::string::npos) mi.kind = 4;
        else if (n.size() > 5 && n.compare(n.size() - 5, 5, "_ITEM") == 0) {
            if (!present[size_t(i)]) continue;
            // Item bit field at +0x1E4: active (1), status (bits 1-2), gravity, hit, collidable, looked-at. Status 3
            // is "invisible": picked up, or not spawned yet (pickups that appear when something triggers them).
            if (((peek<uint16_t>(it + kItemFlags) >> 1) & 3) == 3) continue;
            if (n.rfind("SECRET_ITEM", 0) == 0) mi.kind = 7;
            else if (n.rfind("KEY_ITEM", 0) == 0 || n.rfind("PUZZLE_ITEM", 0) == 0 || n.rfind("PICKUP_ITEM", 0) == 0 ||
                     n.rfind("ICON_PICKUP", 0) == 0 || n.rfind("LEADBAR", 0) == 0 || n.rfind("SCION", 0) == 0)
                mi.kind = 6;
            else mi.kind = 5;
        } else continue;
        mi.state = peek<int16_t>(it + 0x12);
        mi.x = peek<int32_t>(it + kItemPos);
        mi.y = peek<int32_t>(it + kItemPos + 4);
        mi.z = peek<int32_t>(it + kItemPos + 8);
        out.push_back(std::move(mi));
    }
    return out;
}

// Research helper for the macOS harness: one line per item with its room-list membership and raw bytes.
std::vector<std::string> debugItems() {
    std::vector<std::string> out;
    int game = xrt::currentGame();
    if (game < 1 || game > 3) return out;
    const Profile& p = kProfiles[game];
    xrt::Module* m = xrt::Runtime::get().moduleByName(p.module);
    if (!m) return out;
    static const uint32_t kItems[4] = {0, 0x420d78, 0x532700, 0x4c0d28};
    uint64_t items = peek<uint64_t>(m->base + kItems[game]);
    int rooms = peek<int16_t>(m->base + p.roomCount);
    uint64_t roomBase = peek<uint64_t>(m->base + p.rooms);
    if (!items || !roomBase) return out;
    std::vector<bool> present(256, false);
    for (int r = 0; r < rooms; ++r) {
        int n = peek<int16_t>(roomBase + uint64_t(r) * kRoomSize + 0x60);
        for (int guard = 0; n >= 0 && n < 256 && guard < 256 && !present[size_t(n)]; ++guard) {
            present[size_t(n)] = true;
            n = peek<int16_t>(items + uint64_t(n) * 0xe50 + 0x1e);
        }
    }
    for (int i = 0; i < 256; ++i) {
        uint64_t it = items + uint64_t(i) * 0xe50;
        int obj = peek<int16_t>(it + 0x10);
        int room = peek<int16_t>(it + kItemRoom);
        if (obj < 0 || obj > 512 || room < 0 || room >= rooms) continue;
        std::string name = objectName(p, m->base, obj);
        char buf[512];
        int n = snprintf(buf, sizeof buf, "%3d %-18s room=%3d inroom=%d status=%d |", i, name.c_str(), room, int(present[size_t(i)]),
                     (peek<uint16_t>(it + kItemFlags) >> 1) & 3);
        for (uint32_t o = 0x20; o < 0x40 && n < 480; o += 2) n += snprintf(buf + n, sizeof buf - n, " %04x", peek<uint16_t>(it + o));
        n += snprintf(buf + n, sizeof buf - n, " ||");
        for (uint32_t o = 0x64; o < 0x80 && n < 500; o += 2) n += snprintf(buf + n, sizeof buf - n, " %04x", peek<uint16_t>(it + o));
        out.push_back(buf);
    }
    return out;
}

std::vector<int> readRoom(int room) {
    std::vector<int> out;
    int game = xrt::currentGame();
    if (game < 1 || game > 3) return out;
    const Profile& p = kProfiles[game];
    xrt::Module* m = xrt::Runtime::get().moduleByName(p.module);
    if (!m) return out;
    uint64_t rooms = peek<uint64_t>(m->base + p.rooms);
    int count = peek<int16_t>(m->base + p.roomCount);
    if (!rooms || room < 0 || room >= count) return out;
    uint64_t r = rooms + uint64_t(room) * kRoomSize;
    uint64_t floor = peek<uint64_t>(r + 0x10);
    int zs = peek<int16_t>(r + 0x3c), xs = peek<int16_t>(r + 0x3e);
    if (!floor || zs <= 0 || xs <= 0 || zs > 256 || xs > 256) return out;
    out = {peek<int32_t>(r + 0x28), peek<int32_t>(r + 0x2c), peek<int32_t>(r + 0x30), xs, zs};
    out.reserve(5 + size_t(xs * zs));
    for (int xi = 0; xi < xs; ++xi)
        for (int zi = 0; zi < zs; ++zi) {
            uint64_t sec = floor + uint64_t(zi + xi * zs) * kSectorSize;
            int8_t h = peek<int8_t>(sec + 9);
            out.push_back(h == -127 ? INT32_MIN : int(h) * 256);
        }
    return out;
}

LevelStats readStats() {
    LevelStats st;
    int game = xrt::currentGame();
    if (game < 1 || game > 3) return st;
    const Profile& p = kProfiles[game];
    xrt::Module* m = xrt::Runtime::get().moduleByName(p.module);
    if (!m || !peek<uint64_t>(m->base + p.lara + kLaraItem)) return st;
    // Live level statistics, the block the level-end card prints (found from its "%d.%02d%s" distance
    // row and the code that zeroes it on level start). Same layout in all three games.
    static const uint32_t kLiveStats[4] = {0, 0x4f4bcc, 0x532d28, 0x594e24};
    uint64_t b = m->base + kLiveStats[game];
    st.valid = true;
    st.timer = int(peek<uint32_t>(m->base + p.stats));
    st.ammoUsed = int(peek<uint32_t>(b + 0x08));
    st.hits = int(peek<uint32_t>(b + 0x0c));
    st.kills = int(peek<uint32_t>(b + 0x10));
    st.distance = int(peek<uint32_t>(b + 0x14));
    st.secretFlags = peek<uint16_t>(b + 0x18);
    st.secrets = peek<uint8_t>(b + 0x1a);
    st.mediHalves = peek<uint8_t>(b + 0x1b);
    return st;
}

LaraStatus readLaraStatus() {
    LaraStatus s;
    int game = xrt::currentGame();
    if (game < 1 || game > 3) return s;
    s.game = game;
    const Profile& p = kProfiles[game];
    xrt::Module* m = xrt::Runtime::get().moduleByName(p.module);
    if (!m) return s;
    uint64_t lara = m->base + p.lara;
    if (uint64_t host = peek<uint64_t>(m->base + p.hostPtr)) s.modern = peek<uint8_t>(host + kHostGraphics) & 1;
    uint64_t item = peek<uint64_t>(lara + kLaraItem);
    if (!item || !m->image) return s;
    int16_t hp = peek<int16_t>(item + kHitPoints);
    if (hp < -2000 || hp > 30000) return s;
    s.inLevel = true;
    s.health = hp;
    s.air = peek<int16_t>(lara + kAir);
    s.airMax = s.air > 1800 ? 2700 : 1800;
    s.sprint = p.hasSprint ? peek<int16_t>(lara + kSprint) : -1;
    s.gunType = peek<int16_t>(lara + kGunType);
    s.gunStatus = peek<int16_t>(lara + kGunStatus);
    for (int t = 1; t <= 8; ++t) {
        int off = p.ammoSlots[t];
        if (off < 0) {
            s.ammo[t] = -1;
            continue;
        }
        int32_t a = peek<int32_t>(lara + uint32_t(off));
        if (t == 1) a = -2;
        else if (t == 4) a /= 6;
        s.ammo[t] = a;
    }
    return s;
}

}
