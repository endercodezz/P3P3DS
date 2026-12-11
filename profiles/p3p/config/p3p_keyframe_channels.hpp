#pragma once
#include "p3p_native_libc.hpp"

namespace psprecomp {

// FUN_08b57b58 calls FUN_08b58020 for each channel. The guest expands
// its own 16-bit format, including non-IEEE encodings for denormals and
// infinities. Leave the last conversion to the guest to set scratch registers.
inline void decode_keyframe_channels(Runtime &rt, AllegrexContext &ctx) {
    auto &r = ctx.gpr;
    if (rt.frontier_diagnostics || r[16] < 2 || r[16] > 4096 || r[18] > 4096) return;
    const auto count = r[16] - 1;
    const auto source_size = (count - 1) * r[18] + 2;
    const auto output_size = count * 4;
    if (!p3p_plain_ram(rt, r[17], source_size) || !p3p_plain_ram(rt, r[21], output_size))
        return;
    const auto src = GuestMemory::canonical(r[17]);
    const auto dst = GuestMemory::canonical(r[21]);
    if (dst < src + source_size && src < dst + output_size) return;
    const auto *input = rt.memory().raw_pointer(src, source_size);
    auto *output = rt.memory().raw_pointer(dst, output_size);
    for (unsigned i = 0; i < count; ++i) {
        const auto *channel = input + i * r[18];
        const unsigned word = channel[0] | (unsigned(channel[1]) << 8);
        unsigned result = (word & 0x8000u) << 16;
        if (word & 0x7fffu) result |= ((word & 0x7fffu) << 13) + (112u << 23);
        output[4*i] = static_cast<std::uint8_t>(result);
        output[4*i+1] = static_cast<std::uint8_t>(result >> 8);
        output[4*i+2] = static_cast<std::uint8_t>(result >> 16);
        output[4*i+3] = static_cast<std::uint8_t>(result >> 24);
    }
    r[16] = 1;
    r[17] += count * r[18];
    r[21] += output_size;
}
} // namespace psprecomp
