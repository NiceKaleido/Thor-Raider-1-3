#include "common.h"

#include <csetjmp>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <sys/mman.h>
#include <vector>

using namespace difftest;
using xlate::CpuState;

extern "C" void xref_run(const CpuState* in, CpuState* out, void* code);
extern "C" void xref_resume();

static_assert(offsetof(CpuState, xmm) == 160);
static_assert(offsetof(CpuState, flags) == 416);

namespace {

sigjmp_buf g_env;

void onFault(int) { siglongjmp(g_env, 1); }

}

int main(int argc, char** argv) {
    if (argc != 3) {
        fprintf(stderr, "usage: xlate-diffref tests.bin results.bin\n");
        return 2;
    }
    FILE* f = fopen(argv[1], "rb");
    if (!f) return 1;
    uint64_t count = 0;
    fread(&count, 8, 1, f);
    std::vector<TestCase> tests(count);
    fread(tests.data(), sizeof(TestCase), count, f);
    fclose(f);

    void* scratch = mmap(reinterpret_cast<void*>(kScratch), kScratchSize, PROT_READ | PROT_WRITE,
                         MAP_PRIVATE | MAP_ANON | MAP_FIXED, -1, 0);
    if (scratch != reinterpret_cast<void*>(kScratch)) {
        fprintf(stderr, "scratch mapping failed\n");
        return 1;
    }
    size_t codeSize = size_t(count) * 32 + 4096;
    auto* code = static_cast<uint8_t*>(
        mmap(nullptr, codeSize, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANON, -1, 0));
    if (code == MAP_FAILED) {
        fprintf(stderr, "code mapping failed\n");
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

    uint64_t resume = reinterpret_cast<uint64_t>(&xref_resume);
    std::vector<TestResult> results(count);
    for (uint64_t i = 0; i < count; ++i) {
        const TestCase& t = tests[i];
        uint8_t* slot = code + i * 32;
        memcpy(slot, t.code, t.length);
        static const uint8_t jmp[6] = {0xff, 0x25, 0, 0, 0, 0};
        memcpy(slot + t.length, jmp, 6);
        memcpy(slot + t.length + 6, &resume, 8);
        fillScratch(t.memSeed);
        TestResult& r = results[i];
        if (sigsetjmp(g_env, 1) == 0) {
            xref_run(&t.in, &r.out, slot);
            r.memHash = hashScratch();
        } else {
            r.faulted = 1;
        }
    }
    FILE* o = fopen(argv[2], "wb");
    fwrite(results.data(), sizeof(TestResult), count, o);
    fclose(o);
    return 0;
}
