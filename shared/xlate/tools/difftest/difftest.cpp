#include "common.h"

#include "xlate/compile.h"
#include "xlate/discover.h"
#include "xlate/lift.h"
#include "xlate/pe.h"

#include <Zydis/Zydis.h>
#include <llvm/ExecutionEngine/Orc/AbsoluteSymbols.h>
#include <llvm/ExecutionEngine/Orc/DebugUtils.h>
#include <llvm/ExecutionEngine/Orc/ObjectTransformLayer.h>
#include <llvm/Support/MemoryBuffer.h>
#include <llvm/ExecutionEngine/Orc/LLJIT.h>
#include <llvm/ExecutionEngine/Orc/ThreadSafeModule.h>
#include <llvm/IR/Verifier.h>
#include <llvm/Support/TargetSelect.h>
#include <llvm/Support/raw_ostream.h>

#include <algorithm>
#include <cinttypes>
#include <cmath>
#include <csetjmp>
#include <csignal>
#include <cstdio>
#include <filesystem>
#include <map>
#include <random>
#include <set>
#include <sys/mman.h>
#include <vector>

using namespace difftest;
using xlate::CpuState;

namespace {

struct Insn {
    uint64_t address;
    ZydisDecodedInstruction in;
    ZydisDecodedOperand ops[ZYDIS_MAX_OPERAND_COUNT];
};

sigjmp_buf g_env;
void onFault(int) { siglongjmp(g_env, 1); }

extern "C" void stubAbort(CpuState*, uint64_t, int) { siglongjmp(g_env, 2); }
extern "C" void stubDispatch(CpuState*, uint64_t) { siglongjmp(g_env, 2); }
extern "C" void stubHelper(CpuState*, int, uint64_t) { siglongjmp(g_env, 2); }
extern "C" uint64_t stubString(CpuState*, int, int) { siglongjmp(g_env, 2); }

int gprIndex(ZydisRegister r) {
    ZydisRegister w = ZydisRegisterGetLargestEnclosing(ZYDIS_MACHINE_MODE_LONG_64, r);
    if (w < ZYDIS_REGISTER_RAX || w > ZYDIS_REGISTER_R15) return -1;
    return w - ZYDIS_REGISTER_RAX;
}

bool usable(const Insn& i) {
    const auto& in = i.in;
    if (in.encoding != ZYDIS_INSTRUCTION_ENCODING_LEGACY) return false;
    if (in.address_width != 64) return false;
    switch (in.meta.category) {
    case ZYDIS_CATEGORY_COND_BR:
    case ZYDIS_CATEGORY_UNCOND_BR:
    case ZYDIS_CATEGORY_CALL:
    case ZYDIS_CATEGORY_RET:
    case ZYDIS_CATEGORY_INTERRUPT:
    case ZYDIS_CATEGORY_SYSTEM:
    case ZYDIS_CATEGORY_STRINGOP:
        return false;
    default:
        break;
    }
    if (in.meta.isa_set == ZYDIS_ISA_SET_X87) return false;
    switch (in.mnemonic) {
    case ZYDIS_MNEMONIC_CPUID:
    case ZYDIS_MNEMONIC_RDTSC:
    case ZYDIS_MNEMONIC_XGETBV:
    case ZYDIS_MNEMONIC_LDMXCSR:
    case ZYDIS_MNEMONIC_PUSHFQ:
    case ZYDIS_MNEMONIC_POPFQ:
    case ZYDIS_MNEMONIC_LEAVE:
        return false;
    default:
        break;
    }
    for (int k = 0; k < in.operand_count; ++k) {
        const auto& o = i.ops[k];
        if (o.type != ZYDIS_OPERAND_TYPE_MEMORY) continue;
        if (o.mem.type == ZYDIS_MEMOP_TYPE_AGEN) {
            if (o.mem.base == ZYDIS_REGISTER_RIP) return false;
            continue;
        }
        if (o.mem.base == ZYDIS_REGISTER_RIP) return false;
        if (o.mem.segment == ZYDIS_REGISTER_FS || o.mem.segment == ZYDIS_REGISTER_GS) return false;
        if (o.mem.base == ZYDIS_REGISTER_NONE) return false;
        if (gprIndex(o.mem.base) < 0) return false;
        if (o.mem.index != ZYDIS_REGISTER_NONE && gprIndex(o.mem.index) < 0) return false;
    }
    return true;
}

std::string shapeKey(const Insn& i) {
    std::string k = ZydisMnemonicGetString(i.in.mnemonic);
    k += "|" + std::to_string(i.in.attributes & (ZYDIS_ATTRIB_HAS_LOCK | ZYDIS_ATTRIB_HAS_REP | ZYDIS_ATTRIB_HAS_REPNE));
    for (int n = 0; n < i.in.operand_count_visible; ++n) {
        const auto& o = i.ops[n];
        k += "|" + std::to_string(o.type) + ":" + std::to_string(o.size);
        if (o.type == ZYDIS_OPERAND_TYPE_REGISTER) {
            k += ":" + std::to_string(ZydisRegisterGetClass(o.reg.value));
            if (o.reg.value == ZYDIS_REGISTER_AH || o.reg.value == ZYDIS_REGISTER_BH || o.reg.value == ZYDIS_REGISTER_CH ||
                o.reg.value == ZYDIS_REGISTER_DH)
                k += "h";
        }
        if (o.type == ZYDIS_OPERAND_TYPE_MEMORY)
            k += std::string(":") + (o.mem.index != ZYDIS_REGISTER_NONE ? "i" : "") + std::to_string(o.mem.scale);
    }
    return k;
}

uint64_t randomGpr(std::mt19937_64& rng) {
    static const uint64_t special[] = {0, 1, 2, ~0ull, 0x7fffffffffffffffull, 0x8000000000000000ull, 0x7fffffff,
                                       0x80000000, 0xffffffff, 0x7fff, 0x8000, 0xffff, 0x7f, 0x80, 0xff, 31, 32, 63, 64};
    switch (rng() % 4) {
    case 0: return rng() % 70;
    case 1: return special[rng() % (sizeof(special) / sizeof(special[0]))];
    default: return rng();
    }
}

uint32_t randomLane(std::mt19937_64& rng) {
    static const float special[] = {0.0f, -0.0f, 1.0f, -1.0f, 0.5f, INFINITY, -INFINITY, NAN, 1e-40f, 3.4e38f, 2147483648.0f,
                                    -2147483904.0f, 0.49999997f, 2.5f, -2.5f};
    float f;
    switch (rng() % 10) {
    case 0: f = special[rng() % (sizeof(special) / sizeof(special[0]))]; break;
    case 1:
    case 2:
    case 3:
    case 4: f = float(int64_t(rng() % 2000001) - 1000000) / 1000.0f; break;
    default: return uint32_t(rng());
    }
    uint32_t u;
    memcpy(&u, &f, 4);
    return u;
}

void randomDoubleLanes(std::mt19937_64& rng, uint8_t* x) {
    for (int l = 0; l < 2; ++l) {
        double v = double(int64_t(rng() % 2000001) - 1000000) / 997.0;
        if (rng() % 8 == 0) v = (rng() & 1) ? NAN : -0.0;
        memcpy(x + l * 8, &v, 8);
    }
}

bool makeState(const Insn& i, std::mt19937_64& rng, CpuState& s) {
    memset(&s, 0, sizeof s);
    for (auto& g : s.gpr) g = randomGpr(rng);
    for (auto& x : s.xmm) {
        if (rng() % 3 == 0) randomDoubleLanes(rng, x);
        else
            for (int l = 0; l < 4; ++l) {
                uint32_t u = randomLane(rng);
                memcpy(x + l * 4, &u, 4);
            }
    }
    s.flags = (rng() & kFlagMask) | 2;
    s.mxcsr = 0x1f80;
    s.gpr[xlate::RSP] = kStackTop;
    if (i.in.mnemonic == ZYDIS_MNEMONIC_DIV || i.in.mnemonic == ZYDIS_MNEMONIC_IDIV) {
        if (rng() % 2) s.gpr[xlate::RDX] = i.in.mnemonic == ZYDIS_MNEMONIC_IDIV && int64_t(s.gpr[xlate::RAX]) < 0 ? ~0ull : 0;
    }
    bool bitOp = i.in.mnemonic == ZYDIS_MNEMONIC_BT || i.in.mnemonic == ZYDIS_MNEMONIC_BTS ||
                 i.in.mnemonic == ZYDIS_MNEMONIC_BTR || i.in.mnemonic == ZYDIS_MNEMONIC_BTC;
    if (bitOp && i.ops[0].type == ZYDIS_OPERAND_TYPE_MEMORY && i.ops[1].type == ZYDIS_OPERAND_TYPE_REGISTER)
        s.gpr[gprIndex(i.ops[1].reg.value)] = uint64_t(int64_t(rng() % 1024) - 512);
    for (int k = 0; k < i.in.operand_count; ++k) {
        const auto& o = i.ops[k];
        if (o.type != ZYDIS_OPERAND_TYPE_MEMORY || o.mem.type == ZYDIS_MEMOP_TYPE_AGEN) continue;
        uint64_t target = (kScratch + 0x1000 + rng() % 0x5000) & ~15ull;
        int64_t disp = o.mem.disp.value;
        int b = gprIndex(o.mem.base);
        int x = o.mem.index != ZYDIS_REGISTER_NONE ? gprIndex(o.mem.index) : -1;
        unsigned scale = o.mem.scale ? o.mem.scale : 1;
        if (x == b) {
            s.gpr[b] = (target - uint64_t(disp)) / (1 + scale);
        } else if (x >= 0) {
            uint64_t iv = rng() % 64;
            s.gpr[x] = iv;
            s.gpr[b] = target - uint64_t(disp) - iv * scale;
        } else {
            s.gpr[b] = target - uint64_t(disp);
        }
    }
    return true;
}

std::vector<Insn> collect(const xlate::PeImage& pe, const xlate::DiscoveryResult& disc) {
    ZydisDecoder dec;
    ZydisDecoderInit(&dec, ZYDIS_MACHINE_MODE_LONG_64, ZYDIS_STACK_WIDTH_64);
    std::set<uint64_t> seen;
    std::vector<Insn> out;
    for (const auto& [entry, f] : disc.functions) {
        std::set<uint64_t> starts(f.blocks.begin(), f.blocks.end());
        for (uint64_t a : f.blocks) {
            for (int guard = 0; guard < 4096; ++guard) {
                uint32_t r = uint32_t(a - pe.imageBase());
                const uint8_t* p = pe.at(r, 15);
                if (!p) p = pe.at(r, 1);
                if (!p) break;
                Insn i;
                i.address = a;
                if (!ZYAN_SUCCESS(ZydisDecoderDecodeFull(&dec, p, 15, &i.in, i.ops))) break;
                if (seen.insert(a).second) out.push_back(i);
                auto c = i.in.meta.category;
                if (c == ZYDIS_CATEGORY_COND_BR || c == ZYDIS_CATEGORY_UNCOND_BR || c == ZYDIS_CATEGORY_RET ||
                    i.in.mnemonic == ZYDIS_MNEMONIC_INT3)
                    break;
                a += i.in.length;
                if (starts.count(a)) break;
            }
        }
    }
    return out;
}

bool nanEqual(const uint8_t* a, const uint8_t* b, unsigned laneBytes) {
    for (unsigned o = 0; o < 16; o += laneBytes) {
        if (!memcmp(a + o, b + o, laneBytes)) continue;
        if (laneBytes == 4) {
            float x, y;
            memcpy(&x, a + o, 4);
            memcpy(&y, b + o, 4);
            if (!(std::isnan(x) && std::isnan(y))) return false;
        } else {
            double x, y;
            memcpy(&x, a + o, 8);
            memcpy(&y, b + o, 8);
            if (!(std::isnan(x) && std::isnan(y))) return false;
        }
    }
    return true;
}

bool approxEqual(const uint8_t* a, const uint8_t* b) {
    for (unsigned o = 0; o < 16; o += 4) {
        float x, y;
        memcpy(&x, a + o, 4);
        memcpy(&y, b + o, 4);
        if (x == y || (std::isnan(x) && std::isnan(y))) continue;
        if (std::fabs(x - y) > std::fabs(x) * 0.0005f) return false;
    }
    return true;
}

std::string describe(const Insn& i) {
    ZydisFormatter fmt;
    ZydisFormatterInit(&fmt, ZYDIS_FORMATTER_STYLE_INTEL);
    char buf[256];
    ZydisFormatterFormatInstruction(&fmt, &i.in, i.ops, i.in.operand_count_visible, buf, sizeof buf, i.address, nullptr);
    return buf;
}

const char* gprName(int r) {
    static const char* n[] = {"rax", "rcx", "rdx", "rbx", "rsp", "rbp", "rsi", "rdi",
                              "r8",  "r9",  "r10", "r11", "r12", "r13", "r14", "r15"};
    return n[r];
}

}

