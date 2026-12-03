#pragma once

#include <cstddef>
#include <cstdint>

namespace xlate {

enum Gpr : int { RAX, RCX, RDX, RBX, RSP, RBP, RSI, RDI, R8, R9, R10, R11, R12, R13, R14, R15 };

struct alignas(16) CpuState {
    uint64_t gpr[16];
    uint64_t rip;
    uint64_t fsBase;
    uint64_t gsBase;
    uint32_t mxcsr;
    uint32_t df;
    alignas(16) uint8_t xmm[16][16];
    uint64_t flags;
    void* thread;
};

namespace cpu_offsets {
constexpr size_t gpr = offsetof(CpuState, gpr);
constexpr size_t rip = offsetof(CpuState, rip);
constexpr size_t fsBase = offsetof(CpuState, fsBase);
constexpr size_t gsBase = offsetof(CpuState, gsBase);
constexpr size_t mxcsr = offsetof(CpuState, mxcsr);
constexpr size_t df = offsetof(CpuState, df);
constexpr size_t xmm = offsetof(CpuState, xmm);
constexpr size_t flags = offsetof(CpuState, flags);
}

namespace flag_bits {
constexpr uint64_t CF = 1u << 0;
constexpr uint64_t PF = 1u << 2;
constexpr uint64_t ZF = 1u << 6;
constexpr uint64_t SF = 1u << 7;
constexpr uint64_t OF = 1u << 11;
}

}
