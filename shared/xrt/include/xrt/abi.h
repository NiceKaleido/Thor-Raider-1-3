#pragma once

#include "xlate/cpu.h"

#include <cstdint>
#include <cstring>
#include <tuple>
#include <type_traits>
#include <utility>

namespace xrt {

using xlate::CpuState;
using HostFn = void (*)(CpuState*);

namespace abi {

inline uint64_t stackArg(const CpuState* s, int i) {
    uint64_t v;
    std::memcpy(&v, reinterpret_cast<const void*>(s->gpr[xlate::RSP] + 8 + 32 + uint64_t(i - 4) * 8), 8);
    return v;
}

inline uint64_t intArg(const CpuState* s, int i) {
    static constexpr int regs[4] = {xlate::RCX, xlate::RDX, xlate::R8, xlate::R9};
    return i < 4 ? s->gpr[regs[i]] : stackArg(s, i);
}

template <typename T> T arg(const CpuState* s, int i) {
    if constexpr (std::is_same_v<T, float>) {
        float f;
        if (i < 4) std::memcpy(&f, s->xmm[i], 4);
        else {
            uint64_t v = stackArg(s, i);
            std::memcpy(&f, &v, 4);
        }
        return f;
    } else if constexpr (std::is_same_v<T, double>) {
        double d;
        if (i < 4) std::memcpy(&d, s->xmm[i], 8);
        else {
            uint64_t v = stackArg(s, i);
            std::memcpy(&d, &v, 8);
        }
        return d;
    } else if constexpr (std::is_pointer_v<T>) {
        return reinterpret_cast<T>(intArg(s, i));
    } else if constexpr (std::is_same_v<T, CpuState*>) {
        return const_cast<CpuState*>(s);
    } else {
        return static_cast<T>(intArg(s, i));
    }
}

template <typename R> void setResult(CpuState* s, R r) {
    if constexpr (std::is_same_v<R, float>) {
        std::memset(s->xmm[0], 0, 16);
        std::memcpy(s->xmm[0], &r, 4);
    } else if constexpr (std::is_same_v<R, double>) {
        std::memset(s->xmm[0], 0, 16);
        std::memcpy(s->xmm[0], &r, 8);
    } else if constexpr (std::is_pointer_v<R>) {
        s->gpr[xlate::RAX] = reinterpret_cast<uint64_t>(r);
    } else if constexpr (std::is_same_v<R, bool>) {
        s->gpr[xlate::RAX] = r ? 1 : 0;
    } else {
        s->gpr[xlate::RAX] = static_cast<uint64_t>(static_cast<std::make_unsigned_t<std::conditional_t<std::is_enum_v<R>, int, R>>>(r));
    }
}

template <auto F> struct Thunk;

template <typename R, typename... A, R (*F)(A...)> struct Thunk<F> {
    template <size_t... I> static void invoke(CpuState* s, std::index_sequence<I...>) {
        if constexpr (std::is_void_v<R>) {
            F(arg<A>(s, int(I))...);
        } else {
            R r = F(arg<A>(s, int(I))...);
            setResult(s, r);
        }
    }
    static void call(CpuState* s) {
        invoke(s, std::index_sequence_for<A...>{});
        s->gpr[xlate::RSP] += 8;
    }
};

}

template <auto F> constexpr HostFn thunk() { return &abi::Thunk<F>::call; }

}
