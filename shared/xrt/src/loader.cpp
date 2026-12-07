#include "xrt/runtime.h"

#include "xlate/compile.h"
#include "xlate/discover.h"
#include "xlate/lift.h"

#include <llvm/ExecutionEngine/Orc/AbsoluteSymbols.h>
#include <llvm/ExecutionEngine/Orc/LLJIT.h>
#include <llvm/IR/Verifier.h>
#include <llvm/Support/MemoryBuffer.h>
#include <llvm/Support/raw_ostream.h>
#include <llvm/TargetParser/Host.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cinttypes>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <set>
#include <thread>

extern "C" {
void xrt_dispatch(xlate::CpuState*, uint64_t);
void xrt_trap(xlate::CpuState*, uint64_t, int);
void xrt_unimplemented(xlate::CpuState*, uint64_t, int);
void xrt_helper(xlate::CpuState*, int, uint64_t);
uint64_t xrt_string(xlate::CpuState*, int, int);
__int128 __divti3(__int128, __int128);
unsigned __int128 __udivti3(unsigned __int128, unsigned __int128);
__int128 __modti3(__int128, __int128);
unsigned __int128 __umodti3(unsigned __int128, unsigned __int128);
}

namespace xrt {

namespace fs = std::filesystem;
using namespace xlate;

namespace {

constexpr const char* kTranslatorVersion = "xlate-3";
uint32_t gNextTlsIndex = 0;

uint64_t fnv(const std::vector<uint8_t>& data) {
    uint64_t h = 1469598103934665603ull;
    for (uint8_t c : data) {
        h ^= c;
        h *= 1099511628211ull;
    }
    return h;
}

std::string sanitize(std::string s) {
    for (char& c : s)
        if (!isalnum(static_cast<unsigned char>(c))) c = '_';
    return s;
}

}

std::string hostFeatures() {
    std::string f;
    auto host = llvm::sys::getHostCPUFeatures();
    for (const auto& [k, v] : host) {
        if (!f.empty()) f += ",";
        f += (v ? "+" : "-") + k.str();
    }
    for (const char* k : {"sve", "sve2", "sve2-aes", "sve2-sha3", "sve2-sm4", "sve2-bitperm", "sve2p1", "sme", "sme2"}) {
        auto it = host.find(k);
        if (it == host.end() || !it->second) {
            if (!f.empty()) f += ",";
            f += std::string("-") + k;
        }
    }
    return f;
}

uint64_t hashString(const std::string& s) {
    uint64_t h = 1469598103934665603ull;
    for (unsigned char c : s) {
        h ^= c;
        h *= 1099511628211ull;
    }
    return h;
}

std::mutex gKeysMu;
std::set<std::string> gKeysInUse;

bool buildObjects(const PeImage& pe, const std::string& name, const std::string& prefix, const DiscoveryResult& disc,
                  const TranslationOptions& topts, const std::string& triple, const std::string& cpu,
                  std::vector<fs::path>& objects, std::string* error) {
    LiftOptions lo;
    lo.prefix = prefix;
    std::string hookKey;
    // Hook lists for this exact build ("<name>@<PE time stamp>") and for the module name in general.
    uint32_t stamp = 0;
    if (pe.file().size() >= 0x40) {
        uint32_t lfanew;
        std::memcpy(&lfanew, pe.file().data() + 0x3c, 4);
        if (uint64_t(lfanew) + 12 <= pe.file().size()) std::memcpy(&stamp, pe.file().data() + lfanew + 8, 4);
    }
    char stampKey[16];
    snprintf(stampKey, sizeof stampKey, "@%08x", stamp);
    std::set<uint32_t> hookSet;
    for (const std::string& k : {lower(name) + stampKey, lower(name)})
        if (auto it = topts.hookRvas.find(k); it != topts.hookRvas.end()) hookSet.insert(it->second.begin(), it->second.end());
    for (uint32_t r : hookSet) {
        lo.dispatchTargets.insert(pe.imageBase() + r);
        hookKey += std::to_string(r) + ",";
    }
    std::string features = hostFeatures();
    char key[192];
    snprintf(key, sizeof key, "%s-%016" PRIx64 "-%s-%s-%s-%08" PRIx64, prefix.c_str(), fnv(pe.file()), kTranslatorVersion,
             triple.c_str(), cpu.c_str(), hashString(features + "|" + hookKey) & 0xffffffffull);
    fs::path dir = fs::path(topts.cacheDir.empty() ? fs::temp_directory_path().string() : topts.cacheDir) / key;
    {
        std::lock_guard g(gKeysMu);
        gKeysInUse.insert(key);
    }
    fs::path manifest = dir / "manifest.txt";
    if (fs::exists(manifest)) {
        std::ifstream in(manifest);
        std::string line;
        while (std::getline(in, line))
            if (!line.empty()) objects.push_back(dir / line);
    } else {
        fs::create_directories(dir);
        std::vector<const Function*> fns;
        for (auto& [a, f] : disc.functions) fns.push_back(&f);
        std::sort(fns.begin(), fns.end(), [](auto* x, auto* y) { return x->instructions > y->instructions; });
        unsigned jobs = topts.jobs ? topts.jobs : std::max(1u, std::thread::hardware_concurrency());
        unsigned chunks = std::min<unsigned>(unsigned(fns.size()), jobs * 6);
        std::vector<std::vector<const Function*>> parts(chunks);
        std::vector<uint64_t> load(chunks, 0);
        for (const Function* f : fns) {
            size_t best = size_t(std::min_element(load.begin(), load.end()) - load.begin());
            parts[best].push_back(f);
            load[best] += f->instructions + 50;
        }
        std::atomic<unsigned> next{0}, done{0};
        std::atomic<bool> failed{false};
        std::mutex errMu;
        std::string firstError;
        auto worker = [&]() {
            for (;;) {
                unsigned c = next++;
                if (c >= chunks) return;
                llvm::LLVMContext ctx;
                Lifter lifter(ctx, pe, disc, lo);
                auto mod = std::make_unique<llvm::Module>(prefix + "_" + std::to_string(c), ctx);
                for (const Function* f : parts[c]) lifter.liftFunction(*mod, *f);
                CompileOptions co;
                co.triple = triple;
                co.cpu = cpu;
                co.features = features;
                CompileResult cr;
                if (!compileModule(*mod, co, cr)) {
                    std::lock_guard g(errMu);
                    if (firstError.empty()) firstError = cr.error;
                    failed = true;
                    return;
                }
                std::ofstream out(dir / ("chunk" + std::to_string(c) + ".o"), std::ios::binary);
                out.write(cr.object.data(), std::streamsize(cr.object.size()));
                unsigned d = ++done;
                if (topts.progress) topts.progress(name, double(d) / double(chunks));
            }
        };
        std::vector<std::thread> threads;
        for (unsigned j = 0; j < jobs; ++j) threads.emplace_back(worker);
        for (auto& t : threads) t.join();
        if (failed) {
            if (error) *error = "translation failed: " + firstError;
            fs::remove_all(dir);
            return false;
        }
        std::ofstream mf(manifest);
        for (unsigned c = 0; c < chunks; ++c) {
            mf << "chunk" << c << ".o\n";
            objects.push_back(dir / ("chunk" + std::to_string(c) + ".o"));
        }
    }
    return true;
}

struct Runtime::Jit {
    std::unique_ptr<llvm::orc::LLJIT> jit;
    bool runtimeDefined = false;
};

Module* Runtime::loadModule(const std::string& path, std::string* error) {
    std::lock_guard lock(loadMutex_);
    std::string name = fs::path(path).filename().string();
    if (Module* m = moduleByName(name)) return m;
    auto pe = PeImage::load(path, error);
    if (!pe) return nullptr;
    auto m = std::make_unique<Module>();
    m->name = name;
    m->path = path;
    m->prefix = sanitize(lower(fs::path(path).stem().string()));
    m->pe = std::make_unique<PeImage>(std::move(*pe));
    m->image = MappedImage::map(*m->pe, error);
    if (!m->image) return nullptr;
    m->base = m->image->base();
    m->preferredBase = m->pe->imageBase();
    Module* mp = m.get();
    modules_.push_back(std::move(m));
    if (!bindImports(*mp, error)) return nullptr;
    setupTls(*mp);
    if (!translate(*mp, error)) return nullptr;
    if (GuestThread* t = GuestThread::current()) attachThread(*t);
    if (mp->pe->isDll()) {
        runTlsCallbacks(*mp, 1);
        if (mp->pe->entryRva()) callGuest(mp->base + mp->pe->entryRva(), {mp->base, 1, 0});
        mp->attached = true;
    }
    return mp;
}

uint64_t Runtime::startProcess(Module& exe) {
    GuestThread::ensure();
    attachThread(*GuestThread::current());
    std::memcpy(peb_ + 0x10, &exe.base, 8);
    runTlsCallbacks(exe, 1);
    exe.attached = true;
    return callGuest(exe.base + exe.pe->entryRva(), {});
}

bool Runtime::bindImports(Module& m, std::string*) {
    auto bind = [&](const Import& imp) {
        uint64_t target = 0;
        std::string dllName = imp.dll;
        if (!hasNativeDll(dllName)) {
            if (Module* g = moduleByName(dllName)) target = g->exportAddress(imp.name);
        }
        if (!target) target = resolveImport(dllName, imp.name);
        std::memcpy(reinterpret_cast<void*>(m.base + imp.iatRva), &target, 8);
    };
    for (const auto& imp : m.pe->imports()) bind(imp);
    for (const auto& imp : m.pe->delayImports()) bind(imp);
    return true;
}

void Runtime::setupTls(Module& m) {
    if (!m.pe->tls()) return;
    m.tlsIndex = gNextTlsIndex++;
    uint32_t idx = m.tlsIndex;
    std::memcpy(reinterpret_cast<void*>(m.rt(m.pe->tls()->indexAddress)), &idx, 4);
}

void Runtime::attachThread(GuestThread& t) {
    uint64_t arrayPtr = 0;
    std::memcpy(&arrayPtr, t.teb + 0x58, 8);
    if (!arrayPtr) {
        arrayPtr = reinterpret_cast<uint64_t>(calloc(64, 8));
        std::memcpy(t.teb + 0x58, &arrayPtr, 8);
    }
    auto* array = reinterpret_cast<uint64_t*>(arrayPtr);
    for (auto& m : modules_) {
        if (m->tlsIndex == UINT32_MAX || array[m->tlsIndex]) continue;
        const auto& tls = *m->pe->tls();
        size_t raw = size_t(tls.endRaw - tls.startRaw);
        size_t total = raw + tls.zeroFill;
        auto* block = static_cast<uint8_t*>(calloc(1, std::max<size_t>(total, 16) + 64));
        std::memcpy(block, reinterpret_cast<void*>(m->rt(tls.startRaw)), raw);
        t.tlsBlocks.push_back(block);
        array[m->tlsIndex] = reinterpret_cast<uint64_t>(block);
    }
}

void Runtime::detachThread(GuestThread&) {}

void Runtime::runTlsCallbacks(Module& m, uint32_t reason) {
    if (!m.pe->tls() || !m.pe->tls()->callbacks) return;
    for (uint64_t p = m.rt(m.pe->tls()->callbacks);; p += 8) {
        uint64_t cb = 0;
        std::memcpy(&cb, reinterpret_cast<void*>(p), 8);
        if (!cb) break;
        callGuest(cb, {m.base, reason, 0});
    }
}

size_t pruneTranslationCache(const std::string& cacheDir) {
    std::lock_guard g(gKeysMu);
    size_t removed = 0;
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(cacheDir, ec)) {
        if (!e.is_directory() || gKeysInUse.count(e.path().filename().string())) continue;
        fs::remove_all(e.path(), ec);
        ++removed;
    }
    return removed;
}

