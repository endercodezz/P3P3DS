#pragma once
#include "p3p_native_libc.hpp"

namespace psprecomp {

// Pack separate UV, colour and XYZ streams into the game's 24-byte vertices.
// Leave the last vertex to the guest block to reproduce all scratch registers.
inline void pack_particle_vertices(Runtime &rt, AllegrexContext &ctx) {
    auto &r = ctx.gpr;
    if (rt.frontier_diagnostics || !p3p_plain_ram(rt, r[17], 12)) return;
    const auto view = rt.memory().aot_fast_view();
    const auto limit = view.aot_load32(r[17] + 8);
    if (limit > INT32_MAX || r[10] >= limit) return;
    const auto count = limit - r[10] - 1;
    if (!count || count > (16u << 20) / 24) return;
    const unsigned uv_stride = (view.aot_load32(r[17] + 4) & 4) ? 8 : 0;
    const auto bytes = count * 24;
    const auto uv_bytes = uv_stride ? count * 8 : 8;
    if (!p3p_plain_ram(rt, r[6], bytes) ||
        !p3p_plain_ram(rt, r[7], count * 12) ||
        !p3p_plain_ram(rt, r[8], count * 4) ||
        !p3p_plain_ram(rt, r[9], uv_bytes)) return;
    const auto dest = GuestMemory::canonical(r[6]);
    const auto overlaps = [&](unsigned address, unsigned length) {
        const auto src = GuestMemory::canonical(address);
        return dest < src + length && src < dest + bytes;
    };
    if (overlaps(r[7], count * 12) || overlaps(r[8], count * 4) ||
        overlaps(r[9], uv_bytes) || overlaps(r[17], 12)) return;

    auto &mem = rt.memory();
    auto *out = mem.raw_pointer(r[6], bytes);
    const auto *xyz = mem.raw_pointer(r[7], count * 12);
    const auto *color = mem.raw_pointer(r[8], count * 4);
    const auto *uv = mem.raw_pointer(r[9], uv_bytes);
    for (unsigned i = 0; i < count; ++i) {
        std::memcpy(out, uv, 8);
        std::memcpy(out + 8, color, 4);
        std::memcpy(out + 12, xyz, 12);
        out += 24;
        xyz += 12;
        color += 4;
        uv += uv_stride;
    }
    r[6] += bytes;
    r[7] += count * 12;
    r[8] += count * 4;
    r[9] += count * uv_stride;
    r[10] += count;
}
} // namespace psprecomp
