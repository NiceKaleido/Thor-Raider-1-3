#include <cstring>
#include "xrt/runtime.h"

#include <Zydis/Zydis.h>

#include <chrono>
#include <cinttypes>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <csignal>
#include <sys/mman.h>
#include <sys/ucontext.h>

namespace xrt {

using namespace xlate;

namespace {

constexpr size_t kThunkSlots = 1 << 14;
constexpr size_t kThunkSize = 16;
constexpr size_t kGuestStack = 8u << 20;
constexpr size_t kTebSize = 0x2000;

thread_local std::unique_ptr<GuestThread> tCurrent;

}

Runtime& Runtime::get() {
    static Runtime* rt = new Runtime();
    return *rt;
}

Runtime::Runtime() {
    thunkArea_ = static_cast<uint8_t*>(
        mmap(nullptr, kThunkSlots * kThunkSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0));
    std::memset(thunkArea_, 0xcc, kThunkSlots * kThunkSize);
    peb_ = static_cast<uint8_t*>(calloc(1, 0x1000));
    uint64_t params = reinterpret_cast<uint64_t>(calloc(1, 0x1000));
    std::memcpy(peb_ + 0x20, &params, 8);
    uint64_t heap = 0xa10000;
    std::memcpy(peb_ + 0x30, &heap, 8);
}

void Runtime::fatal(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    fprintf(stderr, "xrt fatal: ");
    vfprintf(stderr, fmt, ap);
    fprintf(stderr, "\n");
    va_end(ap);
    fflush(stderr);
    abort();
}

uint64_t Runtime::newThunk(HostFn fn, const std::string& label) {
    std::unique_lock lock(tableMutex_);
    if (thunkCount_ >= kThunkSlots) fatal("out of thunk slots");
    uint64_t a = reinterpret_cast<uint64_t>(thunkArea_ + thunkCount_++ * kThunkSize);
    table_[a] = fn;
    publish(a, fn);
    thunkLabels_[a] = label;
    return a;
}

void Runtime::defineExport(const std::string& dll, const std::string& name, HostFn fn) {
    exports_[lower(dll)][name] = fn;
}

bool Runtime::hasNativeDll(const std::string& dll) const { return exports_.count(lower(dll)) != 0; }

bool Runtime::nativeExportExists(const std::string& dll, const std::string& name) const {
    auto d = exports_.find(lower(dll));
    return d != exports_.end() && d->second.count(name);
}

void Runtime::declareNativeDll(const std::string& dll) { exports_[lower(dll)]; }

namespace {

thread_local const std::string* tMissingName = nullptr;

void missingImport(CpuState* s) {
    Runtime& rt = Runtime::get();
    static const bool lenient = getenv("XRT_LENIENT") != nullptr;
    if (lenient) {
        uint64_t ret = *reinterpret_cast<uint64_t*>(s->gpr[RSP]);
        fprintf(stderr, "xrt: stub %s rcx=%#llx rdx=%#llx r8=%#llx r9=%#llx (from %s)\n", rt.describe(s->rip).c_str(),
                (unsigned long long)s->gpr[RCX], (unsigned long long)s->gpr[RDX], (unsigned long long)s->gpr[R8],
                (unsigned long long)s->gpr[R9], rt.describe(ret).c_str());
        s->gpr[RAX] = 0;
        s->gpr[RSP] += 8;
        return;
    }
    rt.fatal("call to unimplemented import %s (return to %s)", rt.describe(s->rip).c_str(),
             rt.describe(*reinterpret_cast<uint64_t*>(s->gpr[RSP])).c_str());
}

}

uint64_t Runtime::resolveImport(const std::string& dll, const std::string& name) {
    std::string key = lower(dll) + "!" + name;
    auto it = thunkByName_.find(key);
    if (it != thunkByName_.end()) return it->second;
    HostFn fn = nullptr;
    auto d = exports_.find(lower(dll));
    if (d != exports_.end()) {
        auto f = d->second.find(name);
        if (f != d->second.end()) fn = f->second;
    }
    uint64_t a = newThunk(fn ? fn : &missingImport, dll + "!" + name);
    thunkByName_[key] = a;
    return a;
}

void Runtime::registerFunction(uint64_t guest, HostFn fn) {
    std::unique_lock lock(tableMutex_);
    table_[guest] = fn;
    publish(guest, fn);
}

void Runtime::registerLifted(uint64_t guest, HostFn fn) {
    std::unique_lock lock(tableMutex_);
    table_[guest] = fn;
    publish(guest, fn);
    hostToGuest_[reinterpret_cast<uintptr_t>(fn)] = guest;
}

bool Runtime::setHook(const std::string& module, uint32_t rva, HostFn fn) {
    Module* m = moduleByName(module);
    if (!m) return false;
    uint64_t a = m->base + rva;
    std::unique_lock lock(tableMutex_);
    auto orig = hookOriginals_.find(a);
    if (orig == hookOriginals_.end()) {
        auto it = table_.find(a);
        if (it == table_.end()) return false;
        orig = hookOriginals_.emplace(a, it->second).first;
    }
    table_[a] = fn ? fn : orig->second;
    publish(a, table_[a]);
    return true;
}

uint64_t Runtime::guestForHostPc(uintptr_t pc) const {
    auto it = hostToGuest_.upper_bound(pc);
    if (it == hostToGuest_.begin()) return 0;
    --it;
    return it->second;
}

std::string Runtime::thunkLabel(uint64_t a) {
    std::shared_lock lock(tableMutex_);
    auto it = thunkLabels_.find(a);
    return it == thunkLabels_.end() ? std::string() : it->second;
}

namespace {

void onCrash(int sig, siginfo_t* info, void* uc) {
    Runtime& rt = Runtime::get();
    uintptr_t pc = 0;
#if defined(__APPLE__)
    pc = uintptr_t(static_cast<ucontext_t*>(uc)->uc_mcontext->__ss.__pc);
#elif defined(__aarch64__)
    pc = uintptr_t(static_cast<ucontext_t*>(uc)->uc_mcontext.pc);
#endif
    uint64_t g = rt.guestForHostPc(pc);
    fprintf(stderr, "xrt crash: signal %d accessing %p, host pc %#lx in guest function %s\n", sig, info->si_addr,
            (unsigned long)pc, g ? rt.describe(g).c_str() : "?");
    if (GuestThread* t = GuestThread::current()) {
        const CpuState& s = t->state;
        fprintf(stderr, "  last synced state: rax %#llx rcx %#llx rdx %#llx rbx %#llx rsp %#llx rbp %#llx rsi %#llx rdi %#llx\n",
                (unsigned long long)s.gpr[RAX], (unsigned long long)s.gpr[RCX], (unsigned long long)s.gpr[RDX],
                (unsigned long long)s.gpr[RBX], (unsigned long long)s.gpr[RSP], (unsigned long long)s.gpr[RBP],
                (unsigned long long)s.gpr[RSI], (unsigned long long)s.gpr[RDI]);
        uint64_t sp = s.gpr[RSP];
        uint64_t lo = reinterpret_cast<uint64_t>(t->stack.data()), hi = lo + t->stack.size();
        int shown = 0;
        for (uint64_t p = sp; p + 8 <= hi && p >= lo && shown < 12; p += 8) {
            uint64_t v = *reinterpret_cast<uint64_t*>(p);
            if (Module* m = rt.moduleAt(v)) {
                if (m->pe->isCode(uint32_t(v - m->base))) {
                    fprintf(stderr, "  stack: %s\n", rt.describe(v).c_str());
                    ++shown;
                }
            }
        }
    }
    fflush(stderr);
    signal(sig, SIG_DFL);
    raise(sig);
}

}

void Runtime::installCrashHandler() {
    struct sigaction sa{};
    sa.sa_sigaction = onCrash;
    sa.sa_flags = SA_SIGINFO;
    for (int sig : {SIGSEGV, SIGBUS, SIGILL, SIGFPE}) sigaction(sig, &sa, nullptr);
}

namespace {
inline size_t flatHash(uint64_t a) { return size_t((a * 0x9e3779b97f4a7c15ull) >> 20); }
}

void Runtime::publish(uint64_t guest, HostFn fn) {
    // Caller holds tableMutex_ exclusively; table_ already contains the entry.
    FlatTable* t = flat_.load(std::memory_order_relaxed);
    if (!t || (t->used + 1) * 2 > t->mask + 1) {
        size_t cap = t ? (t->mask + 1) * 2 : (size_t(1) << 16);
        while (cap < table_.size() * 2 + 2) cap *= 2;
        auto nt = std::make_unique<FlatTable>();
        nt->mask = cap - 1;
        nt->used = 0;
        nt->keys.reset(new std::atomic<uint64_t>[cap]);
        nt->fns.reset(new std::atomic<HostFn>[cap]);
        for (size_t i = 0; i < cap; ++i) {
            nt->keys[i].store(0, std::memory_order_relaxed);
            nt->fns[i].store(nullptr, std::memory_order_relaxed);
        }
        for (const auto& [k, f] : table_) {
            if (!k) continue;
            size_t i = flatHash(k) & nt->mask;
            while (nt->keys[i].load(std::memory_order_relaxed)) i = (i + 1) & nt->mask;
            nt->fns[i].store(f, std::memory_order_relaxed);
            nt->keys[i].store(k, std::memory_order_relaxed);
            nt->used++;
        }
        flat_.store(nt.get(), std::memory_order_release);
        flatTables_.push_back(std::move(nt));
        return;
    }
    if (!guest) return;
    size_t i = flatHash(guest) & t->mask;
    for (;;) {
        uint64_t k = t->keys[i].load(std::memory_order_relaxed);
        if (k == guest) {
            t->fns[i].store(fn, std::memory_order_release);
            return;
        }
        if (!k) {
            t->fns[i].store(fn, std::memory_order_relaxed);
            t->keys[i].store(guest, std::memory_order_release);
            t->used++;
            return;
        }
        i = (i + 1) & t->mask;
    }
}

// Every indirect call and jump in translated code lands here. libc++'s
// shared_mutex takes an internal mutex even for readers, so with several
// guest threads running (TR5's video decoder uses four) a shared lock here
// ate ~40% of CPU. The flat table is read without any lock.
HostFn Runtime::lookup(uint64_t guest) const {
    if (const FlatTable* t = flat_.load(std::memory_order_acquire)) {
        size_t i = flatHash(guest) & t->mask;
        for (;;) {
            uint64_t k = t->keys[i].load(std::memory_order_acquire);
            if (k == guest) return t->fns[i].load(std::memory_order_acquire);
            if (!k) break;
            i = (i + 1) & t->mask;
        }
    }
    std::shared_lock lock(tableMutex_);
    auto it = table_.find(guest);
    return it == table_.end() ? nullptr : it->second;
}

Module* Runtime::moduleByName(const std::string& name) {
    std::string n = lower(name);
    for (auto& m : modules_)
        if (lower(m->name) == n) return m.get();
    return nullptr;
}

Module* Runtime::moduleAt(uint64_t address) {
    for (auto& m : modules_)
        if (m->contains(address)) return m.get();
    return nullptr;
}

std::string Runtime::describe(uint64_t address) {
    char buf[256];
    {
        std::shared_lock lock(tableMutex_);
        auto it = thunkLabels_.find(address);
        if (it != thunkLabels_.end()) return it->second;
    }
    if (Module* m = moduleAt(address)) {
        snprintf(buf, sizeof buf, "%s+%#" PRIx64 " (%#" PRIx64 ")", m->name.c_str(), address - m->base,
                 address - m->base + m->preferredBase);
        return buf;
    }
    snprintf(buf, sizeof buf, "%#" PRIx64, address);
    return buf;
}

uint64_t Module::exportAddress(const std::string& symbol) const {
    for (const auto& e : pe->exports()) {
        if (e.name == symbol || (symbol.size() > 1 && symbol[0] == '#' && std::to_string(e.ordinal) == symbol.substr(1)))
            return base + e.rva;
    }
    return 0;
}

GuestThread* GuestThread::current() { return tCurrent.get(); }

GuestThread& GuestThread::ensure() {
    if (!tCurrent) {
        auto t = std::make_unique<GuestThread>();
        t->stack.resize(kGuestStack);
        t->teb = static_cast<uint8_t*>(calloc(1, kTebSize));
        t->id = Runtime::get().nextThreadId.fetch_add(4);
        uint64_t top = (reinterpret_cast<uint64_t>(t->stack.data()) + t->stack.size() - 256) & ~15ull;
        uint64_t bottom = reinterpret_cast<uint64_t>(t->stack.data());
        auto put = [&](size_t off, uint64_t v) { std::memcpy(t->teb + off, &v, 8); };
        put(0x08, top);
        put(0x10, bottom);
        put(0x30, reinterpret_cast<uint64_t>(t->teb));
        put(0x40, 4);
        put(0x48, t->id);
        put(0x60, reinterpret_cast<uint64_t>(Runtime::get().peb()));
        t->state.gpr[RSP] = top;
        t->state.gsBase = reinterpret_cast<uint64_t>(t->teb);
        t->state.mxcsr = 0x1f80;
        t->state.thread = t.get();
        tCurrent = std::move(t);
        Runtime::get().attachThread(*tCurrent);
    }
    return *tCurrent;
}

GuestThread::~GuestThread() {
    for (void* b : tlsBlocks) free(b);
    free(teb);
}

uint64_t Runtime::callGuest(uint64_t address, std::initializer_list<uint64_t> args) {
    GuestThread& t = GuestThread::ensure();
    CpuState& s = t.state;
    CpuState saved = s;
    uint64_t sp = s.gpr[RSP] & ~15ull;
    size_t extra = args.size() > 4 ? args.size() - 4 : 0;
    sp -= ((extra * 8 + 15) & ~15ull);
    sp -= 32;
    size_t i = 0;
    static constexpr int regs[4] = {RCX, RDX, R8, R9};
    for (uint64_t a : args) {
        if (i < 4) s.gpr[regs[i]] = a;
        else std::memcpy(reinterpret_cast<void*>(sp + 32 + (i - 4) * 8), &a, 8);
        ++i;
    }
    sp -= 8;
    uint64_t sentinel = 0;
    std::memcpy(reinterpret_cast<void*>(sp), &sentinel, 8);
    s.gpr[RSP] = sp;
    s.rip = address;
    HostFn fn = lookup(address);
    if (!fn) fatal("callGuest: no code at %s", describe(address).c_str());
    fn(&s);
    uint64_t result = s.gpr[RAX];
    std::memcpy(saved.xmm[0], s.xmm[0], 16);
    s = saved;
    return result;
}

}