bool pretranslate(const std::string& path, const TranslationOptions& topts, std::string* error) {
    initializeTargets();
    auto pe = PeImage::load(path, error);
    if (!pe) return false;
    std::string triple = topts.triple.empty() ? llvm::sys::getProcessTriple() : topts.triple;
    std::string cpu = topts.cpu.empty() ? llvm::sys::getHostCPUName().str() : topts.cpu;
    std::string prefix = sanitize(lower(fs::path(path).stem().string()));
    DiscoveryResult disc = discover(*pe);
    std::vector<fs::path> objects;
    return buildObjects(*pe, fs::path(path).filename().string(), prefix, disc, topts, triple, cpu, objects, error);
}

namespace {

std::atomic<int> gCurrentGame{0};
HostFn gGameRun[4] = {};

template <int N> void gameRun(CpuState* s) {
    gCurrentGame = N;
    fprintf(stderr, "xrt: entering game %d\n", N);
    gGameRun[N](s);
}

}

int currentGame() { return gCurrentGame.load(); }

void Runtime::hookGameEntry(Module& m) {
    std::string n = lower(m.name);
    int game = n == "tomb1.dll" ? 1 : n == "tomb2.dll" ? 2 : n == "tomb3.dll" ? 3 : 0;
    if (!game) return;
    uint64_t run = m.exportAddress("run");
    HostFn orig = run ? lookup(run) : nullptr;
    if (!orig) return;
    gGameRun[game] = orig;
    static const HostFn wrappers[4] = {nullptr, &gameRun<1>, &gameRun<2>, &gameRun<3>};
    registerFunction(run, wrappers[game]);
}