int main(int argc, char** argv) {
    std::string binary, refTool, workDir = std::filesystem::temp_directory_path().string(), only, dumpLl;
    unsigned perShape = 3, perInsn = 12;
    uint64_t traceAddr = 0;
    int optLevel = 2;
    std::string cpuName = "apple-m1";
    uint64_t seed = 1;
    for (int i = 1; i < argc; ++i) {
        std::string s = argv[i];
        auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
        if (s == "--ref") refTool = next();
        else if (s == "--work") workDir = next();
        else if (s == "--per-shape") perShape = unsigned(std::stoul(next()));
        else if (s == "--per-insn") perInsn = unsigned(std::stoul(next()));
        else if (s == "--seed") seed = std::stoull(next());
        else if (s == "--only") only = next();
        else if (s == "--dump-ll") dumpLl = next();
        else if (s == "--trace") traceAddr = std::stoull(next(), nullptr, 16);
        else if (s == "-O0") optLevel = 0;
        else if (s == "-O1") optLevel = 1;
        else if (s == "-O2") optLevel = 2;
        else if (s == "--cpu") cpuName = next();
        else binary = s;
    }
    if (binary.empty() || refTool.empty()) {
        fprintf(stderr, "usage: xlate-difftest --ref xlate-diffref [--work DIR] [--per-shape N] [--per-insn N] [--only MNEM] binary\n");
        return 2;
    }
    std::string err;
    auto pe = xlate::PeImage::load(binary, &err);
    if (!pe) {
        fprintf(stderr, "%s\n", err.c_str());
        return 1;
    }
    auto disc = xlate::discover(*pe);
    auto all = collect(*pe, disc);
    std::map<std::string, std::vector<const Insn*>> shapes;
    for (const auto& i : all) {
        if (!usable(i)) continue;
        if (!only.empty() && only != ZydisMnemonicGetString(i.in.mnemonic)) continue;
        auto& v = shapes[shapeKey(i)];
        if (v.size() < perShape) v.push_back(&i);
    }

    llvm::InitializeNativeTarget();
    llvm::InitializeNativeTargetAsmPrinter();
    auto ctx = std::make_unique<llvm::LLVMContext>();
    auto module = std::make_unique<llvm::Module>("difftest", *ctx);
    xlate::LiftOptions lo;
    lo.prefix = "d";
    lo.syncFlags = true;
    lo.singleInstruction = true;
    xlate::Lifter lifter(*ctx, *pe, disc, lo);
    std::vector<const Insn*> picked;
    for (auto& [k, v] : shapes) {
        for (const Insn* i : v) {
            xlate::Function f;
            f.entry = i->address;
            f.blocks = {i->address};
            uint64_t before = lifter.stats().unimplemented;
            lifter.liftFunction(*module, f);
            if (lifter.stats().unimplemented == before) picked.push_back(i);
            else module->getFunction(xlate::liftedName(lo, i->address))->eraseFromParent();
        }
    }
    std::string verr;
    llvm::raw_string_ostream vs(verr);
    if (llvm::verifyModule(*module, &vs)) {
        fprintf(stderr, "verifier: %s\n", verr.substr(0, 3000).c_str());
        return 1;
    }

    if (!dumpLl.empty()) {
        std::error_code ec;
        llvm::raw_fd_ostream o(dumpLl, ec);
        module->print(o, nullptr);
    }
    std::mt19937_64 rng(seed);
    std::vector<TestCase> tests;
    std::vector<size_t> owner;
    for (size_t n = 0; n < picked.size(); ++n) {
        const Insn& i = *picked[n];
        for (unsigned k = 0; k < perInsn; ++k) {
            TestCase t{};
            t.address = i.address;
            const uint8_t* p = pe->at(uint32_t(i.address - pe->imageBase()), i.in.length);
            memcpy(t.code, p, i.in.length);
            t.length = i.in.length;
            makeState(i, rng, t.in);
            t.memSeed = rng();
            tests.push_back(t);
            owner.push_back(n);
        }
    }
    std::string testsPath = workDir + "/difftest_tests.bin", resultsPath = workDir + "/difftest_results.bin";
    {
        FILE* f = fopen(testsPath.c_str(), "wb");
        uint64_t c = tests.size();
        fwrite(&c, 8, 1, f);
        fwrite(tests.data(), sizeof(TestCase), tests.size(), f);
        fclose(f);
    }
    std::string cmd = "arch -x86_64 '" + refTool + "' '" + testsPath + "' '" + resultsPath + "'";
    if (std::system(cmd.c_str()) != 0) {
        fprintf(stderr, "reference runner failed\n");
        return 1;
    }
    std::vector<TestResult> ref(tests.size());
    {
        FILE* f = fopen(resultsPath.c_str(), "rb");
        fread(ref.data(), sizeof(TestResult), ref.size(), f);
        fclose(f);
    }

    auto jit = llvm::cantFail(llvm::orc::LLJITBuilder().create());
    static uint64_t imageBase = pe->imageBase();
    llvm::orc::SymbolMap syms;
    auto add = [&](const char* name, void* p) {
        syms[jit->mangleAndIntern(name)] = {llvm::orc::ExecutorAddr::fromPtr(p), llvm::JITSymbolFlags::Exported};
    };
    add("xrt_dispatch", reinterpret_cast<void*>(&stubDispatch));
    add("xrt_trap", reinterpret_cast<void*>(&stubAbort));
    add("xrt_unimplemented", reinterpret_cast<void*>(&stubAbort));
    add("xrt_helper", reinterpret_cast<void*>(&stubHelper));
    add("xrt_string", reinterpret_cast<void*>(&stubString));
    add(xlate::imageBaseName(lo).c_str(), &imageBase);
    llvm::cantFail(jit->getMainJITDylib().define(llvm::orc::absoluteSymbols(std::move(syms))));
    xlate::CompileOptions co;
    co.triple = jit->getTargetTriple().str();
    co.cpu = cpuName;
    co.optLevel = optLevel;
    xlate::CompileResult cr;
    if (!xlate::compileModule(*module, co, cr)) {
        fprintf(stderr, "compile failed: %s\n", cr.error.c_str());
        return 1;
    }
    printf("compiled for %s/%s at O%d: optimize %.2fs codegen %.2fs\n", co.triple.c_str(), co.cpu.c_str(), optLevel,
           cr.optimizeSeconds, cr.codegenSeconds);
    if (traceAddr) {
        FILE* df = fopen((workDir + "/xlate_obj.o").c_str(), "wb");
        fwrite(cr.object.data(), 1, cr.object.size(), df);
        fclose(df);
    }
    llvm::cantFail(jit->addObjectFile(llvm::MemoryBuffer::getMemBufferCopy(
        llvm::StringRef(cr.object.data(), cr.object.size()), "difftest.o")));

    if (mmap(reinterpret_cast<void*>(kScratch), kScratchSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_FIXED, -1, 0) !=
        reinterpret_cast<void*>(kScratch)) {
        fprintf(stderr, "scratch mapping failed\n");
        return 1;
    }
    static std::vector<uint8_t> altStack(1 << 16);
    stack_t ss{};
    ss.ss_sp = altStack.data();
    ss.ss_size = altStack.size();
    sigaltstack(&ss, nullptr);
    struct sigaction sa{};
    sa.sa_handler = onFault;
    sa.sa_flags = SA_ONSTACK | SA_NODEFER;
    for (int sig : {SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGTRAP}) sigaction(sig, &sa, nullptr);

    std::vector<void (*)(CpuState*)> fns(picked.size());
    for (size_t n = 0; n < picked.size(); ++n)
        fns[n] = llvm::cantFail(jit->lookup(xlate::liftedName(lo, picked[n]->address))).toPtr<void (*)(CpuState*)>();

    if (traceAddr) {
        for (size_t n = 0; n < picked.size(); ++n) {
            if (picked[n]->address != traceAddr) continue;
            CpuState s0{};
            s0.gpr[0] = s0.gpr[13] = 0xffffffffull;
            s0.flags = 0x882;
            fns[n](&s0);
            printf("direct call: flags %03" PRIx64 "\n", s0.flags & 0x8c5);
        }
    }
    struct Tally {
        unsigned pass = 0, fail = 0, skipped = 0;
        std::vector<std::string> examples;
    };
    std::map<std::string, Tally> tally;
    unsigned pass = 0, fail = 0, skipped = 0;
    for (size_t t = 0; t < tests.size(); ++t) {
        const Insn& i = *picked[owner[t]];
        std::string mn = ZydisMnemonicGetString(i.in.mnemonic);
        Tally& ty = tally[mn];
        if (ref[t].faulted) {
            ++ty.skipped;
            ++skipped;
            continue;
        }
        CpuState st = tests[t].in;
        fillScratch(tests[t].memSeed);
        int jr = sigsetjmp(g_env, 1);
        if (jr != 0) {
            ++ty.fail;
            ++fail;
            if (ty.examples.size() < 3) ty.examples.push_back(describe(i) + "  -> lifted code faulted");
            continue;
        }
        fns[owner[t]](&st);
        uint64_t memHash = hashScratch();
        const CpuState& r = ref[t].out;
        if (traceAddr && i.address == traceAddr)
            printf("trace %" PRIx64 " fl_in %03" PRIx64 " lifted %03" PRIx64 " ref %03" PRIx64 " rax_in %016" PRIx64 " r13_in %016" PRIx64 "\n",
                   i.address, tests[t].in.flags & 0xfff, st.flags & 0xfff, r.flags & 0xfff, tests[t].in.gpr[0], tests[t].in.gpr[13]);
        std::string diff;
        char b2[64];
        for (int g = 0; g < 16; ++g)
            if (st.gpr[g] != r.gpr[g]) {
                char b[160];
                snprintf(b, sizeof b, " %s: got %016" PRIx64 " want %016" PRIx64 " (in %016" PRIx64 ")", gprName(g), st.gpr[g],
                         r.gpr[g], tests[t].in.gpr[g]);
                diff += b;
            }
        uint64_t undefined = i.in.cpu_flags ? i.in.cpu_flags->undefined : 0;
        uint64_t fmask = (kFlagMask & ~0x10ull) & ~undefined;
        if (i.in.mnemonic == ZYDIS_MNEMONIC_CMPXCHG) fmask = 0x40;
        if ((st.flags ^ r.flags) & fmask) {
            char b[96];
            snprintf(b, sizeof b, " flags: got %03" PRIx64 " want %03" PRIx64 " mask %03" PRIx64, st.flags & fmask,
                     r.flags & fmask, fmask);
            diff += b;
        }
        bool approx = mn == "rcpss" || mn == "rcpps" || mn == "rsqrtss" || mn == "rsqrtps";
        for (int x = 0; x < 16; ++x) {
            if (!memcmp(st.xmm[x], r.xmm[x], 16)) continue;
            if (approx && approxEqual(st.xmm[x], r.xmm[x])) continue;
            if (nanEqual(st.xmm[x], r.xmm[x], 4) || nanEqual(st.xmm[x], r.xmm[x], 8)) continue;
            uint64_t g[2], w[2];
            memcpy(g, st.xmm[x], 16);
            memcpy(w, r.xmm[x], 16);
            char b[160];
            snprintf(b, sizeof b, " xmm%d: got %016" PRIx64 "%016" PRIx64 " want %016" PRIx64 "%016" PRIx64, x, g[1], g[0], w[1],
                     w[0]);
            diff += b;
        }
        if (memHash != ref[t].memHash) diff += " memory differs";
        if (!diff.empty()) {
            for (int k = 0; k < i.in.operand_count_visible; ++k) {
                const auto& o = i.ops[k];
                int g = -1;
                if (o.type == ZYDIS_OPERAND_TYPE_REGISTER) g = gprIndex(o.reg.value);
                if (o.type == ZYDIS_OPERAND_TYPE_MEMORY) g = gprIndex(o.mem.base);
                if (g < 0) continue;
                char b[96];
                snprintf(b, sizeof b, " | in %s=%016" PRIx64, gprName(g), tests[t].in.gpr[g]);
                diff += b;
                if (o.type == ZYDIS_OPERAND_TYPE_MEMORY) {
                    fillScratch(tests[t].memSeed);
                    uint64_t addr = tests[t].in.gpr[g] + uint64_t(o.mem.disp.value);
                    if (addr >= kScratch && addr + 8 <= kScratch + kScratchSize) {
                        snprintf(b, sizeof b, " mem=%016" PRIx64, *reinterpret_cast<uint64_t*>(addr));
                        diff += b;
                    }
                }
            }
            snprintf(b2, sizeof b2, " fl_in=%03" PRIx64, tests[t].in.flags & kFlagMask);
            diff += b2;
        }
        if (diff.empty()) {
            ++ty.pass;
            ++pass;
        } else {
            ++ty.fail;
            ++fail;
            if (ty.examples.size() < 3) ty.examples.push_back(describe(i) + " ->" + diff);
        }
    }
    printf("instructions: %zu decoded, %zu shapes, %zu lifted for test, %zu cases\n", all.size(), shapes.size(), picked.size(),
           tests.size());
    printf("pass %u  fail %u  skipped(ref fault) %u\n", pass, fail, skipped);
    for (auto& [mn, ty] : tally) {
        if (!ty.fail) continue;
        printf("FAIL %-12s pass %u fail %u skip %u\n", mn.c_str(), ty.pass, ty.fail, ty.skipped);
        for (auto& e : ty.examples) printf("     %s\n", e.c_str());
    }
    return fail ? 1 : 0;
}