using xrt::Runtime;
using namespace xlate;

extern "C" void xrt_dispatch(CpuState* s, uint64_t target) {
    Runtime& rt = Runtime::get();
    xrt::HostFn fn = rt.lookup(target);
    if (!fn) {
        uint64_t ret = *reinterpret_cast<uint64_t*>(s->gpr[RSP]);
        rt.fatal("dispatch to unknown code %s (return address %s)", rt.describe(target).c_str(), rt.describe(ret).c_str());
    }
    s->rip = target;
    fn(s);
}

extern "C" void xrt_trap(CpuState* s, uint64_t addr, int kind) {
    static const char* kinds[] = {"?", "int3", "ud2", "int", "hlt", "fallthrough", "bad jump"};
    Runtime& rt = Runtime::get();
    uint64_t ret = *reinterpret_cast<uint64_t*>(s->gpr[RSP]);
    rt.fatal("guest trap %s at %s (stack top %s)", kinds[kind > 0 && kind < 7 ? kind : 0], rt.describe(addr).c_str(),
             rt.describe(ret).c_str());
}

extern "C" void xrt_unimplemented(CpuState*, uint64_t addr, int mnemonic) {
    Runtime& rt = Runtime::get();
    rt.fatal("unimplemented instruction %s at %s", ZydisMnemonicGetString(ZydisMnemonic(mnemonic)), rt.describe(addr).c_str());
}