bool Runtime::translate(Module& m, std::string* error) {
    using clock = std::chrono::steady_clock;
    auto t0 = clock::now();
    if (!jit_) {
        initializeTargets();
        jit_ = new Jit();
        auto j = llvm::orc::LLJITBuilder().create();
        if (!j) {
            if (error) *error = llvm::toString(j.takeError());
            return false;
        }
        jit_->jit = std::move(*j);
    }
    auto& jit = *jit_->jit;
    std::string triple = topts_.triple.empty() ? llvm::sys::getProcessTriple() : topts_.triple;
    std::string cpu = topts_.cpu.empty() ? llvm::sys::getHostCPUName().str() : topts_.cpu;

    llvm::orc::SymbolMap syms;
    auto add = [&](const std::string& name, const void* p) {
        syms[jit.mangleAndIntern(name)] = {llvm::orc::ExecutorAddr::fromPtr(p), llvm::JITSymbolFlags::Exported};
    };
    if (!jit_->runtimeDefined) {
        add("xrt_dispatch", reinterpret_cast<const void*>(&xrt_dispatch));
        add("xrt_trap", reinterpret_cast<const void*>(&xrt_trap));
        add("xrt_unimplemented", reinterpret_cast<const void*>(&xrt_unimplemented));
        add("xrt_helper", reinterpret_cast<const void*>(&xrt_helper));
        add("xrt_string", reinterpret_cast<const void*>(&xrt_string));
        add("__divti3", reinterpret_cast<const void*>(&__divti3));
        add("__udivti3", reinterpret_cast<const void*>(&__udivti3));
        add("__modti3", reinterpret_cast<const void*>(&__modti3));
        add("__umodti3", reinterpret_cast<const void*>(&__umodti3));
        add("memcpy", reinterpret_cast<const void*>(&memcpy));
        add("memset", reinterpret_cast<const void*>(&memset));
        add("memmove", reinterpret_cast<const void*>(&memmove));
        jit_->runtimeDefined = true;
    }
    LiftOptions lo;
    lo.prefix = m.prefix;
    add(imageBaseName(lo), &m.base);
    if (auto e = jit.getMainJITDylib().define(llvm::orc::absoluteSymbols(std::move(syms)))) {
        if (error) *error = llvm::toString(std::move(e));
        return false;
    }

    DiscoveryResult disc = discover(*m.pe);
    std::vector<fs::path> objects;
    if (!buildObjects(*m.pe, m.name, m.prefix, disc, topts_, triple, cpu, objects, error)) return false;
    for (const auto& o : objects) {
        auto buf = llvm::MemoryBuffer::getFile(o.string());
        if (!buf) {
            if (error) *error = "cannot read " + o.string();
            return false;
        }
        if (auto e = jit.addObjectFile(std::move(*buf))) {
            if (error) *error = llvm::toString(std::move(e));
            return false;
        }
    }
    llvm::orc::SymbolLookupSet set;
    std::vector<uint64_t> order;
    for (auto& [a, f] : disc.functions) {
        set.add(jit.mangleAndIntern(liftedName(lo, a)));
        order.push_back(a);
    }
    auto found = jit.getExecutionSession().lookup(llvm::orc::makeJITDylibSearchOrder(&jit.getMainJITDylib()), std::move(set));
    if (!found) {
        if (error) *error = llvm::toString(found.takeError());
        return false;
    }
    size_t registered = 0;
    for (uint64_t a : order) {
        auto it = found->find(jit.mangleAndIntern(liftedName(lo, a)));
        if (it == found->end()) continue;
        registerLifted(m.rt(a), it->second.getAddress().toPtr<HostFn>());
        ++registered;
    }
    hookGameEntry(m);
    m.translated = true;
    fprintf(stderr, "xrt: %s at %#" PRIx64 ": %zu functions ready in %.2fs\n", m.name.c_str(), m.base, registered,
            std::chrono::duration<double>(clock::now() - t0).count());
    return true;
}

}
