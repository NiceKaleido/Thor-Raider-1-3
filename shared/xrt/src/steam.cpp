#include "xrt/runtime.h"
#include "xrt/steam.h"
#include "xrt/win32.h"

#include <cinttypes>
#include <cstdio>
#include <fstream>
#include <mutex>
#include <atomic>
#include <set>

namespace xrt {

using namespace xlate;

namespace {

constexpr int kSlots = 96;

struct Callback {
    uint64_t object;
    int id;
};

struct SteamState {
    std::mutex mu;
    std::map<std::string, uint64_t> interfaces;
    std::map<uint64_t, std::string> slotLabel;
    std::vector<Callback> callbacks;
    std::vector<std::pair<int, std::vector<uint8_t>>> pending;
    std::set<std::string> unlocked;
    std::map<std::string, int32_t> statsInt;
    std::map<std::string, float> statsFloat;
    bool loaded = false;
};

SteamState& st() {
    static SteamState s;
    return s;
}

std::string achievementsFile() { return win32::paths().writable + "/steam_achievements.txt"; }

void loadAchievements() {
    auto& s = st();
    if (s.loaded) return;
    s.loaded = true;
    std::ifstream in(achievementsFile());
    std::string line;
    while (std::getline(in, line))
        if (!line.empty()) s.unlocked.insert(line);
}

void saveAchievements() {
    std::ofstream out(achievementsFile());
    for (const auto& a : st().unlocked) out << a << "\n";
}

std::string guestString(uint64_t p) {
    std::string s;
    if (p < 0x10000) return s;
    const char* c = reinterpret_cast<const char*>(p);
    for (int i = 0; i < 200 && c[i]; ++i) {
        if (c[i] < 32 || c[i] > 126) return std::string();
        s += c[i];
    }
    return s;
}

void genericSlot(CpuState* s) {
    Runtime& rt = Runtime::get();
    std::string label = rt.thunkLabel(s->rip);
    static std::mutex logMu;
    static std::set<std::string> logged;
    bool first;
    {
        std::lock_guard g(logMu);
        first = logged.insert(label).second;
    }
    if (!first) {
        s->gpr[RAX] = 0;
        s->gpr[RSP] += 8;
        return;
    }
    std::string a1 = guestString(s->gpr[RDX]);
    fprintf(stderr, "steam: %s(this, rdx=%#" PRIx64 "%s%s%s, r8=%#" PRIx64 ") -> 0\n", label.c_str(), s->gpr[RDX],
            a1.empty() ? "" : " \"", a1.c_str(), a1.empty() ? "" : "\"", s->gpr[R8]);
    s->gpr[RAX] = 0;
    s->gpr[RSP] += 8;
}

uint64_t makeInterface(const std::string& version, const std::map<int, HostFn>& overrides) {
    Runtime& rt = Runtime::get();
    auto* obj = static_cast<uint64_t*>(calloc(1, 64));
    auto* vt = static_cast<uint64_t*>(calloc(kSlots, 8));
    for (int i = 0; i < kSlots; ++i) {
        auto it = overrides.find(i);
        vt[i] = rt.newVirtualThunk(it != overrides.end() ? it->second : &genericSlot, version + "::#" + std::to_string(i));
    }
    obj[0] = reinterpret_cast<uint64_t>(vt);
    return reinterpret_cast<uint64_t>(obj);
}

bool getAchievement(uint64_t, const char* name, uint8_t* achieved) {
    std::lock_guard g(st().mu);
    loadAchievements();
    if (achieved) *achieved = st().unlocked.count(name) ? 1 : 0;
    return true;
}

bool setAchievement(uint64_t, const char* name) {
    std::string n = name;
    bool fresh;
    {
        std::lock_guard g(st().mu);
        loadAchievements();
        fresh = st().unlocked.insert(n).second;
        if (fresh) saveAchievements();
    }
    if (fresh) {
        fprintf(stderr, "steam: achievement unlocked: %s\n", n.c_str());
        if (steam::onAchievement()) steam::onAchievement()(n);
    }
    return true;
}

bool clearAchievement(uint64_t, const char* name) {
    std::lock_guard g(st().mu);
    loadAchievements();
    st().unlocked.erase(name);
    saveAchievements();
    return true;
}

bool getAchievementAndUnlockTime(uint64_t self, const char* name, uint8_t* achieved, uint32_t* time) {
    if (time) *time = 0;
    return getAchievement(self, name, achieved);
}

bool storeStats(uint64_t) { return true; }

bool getStatInt(uint64_t, const char* name, int32_t* out) {
    std::lock_guard g(st().mu);
    *out = st().statsInt[name];
    return true;
}
bool getStatFloat(uint64_t, const char* name, float* out) {
    std::lock_guard g(st().mu);
    *out = st().statsFloat[name];
    return true;
}
bool setStatInt(uint64_t, const char* name, int32_t v) {
    std::lock_guard g(st().mu);
    st().statsInt[name] = v;
    return true;
}
bool setStatFloat(uint64_t, const char* name, float v) {
    std::lock_guard g(st().mu);
    st().statsFloat[name] = v;
    return true;
}
bool indicateProgress(uint64_t, const char*, uint32_t, uint32_t) { return true; }

const char* appsLanguage(uint64_t) { return steam::language().c_str(); }
bool trueMethod(uint64_t) { return true; }
uint32_t appId(uint64_t) { return steam::appId(); }
uint64_t steamId(uint64_t) { return 76561197960287930ull; }
const char* personaName(uint64_t) { return "Lara"; }

uint64_t getSteamIdRet(uint64_t, uint64_t* ret) {
    *ret = 76561197960287930ull;
    return reinterpret_cast<uint64_t>(ret);
}
bool trueArg(uint64_t, uint32_t) { return true; }
const char* availableLanguages(uint64_t) { return "english,german,french,italian,spanish,russian,japanese,polish,portuguese,brazilian"; }
uint32_t appInstallDir(uint64_t, uint32_t, char* buf, uint32_t size) {
    std::string d = win32::kInstallDir;
    if (size) {
        size_t n = std::min<size_t>(d.size(), size - 1);
        std::memcpy(buf, d.data(), n);
        buf[n] = 0;
    }
    return uint32_t(d.size());
}

uint64_t controllerForGamepadIndex(uint64_t, int32_t index) { return index == 0 ? 1 : 0; }
uint32_t inputTypeForHandle(uint64_t, uint64_t handle) { return handle == 1 ? uint32_t(steam::controllerType()) : 0; }
uint32_t gamepadIndexForController(uint64_t, uint64_t handle) { return handle == 1 ? 0 : uint32_t(-1); }

uint64_t interfaceFor(const std::string& version) {
    auto& s = st();
    auto it = s.interfaces.find(version);
    if (it != s.interfaces.end()) return it->second;
    std::map<int, HostFn> ov;
    if (version.rfind("STEAMUSERSTATS_INTERFACE_VERSION", 0) == 0) {
        ov[0] = thunk<&getStatFloat>();
        ov[1] = thunk<&getStatInt>();
        ov[2] = thunk<&setStatFloat>();
        ov[3] = thunk<&setStatInt>();
        ov[5] = thunk<&getAchievement>();
        ov[6] = thunk<&setAchievement>();
        ov[7] = thunk<&clearAchievement>();
        ov[8] = thunk<&getAchievementAndUnlockTime>();
        ov[9] = thunk<&storeStats>();
        ov[12] = thunk<&indicateProgress>();
    }
    if (version.rfind("STEAMAPPS_INTERFACE_VERSION", 0) == 0) {
        ov[0] = thunk<&trueMethod>();
        ov[4] = thunk<&appsLanguage>();
        ov[5] = thunk<&availableLanguages>();
        ov[6] = thunk<&trueArg>();
        ov[7] = thunk<&trueArg>();
        ov[18] = thunk<&appInstallDir>();
        ov[19] = thunk<&trueArg>();
    }
    if (version.rfind("SteamUser0", 0) == 0) {
        ov[1] = thunk<&trueMethod>();
        ov[2] = thunk<&getSteamIdRet>();
    }
    if (version.rfind("SteamUtils0", 0) == 0) {
        ov[8] = thunk<&appId>();
    }
    if (version.rfind("SteamInput0", 0) == 0) {
        ov[37] = thunk<&inputTypeForHandle>();
        ov[38] = thunk<&controllerForGamepadIndex>();
        ov[39] = thunk<&gamepadIndexForController>();
    }
    if (version.rfind("SteamFriends0", 0) == 0) {
        ov[0] = thunk<&personaName>();
    }
    uint64_t obj = makeInterface(version, ov);
    s.interfaces[version] = obj;
    fprintf(stderr, "steam: created interface %s at %#" PRIx64 "\n", version.c_str(), obj);
    return obj;
}

bool restartAppIfNecessary(uint32_t) { return false; }

uint32_t steamApiInit(const char* versions, char* errMsg) {
    std::string list;
    for (const char* p = versions; p && *p; p += strlen(p) + 1) list += std::string(p) + " ";
    fprintf(stderr, "steam: SteamAPI_Init (interfaces: %s)\n", list.c_str());
    if (errMsg) errMsg[0] = 0;
    return 0;
}

uint64_t contextInit(uint8_t* data) {
    uint64_t fn, counter;
    std::memcpy(&fn, data, 8);
    std::memcpy(&counter, data + 8, 8);
    if (counter != 1) {
        Runtime::get().callGuest(fn, {reinterpret_cast<uint64_t>(data + 16)});
        counter = 1;
        std::memcpy(data + 8, &counter, 8);
    }
    return reinterpret_cast<uint64_t>(data + 16);
}

uint32_t getHSteamUser() { return 1; }
uint32_t getHSteamPipe() { return 1; }

uint64_t findOrCreateUserInterface(uint32_t, const char* version) {
    std::lock_guard g(st().mu);
    return interfaceFor(version);
}

uint64_t findOrCreateGameServerInterface(uint32_t, const char* version) {
    std::lock_guard g(st().mu);
    return interfaceFor(version);
}

void registerCallback(uint64_t object, int32_t id) {
    std::lock_guard g(st().mu);
    st().callbacks.push_back({object, id});
}

void unregisterCallback(uint64_t object) {
    std::lock_guard g(st().mu);
    auto& v = st().callbacks;
    v.erase(std::remove_if(v.begin(), v.end(), [&](const Callback& c) { return c.object == object; }), v.end());
}

void runCallbacks() {
    std::vector<std::pair<int, std::vector<uint8_t>>> pending;
    std::vector<Callback> cbs;
    {
        std::lock_guard g(st().mu);
        pending.swap(st().pending);
        cbs = st().callbacks;
    }
    for (auto& [id, payload] : pending) {
        for (const auto& c : cbs) {
            if (c.id != id) continue;
            uint64_t vt = *reinterpret_cast<uint64_t*>(c.object);
            uint64_t run = *reinterpret_cast<uint64_t*>(vt + 8);
            Runtime::get().callGuest(run, {c.object, reinterpret_cast<uint64_t>(payload.data())});
        }
    }
}

void shutdown() {}

}

namespace steam {

std::function<void(const std::string&)>& onAchievement() {
    static std::function<void(const std::string&)> f;
    return f;
}

std::string& language() {
    static std::string l = "english";
    return l;
}

std::atomic<int>& controllerType() {
    static std::atomic<int> t{3};
    return t;
}

uint32_t& appId() {
    static uint32_t id = 2478970;
    return id;
}

void post(int callbackId, std::vector<uint8_t> payload) {
    std::lock_guard g(st().mu);
    st().pending.emplace_back(callbackId, std::move(payload));
}

std::vector<std::string> unlockedAchievements() {
    std::lock_guard g(st().mu);
    loadAchievements();
    return {st().unlocked.begin(), st().unlocked.end()};
}

}

void registerSteam(Runtime& rt) {
    const char* d = "steam_api64.dll";
    rt.def<&restartAppIfNecessary>(d, "SteamAPI_RestartAppIfNecessary");
    rt.def<&steamApiInit>(d, "SteamInternal_SteamAPI_Init");
    rt.def<&contextInit>(d, "SteamInternal_ContextInit");
    rt.def<&getHSteamUser>(d, "SteamAPI_GetHSteamUser");
    rt.def<&getHSteamPipe>(d, "SteamAPI_GetHSteamPipe");
    rt.def<&findOrCreateUserInterface>(d, "SteamInternal_FindOrCreateUserInterface");
    rt.def<&findOrCreateGameServerInterface>(d, "SteamInternal_FindOrCreateGameServerInterface");
    rt.def<&registerCallback>(d, "SteamAPI_RegisterCallback");
    rt.def<&unregisterCallback>(d, "SteamAPI_UnregisterCallback");
    rt.def<&runCallbacks>(d, "SteamAPI_RunCallbacks");
    rt.def<&shutdown>(d, "SteamAPI_Shutdown");
}

}