extern "C" void xrt_helper(CpuState* s, int kind, uint64_t) {
    switch (kind) {
    case 1: {
        uint32_t leaf = uint32_t(s->gpr[RAX]), sub = uint32_t(s->gpr[RCX]);
        uint32_t a = 0, b = 0, c = 0, d = 0;
        auto str = [](const char* t, uint32_t& r0, uint32_t& r1, uint32_t& r2) {
            std::memcpy(&r0, t, 4);
            std::memcpy(&r1, t + 4, 4);
            std::memcpy(&r2, t + 8, 4);
        };
        switch (leaf) {
        case 0: a = 7; str("GenuineIntel", b, d, c); break;
        case 1:
            a = 0x000906ea;
            b = 0x00080800;
            c = (1u << 0) | (1u << 9) | (1u << 13) | (1u << 19) | (1u << 23);
            d = (1u << 0) | (1u << 4) | (1u << 8) | (1u << 15) | (1u << 23) | (1u << 24) | (1u << 25) | (1u << 26);
            break;
        case 7: (void)sub; break;
        case 0x80000000: a = 0x80000004; break;
        case 0x80000002: str("Thor Raider ", a, b, c); str("x64 on ARM64", d, d, d); break;
        default: break;
        }
        s->gpr[RAX] = a;
        s->gpr[RBX] = b;
        s->gpr[RCX] = c;
        s->gpr[RDX] = d;
        break;
    }
    case 2: {
        uint64_t t = uint64_t(std::chrono::steady_clock::now().time_since_epoch().count());
        s->gpr[RAX] = t & 0xffffffffull;
        s->gpr[RDX] = t >> 32;
        break;
    }
    case 3:
        s->gpr[RAX] = 3;
        s->gpr[RDX] = 0;
        break;
    default:
        Runtime::get().fatal("unknown helper %d", kind);
    }
}

