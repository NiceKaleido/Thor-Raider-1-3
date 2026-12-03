#pragma once

#include "xlate/cpu.h"

#include <cstdint>
#include <cstring>

namespace difftest {

constexpr uint64_t kScratch = 0x300000000ull;
constexpr uint64_t kScratchSize = 0x10000;
constexpr uint64_t kStackTop = kScratch + 0x8000;
constexpr uint64_t kFlagMask = 0x8d5;

struct TestCase {
    uint64_t address;
    uint8_t code[16];
    uint8_t length;
    uint8_t pad[7];
    xlate::CpuState in;
    uint64_t memSeed;
};

struct TestResult {
    xlate::CpuState out;
    uint64_t memHash;
    uint32_t faulted;
    uint32_t pad;
};

inline uint64_t xorshift(uint64_t& s) {
    s ^= s << 13;
    s ^= s >> 7;
    s ^= s << 17;
    return s;
}

inline void fillScratch(uint64_t seed) {
    uint64_t s = seed | 1;
    auto* p = reinterpret_cast<uint64_t*>(kScratch);
    for (uint64_t i = 0; i < kScratchSize / 8; ++i) p[i] = xorshift(s);
}

inline uint64_t hashScratch() {
    uint64_t h = 1469598103934665603ull;
    auto* p = reinterpret_cast<const uint8_t*>(kScratch);
    for (uint64_t i = 0; i < kScratchSize; ++i) {
        h ^= p[i];
        h *= 1099511628211ull;
    }
    return h;
}

}
