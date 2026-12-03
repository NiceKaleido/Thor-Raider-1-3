#pragma once

#include "xrt/abi.h"
#include "xlate/image.h"
#include "xlate/pe.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <shared_mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace xrt {

struct Module {
    std::string name;
    std::string path;
    std::string prefix;
    std::unique_ptr<xlate::PeImage> pe;
    std::unique_ptr<xlate::MappedImage> image;
    uint64_t base = 0;
    uint64_t preferredBase = 0;
    uint32_t tlsIndex = UINT32_MAX;
    bool translated = false;
    bool attached = false;
    uint64_t rt(uint64_t preferredVa) const { return base + (preferredVa - preferredBase); }
    bool contains(uint64_t a) const { return a >= base && a < base + image->size(); }
    uint64_t exportAddress(const std::string& symbol) const;
};

struct GuestThread {
    CpuState state{};
    std::vector<uint8_t> stack;
    uint8_t* teb = nullptr;
    uint32_t id = 0;
    std::vector<uint64_t> tlsSlots = std::vector<uint64_t>(1088, 0);
    std::vector<uint64_t> flsSlots = std::vector<uint64_t>(128, 0);
    std::vector<void*> tlsBlocks;
    static GuestThread* current();
    static GuestThread& ensure();
    ~GuestThread();
};

struct TranslationOptions {
    std::string cacheDir;
    std::string triple;
    std::string cpu;
    unsigned jobs = 0;
    std::map<std::string, std::set<uint32_t>> hookRvas;
    std::function<void(const std::string& module, double progress)> progress;
};

class Runtime {
public:
    static Runtime& get();

    void defineExport(const std::string& dll, const std::string& name, HostFn fn);
    template <auto F> void def(const std::string& dll, const std::string& name) { defineExport(dll, name, thunk<F>()); }
    uint64_t resolveImport(const std::string& dll, const std::string& name);
    bool hasNativeDll(const std::string& dll) const;
    bool nativeExportExists(const std::string& dll, const std::string& name) const;
    void declareNativeDll(const std::string& dll);

    void setTranslationOptions(TranslationOptions o) { topts_ = std::move(o); }
    const TranslationOptions& translationOptions() const { return topts_; }
    void setSearchRoot(const std::string& root) { root_ = root; }
    const std::string& searchRoot() const { return root_; }

    Module* loadModule(const std::string& path, std::string* error);
    Module* moduleByName(const std::string& name);
    Module* moduleAt(uint64_t address);
    Module* mainModule() { return modules_.empty() ? nullptr : modules_.front().get(); }
    const std::vector<std::unique_ptr<Module>>& modules() const { return modules_; }

    void registerFunction(uint64_t guest, HostFn fn);
    void registerLifted(uint64_t guest, HostFn fn);
    bool setHook(const std::string& module, uint32_t rva, HostFn fn);
    uint64_t guestForHostPc(uintptr_t pc) const;
    void installCrashHandler();
    uint64_t newVirtualThunk(HostFn fn, const std::string& label) { return newThunk(fn, label); }
    std::string thunkLabel(uint64_t a);
    HostFn lookup(uint64_t guest) const;
    std::string describe(uint64_t address);

    uint64_t callGuest(uint64_t address, std::initializer_list<uint64_t> args);
    uint64_t startProcess(Module& exe);
    [[noreturn]] void fatal(const char* fmt, ...);

    void attachThread(GuestThread& t);
    void detachThread(GuestThread& t);
    uint8_t* peb() { return peb_; }

    std::atomic<uint32_t> nextThreadId{1000};

private:
    Runtime();
    bool bindImports(Module& m, std::string* error);
    bool translate(Module& m, std::string* error);
    void hookGameEntry(Module& m);
    void runTlsCallbacks(Module& m, uint32_t reason);
    void setupTls(Module& m);
    uint64_t newThunk(HostFn fn, const std::string& label);

    std::vector<std::unique_ptr<Module>> modules_;
    std::map<std::string, std::map<std::string, HostFn>> exports_;
    std::map<std::string, uint64_t> thunkByName_;
    mutable std::shared_mutex tableMutex_;
    std::unordered_map<uint64_t, HostFn> table_;
    // Lock-free mirror of table_ for lookup(), the hot path of every indirect
    // call and jump. Written only under tableMutex_ (publish()); readers use
    // acquire loads. Growing publishes a new table and keeps the old one alive.
    struct FlatTable {
        size_t mask;
        size_t used;
        std::unique_ptr<std::atomic<uint64_t>[]> keys;
        std::unique_ptr<std::atomic<HostFn>[]> fns;
    };
    std::atomic<FlatTable*> flat_{nullptr};
    std::vector<std::unique_ptr<FlatTable>> flatTables_;
    void publish(uint64_t guest, HostFn fn);
    std::unordered_map<uint64_t, std::string> thunkLabels_;
    std::map<uintptr_t, uint64_t> hostToGuest_;
    std::map<uint64_t, HostFn> hookOriginals_;
    uint8_t* thunkArea_ = nullptr;
    size_t thunkCount_ = 0;
    uint8_t* peb_ = nullptr;
    TranslationOptions topts_;
    std::string root_;
    std::recursive_mutex loadMutex_;
    struct Jit;
    Jit* jit_ = nullptr;
};

bool pretranslate(const std::string& path, const TranslationOptions& opts, std::string* error);
size_t pruneTranslationCache(const std::string& cacheDir);
int currentGame();
void registerKernel32(Runtime& rt);
void registerStubs(Runtime& rt);
void registerSteam(Runtime& rt);
void registerUser32(Runtime& rt);
void registerOpenGL(Runtime& rt);
void registerWinmm(Runtime& rt);

std::string toUtf8(const char16_t* s);
std::u16string toUtf16(const std::string& s);
std::string lower(std::string s);

}