extern "C" uint64_t xrt_string(CpuState* s, int mnemonic, int rep) {
    int width = 1;
    enum { Movs, Stos, Lods, Cmps, Scas } op;
    switch (ZydisMnemonic(mnemonic)) {
    case ZYDIS_MNEMONIC_MOVSB: op = Movs; width = 1; break;
    case ZYDIS_MNEMONIC_MOVSW: op = Movs; width = 2; break;
    case ZYDIS_MNEMONIC_MOVSD: op = Movs; width = 4; break;
    case ZYDIS_MNEMONIC_MOVSQ: op = Movs; width = 8; break;
    case ZYDIS_MNEMONIC_STOSB: op = Stos; width = 1; break;
    case ZYDIS_MNEMONIC_STOSW: op = Stos; width = 2; break;
    case ZYDIS_MNEMONIC_STOSD: op = Stos; width = 4; break;
    case ZYDIS_MNEMONIC_STOSQ: op = Stos; width = 8; break;
    case ZYDIS_MNEMONIC_LODSB: op = Lods; width = 1; break;
    case ZYDIS_MNEMONIC_LODSW: op = Lods; width = 2; break;
    case ZYDIS_MNEMONIC_LODSD: op = Lods; width = 4; break;
    case ZYDIS_MNEMONIC_LODSQ: op = Lods; width = 8; break;
    case ZYDIS_MNEMONIC_CMPSB: op = Cmps; width = 1; break;
    case ZYDIS_MNEMONIC_CMPSW: op = Cmps; width = 2; break;
    case ZYDIS_MNEMONIC_CMPSD: op = Cmps; width = 4; break;
    case ZYDIS_MNEMONIC_CMPSQ: op = Cmps; width = 8; break;
    case ZYDIS_MNEMONIC_SCASB: op = Scas; width = 1; break;
    case ZYDIS_MNEMONIC_SCASW: op = Scas; width = 2; break;
    case ZYDIS_MNEMONIC_SCASD: op = Scas; width = 4; break;
    case ZYDIS_MNEMONIC_SCASQ: op = Scas; width = 8; break;
    default: Runtime::get().fatal("unknown string op %d", mnemonic);
    }
    int64_t step = s->df ? -width : width;
    uint64_t mask = width == 8 ? ~0ull : ((1ull << (width * 8)) - 1);
    auto& rsi = s->gpr[RSI];
    auto& rdi = s->gpr[RDI];
    auto& rcx = s->gpr[RCX];
    auto& rax = s->gpr[RAX];
    auto rd = [&](uint64_t a) {
        uint64_t v = 0;
        std::memcpy(&v, reinterpret_cast<void*>(a), size_t(width));
        return v;
    };
    auto wr = [&](uint64_t a, uint64_t v) { std::memcpy(reinterpret_cast<void*>(a), &v, size_t(width)); };
    uint64_t flags = 0;
    auto cmpFlags = [&](uint64_t a, uint64_t b) {
        a &= mask;
        b &= mask;
        uint64_t r = (a - b) & mask;
        uint64_t sign = 1ull << (width * 8 - 1);
        flags = 0;
        if (a < b) flags |= flag_bits::CF;
        if (r == 0) flags |= flag_bits::ZF;
        if (r & sign) flags |= flag_bits::SF;
        if (((a ^ b) & (a ^ r)) & sign) flags |= flag_bits::OF;
        if (!(__builtin_popcount(unsigned(r & 0xff)) & 1)) flags |= flag_bits::PF;
    };
    if (op == Movs && rep && !s->df && rcx) {
        uint64_t n = rcx * uint64_t(width);
        if (rdi >= rsi + n || rdi + n <= rsi || rdi < rsi) {
            for (uint64_t i = 0; i < n; ++i)
                reinterpret_cast<uint8_t*>(rdi)[i] = reinterpret_cast<uint8_t*>(rsi)[i];
            rsi += n;
            rdi += n;
            rcx = 0;
            return 0;
        }
    }
    if (op == Stos && rep && !s->df && rcx && width == 1) {
        std::memset(reinterpret_cast<void*>(rdi), int(rax & 0xff), rcx);
        rdi += rcx;
        rcx = 0;
        return 0;
    }
    for (;;) {
        if (rep && rcx == 0) break;
        switch (op) {
        case Movs: wr(rdi, rd(rsi)); rsi += uint64_t(step); rdi += uint64_t(step); break;
        case Stos: wr(rdi, rax); rdi += uint64_t(step); break;
        case Lods: {
            uint64_t v = rd(rsi);
            if (width == 4) rax = v;
            else if (width == 8) rax = v;
            else rax = (rax & ~mask) | v;
            rsi += uint64_t(step);
            break;
        }
        case Cmps: cmpFlags(rd(rsi), rd(rdi)); rsi += uint64_t(step); rdi += uint64_t(step); break;
        case Scas: cmpFlags(rax, rd(rdi)); rdi += uint64_t(step); break;
        }
        if (!rep) break;
        --rcx;
        if (op == Cmps || op == Scas) {
            bool zf = flags & flag_bits::ZF;
            if (rep == 1 && !zf) break;
            if (rep == 2 && zf) break;
        }
    }
    return flags;
}
