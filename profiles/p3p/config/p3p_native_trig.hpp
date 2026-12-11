#pragma once

#include "psprecomp/runtime.hpp"

#include <array>
#include <bit>
#include <cmath>

namespace psprecomp {

// These two animation helpers execute vcst, vmul, then vsin/vcos. vcst
// consumes the incoming prefixes, including a possible mask on its output.
// The rounded intermediate is significant even though the constants are
// reciprocals. Keep both stack words visible to guest code.
template<bool Cosine>
inline void p3p_native_trig(Runtime &rt, AllegrexContext &ctx,
                            const GuestMemory::AotFastView &mem) {
    constexpr std::uint32_t pc = Cosine ? 0x08B67DE4u : 0x08B67FACu;
    ctx.gpr[29] -= 16;
    if (rt.frontier_diagnostics) rt.diagnostic_pc = pc + 4;
    mem.aot_store32(ctx.gpr[29] + 4, std::bit_cast<std::uint32_t>(ctx.fpr[12]));
    if (rt.frontier_diagnostics) rt.diagnostic_pc = pc + 8;
    const auto input = mem.aot_load32(ctx.gpr[29] + 4);
    ctx.set_vfpu_scalar_bits_ct<0>(input);
    constexpr float scale[4]{std::bit_cast<float>(0x3F22F983u)};
    ctx.write_vfpu_vector_with_destination_prefix_ct<32, 1>(scale);
    const float normalized = std::bit_cast<float>(input) *
                             std::bit_cast<float>(ctx.vfpu_scalar_bits_ct<32>());
    const float angle = normalized * 1.57079632679489661923f;
    const auto key = std::bit_cast<std::uint32_t>(angle);
    struct Entry { std::uint32_t key; float result; };
    // Handle +0 before looking up a zero-initialized entry.
    // Only the game thread runs AOT on the console.
#ifdef __3DS__
    static std::array<Entry, 256> cache{};
#else
    static thread_local std::array<Entry, 256> cache{};
#endif
    auto &entry = cache[(key ^ (key >> 11) ^ (key >> 21)) & 255];
    float result;
    if (key == 0) result = Cosine ? 1.0f : 0.0f;
    else if (entry.key == key) result = entry.result;
    else {
        result = Cosine ? std::cos(angle) : std::sin(angle);
        entry = {key, result};
    }
    ctx.set_vfpu_scalar_bits_ct<0>(std::bit_cast<std::uint32_t>(result));
    if (rt.frontier_diagnostics) rt.diagnostic_pc = pc + 24;
    mem.aot_store32(ctx.gpr[29], ctx.vfpu_scalar_bits_ct<0>());
    if (rt.frontier_diagnostics) rt.diagnostic_pc = pc + 28;
    ctx.fpr[0] = std::bit_cast<float>(mem.aot_load32(ctx.gpr[29]));
    ctx.gpr[29] += 16;
}
} // namespace psprecomp
