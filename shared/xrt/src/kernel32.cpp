#include "xrt/runtime.h"
#include "xrt/win32.h"
#include "xrt/clock.h"

#include <chrono>
#include <cinttypes>
#include <condition_variable>
#include <csetjmp>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <dirent.h>
#include <fcntl.h>
#include <filesystem>
#include <fnmatch.h>
#include <mutex>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>

#ifdef __APPLE__
#include <malloc/malloc.h>
#endif

namespace xrt {

namespace fs = std::filesystem;
using namespace win32;

std::string toUtf8(const char16_t* s) {
    std::string out;
    if (!s) return out;
    while (*s) {
        uint32_t c = *s++;
        if (c >= 0xd800 && c < 0xdc00 && *s >= 0xdc00 && *s < 0xe000) c = 0x10000 + ((c - 0xd800) << 10) + (*s++ - 0xdc00);
        if (c < 0x80) out += char(c);
        else if (c < 0x800) {
            out += char(0xc0 | (c >> 6));
            out += char(0x80 | (c & 0x3f));
        } else if (c < 0x10000) {
            out += char(0xe0 | (c >> 12));
            out += char(0x80 | ((c >> 6) & 0x3f));
            out += char(0x80 | (c & 0x3f));
        } else {
            out += char(0xf0 | (c >> 18));
            out += char(0x80 | ((c >> 12) & 0x3f));
            out += char(0x80 | ((c >> 6) & 0x3f));
            out += char(0x80 | (c & 0x3f));
        }
    }
    return out;
}

std::u16string toUtf16(const std::string& s) {
    std::u16string out;
    for (size_t i = 0; i < s.size();) {
        uint32_t c = uint8_t(s[i]);
        int n = c < 0x80 ? 1 : c < 0xe0 ? 2 : c < 0xf0 ? 3 : 4;
        if (n == 2) c &= 0x1f;
        else if (n == 3) c &= 0x0f;
        else if (n == 4) c &= 0x07;
        for (int k = 1; k < n && i + k < s.size(); ++k) c = (c << 6) | (uint8_t(s[i + k]) & 0x3f);
        i += size_t(n);
        if (c >= 0x10000) {
            c -= 0x10000;
            out += char16_t(0xd800 + (c >> 10));
            out += char16_t(0xdc00 + (c & 0x3ff));
        } else {
            out += char16_t(c);
        }
    }
    return out;
}

std::string lower(std::string s) {
    for (char& c : s) c = char(tolower(static_cast<unsigned char>(c)));
    return s;
}

namespace win32 {

Handles& handles() {
    static Handles h;
    return h;
}

uint64_t Handles::add(std::shared_ptr<Object> o) {
    std::lock_guard g(mu);
    uint64_t h = next;
    next += 4;
    table[h] = std::move(o);
    return h;
}

std::shared_ptr<Object> Handles::get(uint64_t h) {
    std::lock_guard g(mu);
    auto it = table.find(h);
    return it == table.end() ? nullptr : it->second;
}

bool Handles::close(uint64_t h) {
    std::lock_guard g(mu);
    return table.erase(h) != 0;
}

bool Object::wait(uint32_t ms) {
    std::unique_lock lock(mu);
    auto ready = [&] { return isSignaled(); };
    bool ok;
    if (ms == 0xffffffffu) {
        cv.wait(lock, ready);
        ok = true;
    } else {
        ok = cv.wait_for(lock, std::chrono::milliseconds(ms), ready);
    }
    if (ok) consume();
    return ok;
}

void setLastError(uint32_t e) {
    GuestThread& t = GuestThread::ensure();
    std::memcpy(t.teb + 0x68, &e, 4);
}

uint32_t lastError() {
    GuestThread& t = GuestThread::ensure();
    uint32_t e;
    std::memcpy(&e, t.teb + 0x68, 4);
    return e;
}

Paths& paths() {
    static Paths p;
    return p;
}

std::string Paths::resolveCase(const std::string& path) {
    if (path.empty() || access(path.c_str(), F_OK) == 0) return path;
    std::lock_guard g(mu);
    auto it = cache.find(path);
    if (it != cache.end()) return it->second;
    fs::path p(path);
    fs::path cur = p.root_path();
    for (const auto& part : p.relative_path()) {
        fs::path cand = cur / part;
        if (access(cand.c_str(), F_OK) != 0) {
            std::string want = lower(part.string());
            if (DIR* d = opendir(cur.empty() ? "." : cur.c_str())) {
                while (dirent* e = readdir(d)) {
                    if (lower(e->d_name) == want) {
                        cand = cur / e->d_name;
                        break;
                    }
                }
                closedir(d);
            }
        }
        cur = cand;
    }
    std::string r = cur.string();
    cache[path] = r;
    return r;
}

std::string Paths::toHost(const std::string& windowsPath) {
    std::string p = windowsPath;
    for (char& c : p)
        if (c == '\\') c = '/';
    std::string lp = lower(p);
    auto stripPrefix = [&](const std::string& prefix, const std::string& target) -> bool {
        if (lp.rfind(prefix, 0) == 0) {
            p = target + "/" + p.substr(prefix.size());
            return true;
        }
        return false;
    };
    if (lp.rfind("//?/", 0) == 0) return "";
    std::string appData = lower(kAppData);
    for (char& c : appData)
        if (c == '\\') c = '/';
    std::string install = lower(kInstallDir);
    for (char& c : install)
        if (c == '\\') c = '/';
    if (!stripPrefix(appData, writable) && !stripPrefix(install, root)) {
        if (lp.size() >= 2 && lp[1] == ':') p = writable + "/drive/" + p.substr(2);
        else if (!p.empty() && p[0] == '/') p = writable + "/drive" + p;
        else p = root + "/" + p;
    }
    while (p.find("//") != std::string::npos) p.replace(p.find("//"), 2, "/");
    return resolveCase(p);
}

}

namespace {

struct HeapBlock {
    uint64_t size;
    uint64_t magic;
};
constexpr uint64_t kHeapMagic = 0x5452484541504d4bull;
constexpr uint64_t kProcessHeap = 0x0000000000a10000ull;

void* heapAlloc(uint64_t, uint32_t flags, uint64_t size) {
    auto* b = static_cast<HeapBlock*>((flags & 0x8) ? calloc(1, size + sizeof(HeapBlock)) : malloc(size + sizeof(HeapBlock)));
    if (!b) return nullptr;
    b->size = size;
    b->magic = kHeapMagic;
    return b + 1;
}

HeapBlock* blockOf(void* p) {
    auto* b = static_cast<HeapBlock*>(p) - 1;
    if (b->magic != kHeapMagic) Runtime::get().fatal("heap: foreign pointer %p", p);
    return b;
}

uint32_t heapFree(uint64_t, uint32_t, void* p) {
    if (!p) return 1;
    HeapBlock* b = blockOf(p);
    b->magic = 0;
    free(b);
    return 1;
}

void* heapReAlloc(uint64_t, uint32_t flags, void* p, uint64_t size) {
    if (!p) return heapAlloc(0, flags, size);
    HeapBlock* b = blockOf(p);
    uint64_t old = b->size;
    auto* nb = static_cast<HeapBlock*>(realloc(b, size + sizeof(HeapBlock)));
    if (!nb) return nullptr;
    nb->size = size;
    if ((flags & 0x8) && size > old) std::memset(reinterpret_cast<uint8_t*>(nb + 1) + old, 0, size - old);
    return nb + 1;
}

uint64_t heapSize(uint64_t, uint32_t, void* p) { return p ? blockOf(p)->size : ~0ull; }
uint64_t getProcessHeap() { return kProcessHeap; }

struct CritSec {
    std::recursive_mutex mu;
};

CritSec* critOf(void* cs) {
    auto* slot = static_cast<std::atomic<CritSec*>*>(cs);
    CritSec* c = slot->load();
    if (!c) {
        auto* n = new CritSec;
        CritSec* expected = nullptr;
        if (slot->compare_exchange_strong(expected, n)) c = n;
        else {
            delete n;
            c = expected;
        }
    }
    return c;
}

void initCrit(void* cs) {
    std::memset(cs, 0, 40);
    critOf(cs);
}
uint32_t initCritSpin(void* cs, uint32_t) {
    initCrit(cs);
    return 1;
}
uint32_t initCritEx(void* cs, uint32_t, uint32_t) {
    initCrit(cs);
    return 1;
}
void enterCrit(void* cs) { critOf(cs)->mu.lock(); }
void leaveCrit(void* cs) { critOf(cs)->mu.unlock(); }
void deleteCrit(void* cs) {
    auto* slot = static_cast<std::atomic<CritSec*>*>(cs);
    delete slot->exchange(nullptr);
}

struct Srw {
    std::mutex mu;
    std::condition_variable_any cv;
};

template <typename T> T* lazyObject(void* p) {
    auto* slot = static_cast<std::atomic<T*>*>(p);
    T* c = slot->load();
    if (!c) {
        auto* n = new T;
        T* expected = nullptr;
        if (slot->compare_exchange_strong(expected, n)) c = n;
        else {
            delete n;
            c = expected;
        }
    }
    return c;
}

struct CondVar {
    std::condition_variable_any cv;
};

void acquireSrw(void* l) { lazyObject<Srw>(l)->mu.lock(); }
void releaseSrw(void* l) { lazyObject<Srw>(l)->mu.unlock(); }
void wakeAllCv(void* c) { lazyObject<CondVar>(c)->cv.notify_all(); }
uint32_t sleepCvSrw(void* c, void* l, uint32_t ms, uint32_t) {
    auto* cv = lazyObject<CondVar>(c);
    auto* srw = lazyObject<Srw>(l);
    std::unique_lock<std::mutex> lock(srw->mu, std::adopt_lock);
    bool ok = true;
    if (ms == 0xffffffffu) cv->cv.wait(lock);
    else ok = cv->cv.wait_for(lock, std::chrono::milliseconds(ms)) == std::cv_status::no_timeout;
    lock.release();
    if (!ok) setLastError(1460);
    return ok;
}

struct Event : Object {
    bool manual;
    bool signaled;
    bool isSignaled() override { return signaled; }
    void consume() override {
        if (!manual) signaled = false;
    }
};

struct Semaphore : Object {
    int64_t count;
    int64_t max;
    bool isSignaled() override { return count > 0; }
    void consume() override { --count; }
};

struct Thread : Object {
    bool finished = false;
    uint32_t exitCode = 0;
    uint32_t tid = 0;
    bool suspended = false;
    std::mutex startMu;
    std::condition_variable startCv;
    bool isSignaled() override { return finished; }
};

uint64_t createEventW(void*, uint32_t manual, uint32_t initial, const char16_t*) {
    auto e = std::make_shared<Event>();
    e->manual = manual;
    e->signaled = initial;
    return handles().add(e);
}

uint32_t setEvent(uint64_t h) {
    auto o = std::dynamic_pointer_cast<Event>(handles().get(h));
    if (!o) return 0;
    {
        std::lock_guard g(o->mu);
        o->signaled = true;
    }
    o->cv.notify_all();
    return 1;
}

uint32_t resetEvent(uint64_t h) {
    auto o = std::dynamic_pointer_cast<Event>(handles().get(h));
    if (!o) return 0;
    std::lock_guard g(o->mu);
    o->signaled = false;
    return 1;
}

uint64_t createSemaphore(void*, int32_t initial, int32_t max) {
    auto s = std::make_shared<Semaphore>();
    s->count = initial;
    s->max = max;
    return handles().add(s);
}
uint64_t createSemaphoreA(void* sa, int32_t initial, int32_t max, const char*) { return createSemaphore(sa, initial, max); }
uint64_t createSemaphoreW(void* sa, int32_t initial, int32_t max, const char16_t*) { return createSemaphore(sa, initial, max); }

uint32_t releaseSemaphore(uint64_t h, int32_t n, int32_t* prev) {
    auto s = std::dynamic_pointer_cast<Semaphore>(handles().get(h));
    if (!s) return 0;
    {
        std::lock_guard g(s->mu);
        if (prev) *prev = int32_t(s->count);
        s->count = std::min<int64_t>(s->count + n, s->max);
    }
    s->cv.notify_all();
    return 1;
}

uint32_t waitForSingleObject(uint64_t h, uint32_t ms) {
    auto o = handles().get(h);
    if (!o) {
        setLastError(6);
        return 0xffffffffu;
    }
    return o->wait(ms) ? 0 : 0x102;
}

uint32_t closeHandle(uint64_t h) {
    if (h == 0 || h == ~0ull) return 0;
    handles().close(h);
    return 1;
}

thread_local sigjmp_buf* tThreadExit = nullptr;
thread_local uint32_t tExitCode = 0;

uint64_t createThread(void*, uint64_t, uint64_t start, uint64_t param, uint32_t flags, uint32_t* tidOut) {
    auto th = std::make_shared<Thread>();
    th->suspended = flags & 4;
    uint64_t h = handles().add(th);
    std::thread([th, start, param]() {
        GuestThread& gt = GuestThread::ensure();
        {
            std::unique_lock l(th->startMu);
            th->tid = gt.id;
            th->startCv.notify_all();
            th->startCv.wait(l, [&] { return !th->suspended; });
        }
        Runtime& rt = Runtime::get();
        for (auto& m : rt.modules()) {
            if (!m->pe->tls() || !m->pe->tls()->callbacks) continue;
            for (uint64_t p = m->rt(m->pe->tls()->callbacks);; p += 8) {
                uint64_t cb = *reinterpret_cast<uint64_t*>(p);
                if (!cb) break;
                rt.callGuest(cb, {m->base, 2, 0});
            }
        }
        sigjmp_buf env;
        tThreadExit = &env;
        uint32_t code;
        if (sigsetjmp(env, 0) == 0) code = uint32_t(rt.callGuest(start, {param}));
        else code = tExitCode;
        {
            std::lock_guard g(th->mu);
            th->finished = true;
            th->exitCode = code;
        }
        th->cv.notify_all();
    }).detach();
    {
        std::unique_lock l(th->startMu);
        th->startCv.wait(l, [&] { return th->tid != 0; });
        if (tidOut) *tidOut = th->tid;
    }
    return h;
}

uint32_t resumeThread(uint64_t h) {
    auto th = std::dynamic_pointer_cast<Thread>(handles().get(h));
    if (!th) return 0xffffffffu;
    std::lock_guard l(th->startMu);
    uint32_t prev = th->suspended ? 1 : 0;
    th->suspended = false;
    th->startCv.notify_all();
    return prev;
}

void exitThread(uint32_t code) {
    if (!tThreadExit) Runtime::get().fatal("ExitThread on main thread");
    tExitCode = code;
    siglongjmp(*tThreadExit, 1);
}

void freeLibraryAndExitThread(uint64_t, uint32_t code) { exitThread(code); }
uint32_t terminateThread(uint64_t, uint32_t) {
    fprintf(stderr, "xrt: TerminateThread ignored\n");
    return 1;
}
uint64_t getCurrentThread() { return ~1ull; }
uint32_t setThreadPriority(uint64_t, int32_t) { return 1; }

std::mutex gTlsMu;
std::vector<bool> gTlsUsed(1088, false), gFlsUsed(128, false);

uint32_t tlsAlloc() {
    std::lock_guard g(gTlsMu);
    for (size_t i = 0; i < gTlsUsed.size(); ++i)
        if (!gTlsUsed[i]) {
            gTlsUsed[i] = true;
            return uint32_t(i);
        }
    return 0xffffffffu;
}
uint32_t tlsFree(uint32_t i) {
    std::lock_guard g(gTlsMu);
    if (i < gTlsUsed.size()) gTlsUsed[i] = false;
    return 1;
}
uint64_t tlsGetValue(uint32_t i) {
    setLastError(0);
    return i < 1088 ? GuestThread::ensure().tlsSlots[i] : 0;
}
uint32_t tlsSetValue(uint32_t i, uint64_t v) {
    if (i >= 1088) return 0;
    GuestThread::ensure().tlsSlots[i] = v;
    return 1;
}
uint32_t flsAlloc(uint64_t) {
    std::lock_guard g(gTlsMu);
    for (size_t i = 0; i < gFlsUsed.size(); ++i)
        if (!gFlsUsed[i]) {
            gFlsUsed[i] = true;
            return uint32_t(i);
        }
    return 0xffffffffu;
}
uint32_t flsFree(uint32_t i) {
    std::lock_guard g(gTlsMu);
    if (i < gFlsUsed.size()) gFlsUsed[i] = false;
    return 1;
}
uint64_t flsGetValue(uint32_t i) { return i < 128 ? GuestThread::ensure().flsSlots[i] : 0; }
uint32_t flsSetValue(uint32_t i, uint64_t v) {
    if (i >= 128) return 0;
    GuestThread::ensure().flsSlots[i] = v;
    return 1;
}

uint32_t getLastError() { return lastError(); }
void setLastErrorApi(uint32_t e) { setLastError(e); }

void sleepMs(uint32_t ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

uint32_t qpc(int64_t* out) {
    *out = gameClockNs() / 100;
    return 1;
}
uint32_t qpf(int64_t* out) {
    *out = 10000000;
    return 1;
}

void getSystemTimeAsFileTime(uint64_t* ft) {
    auto now = std::chrono::system_clock::now().time_since_epoch();
    *ft = uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(now).count() / 100) + 116444736000000000ull;
}

uint32_t getCurrentProcessId() { return 4; }
uint32_t getCurrentThreadId() { return GuestThread::ensure().id; }
uint64_t getCurrentProcess() { return ~0ull; }
uint32_t terminateProcess(uint64_t, uint32_t code) {
    fprintf(stderr, "xrt: TerminateProcess(%u)\n", code);
    fflush(nullptr);
    _exit(int(code));
}
void exitProcess(uint32_t code) {
    fprintf(stderr, "xrt: ExitProcess(%u)\n", code);
    fflush(nullptr);
    _exit(int(code));
}
uint32_t isDebuggerPresent() { return 0; }
uint32_t isProcessorFeaturePresent(uint32_t f) { return f == 10 || f == 13 || f == 6 || f == 7; }

std::mutex gSListMu;
void initializeSListHead(void* h) { std::memset(h, 0, 16); }
uint64_t interlockedFlushSList(void* h) {
    std::lock_guard g(gSListMu);
    uint64_t first;
    std::memcpy(&first, h, 8);
    std::memset(h, 0, 16);
    return first;
}

uint64_t encodePointer(uint64_t p) { return p; }

void getStartupInfoW(uint8_t* si) {
    std::memset(si, 0, 104);
    uint32_t cb = 104;
    std::memcpy(si, &cb, 4);
}

uint64_t nativeDllHandle(const std::string& dll) {
    static std::mutex mu;
    static std::map<std::string, uint64_t> handlesByDll;
    static uint64_t next = 0x7ffe00000000ull;
    std::lock_guard g(mu);
    auto it = handlesByDll.find(lower(dll));
    if (it != handlesByDll.end()) return it->second;
    uint64_t h = next;
    next += 0x100000;
    handlesByDll[lower(dll)] = h;
    nativeDllNames()[h] = lower(dll);
    return h;
}

std::string normalizeDll(std::string n) {
    n = lower(n);
    for (char& c : n)
        if (c == '/') c = '\\';
    size_t slash = n.find_last_of('\\');
    std::string base = slash == std::string::npos ? n : n.substr(slash + 1);
    if (base.find('.') == std::string::npos) base += ".dll";
    return base;
}

uint64_t loadLibrary(const std::string& requested) {
    Runtime& rt = Runtime::get();
    std::string base = normalizeDll(requested);
    if (base.rfind("api-ms-win-", 0) == 0 || base.rfind("ext-ms-win-", 0) == 0) base = "kernel32.dll";
    if (Module* m = rt.moduleByName(base)) return m->base;
    if (rt.hasNativeDll(base)) return nativeDllHandle(base);
    std::string path = paths().toHost(requested);
    if (!path.empty() && access(path.c_str(), F_OK) == 0) {
        std::string err;
        Module* m = rt.loadModule(path, &err);
        if (!m) rt.fatal("LoadLibrary(%s): %s", requested.c_str(), err.c_str());
        return m->base;
    }
    fprintf(stderr, "xrt: LoadLibrary(%s) -> not found\n", requested.c_str());
    setLastError(126);
    return 0;
}

uint64_t loadLibraryA(const char* n) { return loadLibrary(n); }
uint64_t loadLibraryExA(const char* n, uint64_t, uint32_t) { return loadLibrary(n); }
uint64_t loadLibraryExW(const char16_t* n, uint64_t, uint32_t) { return loadLibrary(toUtf8(n)); }
uint32_t freeLibrary(uint64_t) { return 1; }

uint64_t getProcAddress(uint64_t h, const char* name) {
    Runtime& rt = Runtime::get();
    std::string sym = reinterpret_cast<uint64_t>(name) < 0x10000 ? "#" + std::to_string(reinterpret_cast<uint64_t>(name)) : name;
    auto nd = nativeDllNames().find(h);
    if (nd != nativeDllNames().end() || h == 0) {
        std::string dll = nd != nativeDllNames().end() ? nd->second : "kernel32.dll";
        if (!nativeExportExists(dll, sym)) {
            fprintf(stderr, "xrt: GetProcAddress(%s, %s) -> not provided\n", dll.c_str(), sym.c_str());
            setLastError(127);
            return 0;
        }
        return rt.resolveImport(dll, sym);
    }
    if (Module* m = rt.moduleAt(h)) {
        uint64_t a = m->exportAddress(sym);
        if (!a) setLastError(127);
        return a;
    }
    setLastError(6);
    return 0;
}

uint64_t getModuleHandle(const std::string& n) {
    Runtime& rt = Runtime::get();
    if (n.empty()) return rt.mainModule() ? rt.mainModule()->base : 0;
    std::string base = normalizeDll(n);
    if (base.rfind("api-ms-win-", 0) == 0) base = "kernel32.dll";
    if (Module* m = rt.moduleByName(base)) return m->base;
    if (rt.hasNativeDll(base)) return nativeDllHandle(base);
    setLastError(126);
    return 0;
}
uint64_t getModuleHandleA(const char* n) { return getModuleHandle(n ? n : ""); }
uint64_t getModuleHandleW(const char16_t* n) { return getModuleHandle(n ? toUtf8(n) : ""); }
uint32_t getModuleHandleExW(uint32_t flags, const char16_t* n, uint64_t* out) {
    Runtime& rt = Runtime::get();
    uint64_t h = 0;
    if (flags & 4) {
        if (Module* m = rt.moduleAt(reinterpret_cast<uint64_t>(n))) h = m->base;
    } else {
        h = getModuleHandle(n ? toUtf8(n) : "");
    }
    *out = h;
    return h != 0;
}

uint32_t getModuleFileNameW(uint64_t h, char16_t* buf, uint32_t size) {
    Runtime& rt = Runtime::get();
    Module* m = h ? rt.moduleAt(h) : rt.mainModule();
    if (!m) return 0;
    std::string rel = fs::relative(m->path, paths().root).string();
    for (char& c : rel)
        if (c == '/') c = '\\';
    std::u16string w = toUtf16(std::string(kInstallDir) + rel);
    uint32_t n = std::min<uint32_t>(uint32_t(w.size()), size ? size - 1 : 0);
    std::memcpy(buf, w.data(), n * 2);
    if (size) buf[n] = 0;
    if (n < w.size()) setLastError(122);
    return n;
}

uint64_t rtlPcToFileHeader(uint64_t pc, uint64_t* baseOut) {
    Module* m = Runtime::get().moduleAt(pc);
    *baseOut = m ? m->base : 0;
    return *baseOut;
}

void rtlCaptureContext(void*) {}
uint64_t rtlLookupFunctionEntry(uint64_t pc, uint64_t* base, void*) {
    Runtime::get().fatal("RtlLookupFunctionEntry(%s): exception unwinding is not supported yet",
                         Runtime::get().describe(pc).c_str());
    (void)base;
}
void raiseException(uint32_t code, uint32_t flags, uint32_t nargs, const uint64_t* args) {
    Runtime& rt = Runtime::get();
    std::string detail;
    if (code == 0xe06d7363 && nargs >= 3 && args[2]) {
        uint64_t throwInfo = args[2];
        Module* m = rt.moduleAt(throwInfo);
        detail = " (C++ exception, throw info " + rt.describe(throwInfo) + ")";
        (void)m;
    }
    rt.fatal("RaiseException(%#x, flags %#x)%s", code, flags, detail.c_str());
}
void rtlUnwindEx(uint64_t, uint64_t, void*, uint64_t, void*, void*) { Runtime::get().fatal("RtlUnwindEx is not supported yet"); }
uint64_t rtlVirtualUnwind(uint32_t, uint64_t, uint64_t pc, void*, void*, void*, void*, void*) {
    Runtime::get().fatal("RtlVirtualUnwind(%s) is not supported yet", Runtime::get().describe(pc).c_str());
}
int32_t unhandledExceptionFilter(void*) {
    Runtime::get().fatal("UnhandledExceptionFilter called");
}
uint64_t setUnhandledExceptionFilter(uint64_t) { return 0; }

void getSystemInfo(uint8_t* si) {
    std::memset(si, 0, 48);
    uint32_t page = 4096, gran = 65536, cpus = std::max(1u, std::thread::hardware_concurrency()), arch = 9, type = 8664;
    uint64_t minA = 0x10000, maxA = 0x7ffffffeffffull, mask = (1ull << cpus) - 1;
    std::memcpy(si + 0, &arch, 2);
    std::memcpy(si + 4, &page, 4);
    std::memcpy(si + 8, &minA, 8);
    std::memcpy(si + 16, &maxA, 8);
    std::memcpy(si + 24, &mask, 8);
    std::memcpy(si + 32, &cpus, 4);
    std::memcpy(si + 36, &type, 4);
    std::memcpy(si + 40, &gran, 4);
}

uint32_t virtualProtect(uint64_t, uint64_t, uint32_t, uint32_t* old) {
    if (old) *old = 0x04;
    return 1;
}

uint64_t virtualQuery(uint64_t addr, uint8_t* mbi, uint64_t len) {
    if (len < 48) return 0;
    std::memset(mbi, 0, 48);
    uint64_t base = addr & ~0xfffull, region = 0x1000;
    uint32_t protect = 0x04, state = 0x1000, type = 0x20000;
    if (Module* m = Runtime::get().moduleAt(addr)) {
        base = m->base;
        region = m->image->size();
        type = 0x1000000;
        protect = 0x40;
    }
    std::memcpy(mbi + 0, &base, 8);
    std::memcpy(mbi + 8, &base, 8);
    std::memcpy(mbi + 16, &protect, 4);
    std::memcpy(mbi + 24, &region, 8);
    std::memcpy(mbi + 32, &state, 4);
    std::memcpy(mbi + 36, &protect, 4);
    std::memcpy(mbi + 40, &type, 4);
    return 48;
}

uint32_t getACP() { return 1252; }
uint32_t getOEMCP() { return 437; }
uint32_t isValidCodePage(uint32_t cp) { return cp == 1252 || cp == 437 || cp == 65001 || cp == 0; }
uint32_t getCPInfo(uint32_t cp, uint8_t* info) {
    std::memset(info, 0, 20);
    uint32_t maxc = cp == 65001 ? 4 : 1;
    std::memcpy(info, &maxc, 4);
    info[4] = '?';
    return 1;
}

int32_t multiByteToWideChar(uint32_t cp, uint32_t, const char* src, int32_t n, char16_t* dst, int32_t dn) {
    std::string in = n < 0 ? std::string(src) + '\0' : std::string(src, size_t(n));
    std::u16string out;
    if (cp == 65001) out = toUtf16(in);
    else
        for (unsigned char c : in) out += char16_t(c);
    if (n < 0 && (out.empty() || out.back() != 0)) out += char16_t(0);
    if (dn == 0) return int32_t(out.size());
    if (int32_t(out.size()) > dn) {
        setLastError(122);
        return 0;
    }
    std::memcpy(dst, out.data(), out.size() * 2);
    return int32_t(out.size());
}

int32_t wideCharToMultiByte(uint32_t cp, uint32_t, const char16_t* src, int32_t n, char* dst, int32_t dn, const char*, uint32_t* usedDefault) {
    std::u16string in = n < 0 ? std::u16string(src) + char16_t(0) : std::u16string(src, size_t(n));
    std::string out;
    if (cp == 65001) {
        std::u16string tmp = in;
        bool nul = !tmp.empty() && tmp.back() == 0;
        if (nul) tmp.pop_back();
        out = toUtf8(tmp.c_str());
        if (nul) out += '\0';
    } else {
        for (char16_t c : in) out += c < 256 ? char(c) : '?';
    }
    if (usedDefault) *usedDefault = 0;
    if (dn == 0) return int32_t(out.size());
    if (int32_t(out.size()) > dn) {
        setLastError(122);
        return 0;
    }
    std::memcpy(dst, out.data(), out.size());
    return int32_t(out.size());
}

int32_t lcMapStringW(const char16_t*, uint32_t flags, const char16_t* src, int32_t n, char16_t* dst, int32_t dn) {
    size_t len = n < 0 ? std::char_traits<char16_t>::length(src) + 1 : size_t(n);
    if (dn == 0) return int32_t(len);
    if (int32_t(len) > dn) return 0;
    for (size_t i = 0; i < len; ++i) {
        char16_t c = src[i];
        if ((flags & 0x100) && c >= 'A' && c <= 'Z') c = char16_t(c + 32);
        if ((flags & 0x200) && c >= 'a' && c <= 'z') c = char16_t(c - 32);
        dst[i] = c;
    }
    return int32_t(len);
}

int32_t compareStringW(uint32_t, uint32_t flags, const char16_t* a, int32_t na, const char16_t* b, int32_t nb) {
    std::u16string x = na < 0 ? std::u16string(a) : std::u16string(a, size_t(na));
    std::u16string y = nb < 0 ? std::u16string(b) : std::u16string(b, size_t(nb));
    if (flags & 1) {
        for (auto& c : x)
            if (c >= 'A' && c <= 'Z') c = char16_t(c + 32);
        for (auto& c : y)
            if (c >= 'A' && c <= 'Z') c = char16_t(c + 32);
    }
    int r = x.compare(y);
    return r < 0 ? 1 : r == 0 ? 2 : 3;
}

uint32_t getStringTypeW(uint32_t type, const char16_t* src, int32_t n, uint16_t* out) {
    size_t len = n < 0 ? std::char_traits<char16_t>::length(src) + 1 : size_t(n);
    for (size_t i = 0; i < len; ++i) {
        char16_t c = src[i];
        uint16_t f = 0;
        if (type == 1) {
            if (c < 128) {
                if (isupper(c)) f |= 0x1;
                if (islower(c)) f |= 0x2;
                if (isdigit(c)) f |= 0x4;
                if (isspace(c)) f |= 0x8;
                if (ispunct(c)) f |= 0x10;
                if (iscntrl(c)) f |= 0x20;
                if (c == ' ' || c == '\t') f |= 0x40;
                if (isxdigit(c)) f |= 0x80;
                if (isalpha(c)) f |= 0x100;
            } else {
                f = 0x100;
            }
            f |= 0x200;
        }
        out[i] = f;
    }
    return 1;
}

int32_t getUserDefaultLocaleName(char16_t* buf, int32_t n) {
    static const char16_t name[] = u"en-US";
    if (n < 6) return 0;
    std::memcpy(buf, name, sizeof name);
    return 6;
}
uint16_t getUserDefaultUILanguage() { return 0x409; }

const char16_t* environmentBlock() {
    static std::u16string block = [] {
        std::u16string b;
        for (const char* e : {"APPDATA=C:\\Users\\Thor\\AppData\\Roaming", "LOCALAPPDATA=C:\\Users\\Thor\\AppData\\Local",
                              "USERPROFILE=C:\\Users\\Thor", "SystemRoot=C:\\Windows", "TEMP=C:\\Users\\Thor\\AppData\\Local\\Temp",
                              "TMP=C:\\Users\\Thor\\AppData\\Local\\Temp"}) {
            b += toUtf16(e);
            b += char16_t(0);
        }
        b += char16_t(0);
        return b;
    }();
    return block.c_str();
}
const char16_t* getEnvironmentStringsW() { return environmentBlock(); }
uint32_t freeEnvironmentStringsW(const char16_t*) { return 1; }
uint32_t setEnvironmentVariableW(const char16_t*, const char16_t*) { return 1; }

const char* getCommandLineA() {
    static std::string s = std::string("\"") + kInstallDir + "tomb123.exe\"" + (commandLineArgs().empty() ? "" : " " + commandLineArgs());
    return s.c_str();
}
const char16_t* getCommandLineW() {
    static std::u16string s = toUtf16(getCommandLineA());
    return s.c_str();
}

constexpr uint64_t kStdIn = 0x11, kStdOut = 0x12, kStdErr = 0x13;
uint64_t getStdHandle(uint32_t which) {
    switch (int32_t(which)) {
    case -10: return kStdIn;
    case -11: return kStdOut;
    case -12: return kStdErr;
    default: return ~0ull;
    }
}
uint32_t setStdHandle(uint32_t, uint64_t) { return 1; }

struct File : Object {
    int fd = -1;
    std::string path;
    ~File() override {
        if (fd >= 0) close(fd);
    }
};

uint32_t getFileType(uint64_t h) {
    if (h == kStdIn || h == kStdOut || h == kStdErr) return 2;
    return std::dynamic_pointer_cast<File>(handles().get(h)) ? 1 : 0;
}
uint32_t getConsoleMode(uint64_t, uint32_t*) { return 0; }
uint32_t getConsoleOutputCP() { return 65001; }
uint32_t writeConsoleW(uint64_t, const char16_t* s, uint32_t n, uint32_t* written, void*) {
    fprintf(stderr, "%s", toUtf8(std::u16string(s, n).c_str()).c_str());
    if (written) *written = n;
    return 1;
}
uint32_t readConsoleW(uint64_t, void*, uint32_t, uint32_t*, void*) { return 0; }

uint64_t createFileW(const char16_t* name, uint32_t access, uint32_t, void*, uint32_t disposition, uint32_t, uint64_t) {
    std::string win = toUtf8(name);
    std::string path = paths().toHost(win);
    if (path.empty()) {
        setLastError(2);
        return ~0ull;
    }
    int flags = 0;
    bool wr = access & (0x40000000u | 0x10000000u);
    bool rd = access & (0x80000000u | 0x10000000u);
    flags = wr && rd ? O_RDWR : wr ? O_WRONLY : O_RDONLY;
    switch (disposition) {
    case 1: flags |= O_CREAT | O_EXCL; break;
    case 2: flags |= O_CREAT | O_TRUNC; break;
    case 4: flags |= O_CREAT; break;
    case 5: flags |= O_TRUNC; break;
    default: break;
    }
    if (flags & O_CREAT) fs::create_directories(fs::path(path).parent_path());
    int fd = open(path.c_str(), flags | O_CLOEXEC, 0644);
    if (getenv("XRT_TRACE_FILES")) fprintf(stderr, "xrt: CreateFile %s -> %s %s\n", win.c_str(), path.c_str(), fd >= 0 ? "ok" : "FAIL");
    if (fd < 0) {
        setLastError(errno == ENOENT ? 2 : errno == EEXIST ? 80 : 5);
        return ~0ull;
    }
    if (auto& cb = win32::onFileOpened()) cb(win);
    auto f = std::make_shared<File>();
    f->fd = fd;
    f->path = path;
    if (disposition == 2 || disposition == 4) setLastError(0);
    return handles().add(f);
}

uint32_t readFile(uint64_t h, void* buf, uint32_t n, uint32_t* got, void* overlapped) {
    auto f = std::dynamic_pointer_cast<File>(handles().get(h));
    if (!f || overlapped) {
        setLastError(6);
        return 0;
    }
    ssize_t r = read(f->fd, buf, n);
    if (r < 0) return 0;
    if (got) *got = uint32_t(r);
    return 1;
}

uint32_t writeFile(uint64_t h, const void* buf, uint32_t n, uint32_t* put, void* overlapped) {
    if (h == kStdOut || h == kStdErr) {
        fwrite(buf, 1, n, stderr);
        if (put) *put = n;
        return 1;
    }
    auto f = std::dynamic_pointer_cast<File>(handles().get(h));
    if (!f || overlapped) {
        setLastError(6);
        return 0;
    }
    ssize_t r = write(f->fd, buf, n);
    if (r < 0) return 0;
    if (put) *put = uint32_t(r);
    return 1;
}

uint32_t setFilePointerEx(uint64_t h, int64_t dist, int64_t* newPos, uint32_t method) {
    auto f = std::dynamic_pointer_cast<File>(handles().get(h));
    if (!f) return 0;
    off_t r = lseek(f->fd, dist, method == 0 ? SEEK_SET : method == 1 ? SEEK_CUR : SEEK_END);
    if (r < 0) return 0;
    if (newPos) *newPos = r;
    return 1;
}

uint32_t getFileSizeEx(uint64_t h, int64_t* size) {
    auto f = std::dynamic_pointer_cast<File>(handles().get(h));
    if (!f) return 0;
    struct stat st;
    if (fstat(f->fd, &st) != 0) return 0;
    *size = st.st_size;
    return 1;
}

uint32_t flushFileBuffers(uint64_t h) {
    auto f = std::dynamic_pointer_cast<File>(handles().get(h));
    if (f) fsync(f->fd);
    return 1;
}

uint32_t setEndOfFile(uint64_t h) {
    auto f = std::dynamic_pointer_cast<File>(handles().get(h));
    if (!f) return 0;
    off_t pos = lseek(f->fd, 0, SEEK_CUR);
    return ftruncate(f->fd, pos) == 0;
}

uint32_t getOverlappedResult(uint64_t, void*, uint32_t*, uint32_t) {
    setLastError(6);
    return 0;
}
uint32_t getOverlappedResultEx(uint64_t, void*, uint32_t*, uint32_t, uint32_t) {
    setLastError(6);
    return 0;
}
uint32_t cancelIo(uint64_t) { return 1; }

uint32_t createDirectoryW(const char16_t* name, void*) {
    std::string path = paths().toHost(toUtf8(name));
    std::error_code ec;
    if (fs::exists(path)) {
        setLastError(183);
        return 0;
    }
    return fs::create_directories(path, ec) ? 1 : 0;
}

struct Find : Object {
    std::vector<fs::directory_entry> entries;
    size_t next = 0;
};

void fillFindData(const fs::directory_entry& e, uint8_t* out) {
    std::memset(out, 0, 592);
    uint32_t attrs = e.is_directory() ? 0x10 : 0x80;
    std::memcpy(out, &attrs, 4);
    uint64_t size = e.is_directory() ? 0 : e.file_size();
    uint32_t hi = uint32_t(size >> 32), lo = uint32_t(size);
    std::memcpy(out + 28, &hi, 4);
    std::memcpy(out + 32, &lo, 4);
    std::u16string n = toUtf16(e.path().filename().string());
    std::memcpy(out + 44, n.data(), std::min<size_t>(n.size(), 259) * 2);
}

uint64_t findFirstFileExW(const char16_t* pattern, uint32_t, uint8_t* data, uint32_t, void*, uint32_t) {
    std::string win = toUtf8(pattern);
    for (char& c : win)
        if (c == '/') c = '\\';
    size_t slash = win.find_last_of('\\');
    std::string dirWin = slash == std::string::npos ? "" : win.substr(0, slash);
    std::string glob = lower(slash == std::string::npos ? win : win.substr(slash + 1));
    std::string dir = paths().toHost(dirWin.empty() ? "." : dirWin);
    auto f = std::make_shared<Find>();
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(dir, ec)) {
        std::string n = lower(e.path().filename().string());
        if (fnmatch(glob.c_str(), n.c_str(), 0) == 0) f->entries.push_back(e);
    }
    if (f->entries.empty()) {
        setLastError(2);
        return ~0ull;
    }
    fillFindData(f->entries[0], data);
    f->next = 1;
    return handles().add(f);
}

uint32_t findNextFileW(uint64_t h, uint8_t* data) {
    auto f = std::dynamic_pointer_cast<Find>(handles().get(h));
    if (!f || f->next >= f->entries.size()) {
        setLastError(18);
        return 0;
    }
    fillFindData(f->entries[f->next++], data);
    return 1;
}

uint32_t findClose(uint64_t h) {
    handles().close(h);
    return 1;
}

}

std::function<void(const std::string&)>& win32::onFileOpened() {
    static std::function<void(const std::string&)> f;
    return f;
}

std::string& win32::commandLineArgs() {
    static std::string args;
    return args;
}

std::map<uint64_t, std::string>& win32::nativeDllNames() {
    static std::map<uint64_t, std::string> m;
    return m;
}

bool win32::nativeExportExists(const std::string& dll, const std::string& name) {
    return Runtime::get().nativeExportExists(dll, name);
}

void registerKernel32(Runtime& rt) {
    const char* k = "kernel32.dll";
    rt.def<heapAlloc>(k, "HeapAlloc");
    rt.def<heapFree>(k, "HeapFree");
    rt.def<heapReAlloc>(k, "HeapReAlloc");
    rt.def<heapSize>(k, "HeapSize");
    rt.def<getProcessHeap>(k, "GetProcessHeap");
    rt.def<initCrit>(k, "InitializeCriticalSection");
    rt.def<initCritSpin>(k, "InitializeCriticalSectionAndSpinCount");
    rt.def<initCritEx>(k, "InitializeCriticalSectionEx");
    rt.def<enterCrit>(k, "EnterCriticalSection");
    rt.def<leaveCrit>(k, "LeaveCriticalSection");
    rt.def<deleteCrit>(k, "DeleteCriticalSection");
    rt.def<acquireSrw>(k, "AcquireSRWLockExclusive");
    rt.def<releaseSrw>(k, "ReleaseSRWLockExclusive");
    rt.def<wakeAllCv>(k, "WakeAllConditionVariable");
    rt.def<sleepCvSrw>(k, "SleepConditionVariableSRW");
    rt.def<createEventW>(k, "CreateEventW");
    rt.def<setEvent>(k, "SetEvent");
    rt.def<resetEvent>(k, "ResetEvent");
    rt.def<createSemaphoreA>(k, "CreateSemaphoreA");
    rt.def<createSemaphoreW>(k, "CreateSemaphoreW");
    rt.def<releaseSemaphore>(k, "ReleaseSemaphore");
    rt.def<waitForSingleObject>(k, "WaitForSingleObject");
    rt.def<closeHandle>(k, "CloseHandle");
    rt.def<createThread>(k, "CreateThread");
    rt.def<resumeThread>(k, "ResumeThread");
    rt.def<exitThread>(k, "ExitThread");
    rt.def<freeLibraryAndExitThread>(k, "FreeLibraryAndExitThread");
    rt.def<terminateThread>(k, "TerminateThread");
    rt.def<getCurrentThread>(k, "GetCurrentThread");
    rt.def<setThreadPriority>(k, "SetThreadPriority");
    rt.def<tlsAlloc>(k, "TlsAlloc");
    rt.def<tlsFree>(k, "TlsFree");
    rt.def<tlsGetValue>(k, "TlsGetValue");
    rt.def<tlsSetValue>(k, "TlsSetValue");
    rt.def<flsAlloc>(k, "FlsAlloc");
    rt.def<flsFree>(k, "FlsFree");
    rt.def<flsGetValue>(k, "FlsGetValue");
    rt.def<flsSetValue>(k, "FlsSetValue");
    rt.def<getLastError>(k, "GetLastError");
    rt.def<setLastErrorApi>(k, "SetLastError");
    rt.def<sleepMs>(k, "Sleep");
    rt.def<qpc>(k, "QueryPerformanceCounter");
    rt.def<qpf>(k, "QueryPerformanceFrequency");
    rt.def<getSystemTimeAsFileTime>(k, "GetSystemTimeAsFileTime");
    rt.def<getSystemTimeAsFileTime>(k, "GetSystemTimePreciseAsFileTime");
    rt.def<getCurrentProcessId>(k, "GetCurrentProcessId");
    rt.def<getCurrentThreadId>(k, "GetCurrentThreadId");
    rt.def<getCurrentProcess>(k, "GetCurrentProcess");
    rt.def<terminateProcess>(k, "TerminateProcess");
    rt.def<exitProcess>(k, "ExitProcess");
    rt.def<isDebuggerPresent>(k, "IsDebuggerPresent");
    rt.def<isProcessorFeaturePresent>(k, "IsProcessorFeaturePresent");
    rt.def<initializeSListHead>(k, "InitializeSListHead");
    rt.def<interlockedFlushSList>(k, "InterlockedFlushSList");
    rt.def<encodePointer>(k, "EncodePointer");
    rt.def<encodePointer>(k, "DecodePointer");
    rt.def<getStartupInfoW>(k, "GetStartupInfoW");
    rt.def<loadLibraryA>(k, "LoadLibraryA");
    rt.def<loadLibraryExA>(k, "LoadLibraryExA");
    rt.def<loadLibraryExW>(k, "LoadLibraryExW");
    rt.def<freeLibrary>(k, "FreeLibrary");
    rt.def<getProcAddress>(k, "GetProcAddress");
    rt.def<getModuleHandleA>(k, "GetModuleHandleA");
    rt.def<getModuleHandleW>(k, "GetModuleHandleW");
    rt.def<getModuleHandleExW>(k, "GetModuleHandleExW");
    rt.def<getModuleFileNameW>(k, "GetModuleFileNameW");
    rt.def<rtlPcToFileHeader>(k, "RtlPcToFileHeader");
    rt.def<rtlCaptureContext>(k, "RtlCaptureContext");
    rt.def<rtlLookupFunctionEntry>(k, "RtlLookupFunctionEntry");
    rt.def<rtlVirtualUnwind>(k, "RtlVirtualUnwind");
    rt.def<rtlUnwindEx>(k, "RtlUnwindEx");
    rt.def<raiseException>(k, "RaiseException");
    rt.def<unhandledExceptionFilter>(k, "UnhandledExceptionFilter");
    rt.def<setUnhandledExceptionFilter>(k, "SetUnhandledExceptionFilter");
    rt.def<getSystemInfo>(k, "GetSystemInfo");
    rt.def<virtualProtect>(k, "VirtualProtect");
    rt.def<virtualQuery>(k, "VirtualQuery");
    rt.def<getACP>(k, "GetACP");
    rt.def<getOEMCP>(k, "GetOEMCP");
    rt.def<isValidCodePage>(k, "IsValidCodePage");
    rt.def<getCPInfo>(k, "GetCPInfo");
    rt.def<multiByteToWideChar>(k, "MultiByteToWideChar");
    rt.def<wideCharToMultiByte>(k, "WideCharToMultiByte");
    rt.def<lcMapStringW>(k, "LCMapStringW");
    rt.def<compareStringW>(k, "CompareStringW");
    rt.def<getStringTypeW>(k, "GetStringTypeW");
    rt.def<getUserDefaultLocaleName>(k, "GetUserDefaultLocaleName");
    rt.def<getUserDefaultUILanguage>(k, "GetUserDefaultUILanguage");
    rt.def<getEnvironmentStringsW>(k, "GetEnvironmentStringsW");
    rt.def<freeEnvironmentStringsW>(k, "FreeEnvironmentStringsW");
    rt.def<setEnvironmentVariableW>(k, "SetEnvironmentVariableW");
    rt.def<getCommandLineA>(k, "GetCommandLineA");
    rt.def<getCommandLineW>(k, "GetCommandLineW");
    rt.def<getStdHandle>(k, "GetStdHandle");
    rt.def<setStdHandle>(k, "SetStdHandle");
    rt.def<getFileType>(k, "GetFileType");
    rt.def<getConsoleMode>(k, "GetConsoleMode");
    rt.def<getConsoleOutputCP>(k, "GetConsoleOutputCP");
    rt.def<writeConsoleW>(k, "WriteConsoleW");
    rt.def<readConsoleW>(k, "ReadConsoleW");
    rt.def<createFileW>(k, "CreateFileW");
    rt.def<readFile>(k, "ReadFile");
    rt.def<writeFile>(k, "WriteFile");
    rt.def<setFilePointerEx>(k, "SetFilePointerEx");
    rt.def<getFileSizeEx>(k, "GetFileSizeEx");
    rt.def<flushFileBuffers>(k, "FlushFileBuffers");
    rt.def<setEndOfFile>(k, "SetEndOfFile");
    rt.def<getOverlappedResult>(k, "GetOverlappedResult");
    rt.def<getOverlappedResultEx>(k, "GetOverlappedResultEx");
    rt.def<cancelIo>(k, "CancelIo");
    rt.def<createDirectoryW>(k, "CreateDirectoryW");
    rt.def<findFirstFileExW>(k, "FindFirstFileExW");
    rt.def<findNextFileW>(k, "FindNextFileW");
    rt.def<findClose>(k, "FindClose");
}

}
