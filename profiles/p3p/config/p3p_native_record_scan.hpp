#pragma once

#include "psprecomp/runtime.hpp"

#include <bit>
#include <cstdint>
#include <cstring>

namespace psprecomp {
namespace p3p_record_scan {

inline std::uint32_t read_tag(const std::uint8_t *source) {
    if constexpr (std::endian::native == std::endian::little) {
        std::uint16_t value;
        std::memcpy(&value, source, sizeof(value));
        return value & 0x7FFFu;
    }
    return (static_cast<std::uint32_t>(source[1] & 0x7Fu) << 8u) | source[0];
}

inline std::uint32_t read_stride(const std::uint8_t *source) {
    if constexpr (std::endian::native == std::endian::little) {
        std::uint32_t value;
        std::memcpy(&value, source, sizeof(value));
        return value;
    }
    return static_cast<std::uint32_t>(source[0]) |
           (static_cast<std::uint32_t>(source[1]) << 8u) |
           (static_cast<std::uint32_t>(source[2]) << 16u) |
           (static_cast<std::uint32_t>(source[3]) << 24u);
}

// Both leaves use the same record traversal. Count uses r6 for the end and
// r7 for its count. Find uses r7 for the end and r6 for the match index.
template <bool Find, bool Fast = true>
inline void run(Runtime &rt, AllegrexContext &ctx, const GuestMemory::AotFastView &mem) {
    auto &r = ctx.gpr;
    constexpr std::uint32_t entry = Find ? 0x08B4F890u : 0x08B4F824u;
    constexpr auto end_register = Find ? 7u : 6u;
    constexpr auto result_register = Find ? 6u : 7u;
    const std::uint32_t base = r[4];
    r[2] = 0u;
    if (base == 0u) return;

    if (rt.frontier_diagnostics) rt.diagnostic_pc = entry + 8u;
    r[2] = mem.aot_load32(base + 4u);
    if (rt.frontier_diagnostics) rt.diagnostic_pc = entry + 12u;
    r[3] = static_cast<std::uint32_t>(static_cast<std::int16_t>(mem.aot_load16(base)));
    if constexpr (!Find) r[7] = 0u;
    const std::uint32_t end = base + r[2];
    r[end_register] = end;
    r[2] = end;
    if ((r[3] & 0x8000u) == 0u) {
        if (rt.frontier_diagnostics) rt.diagnostic_pc = entry + (Find ? 28u : 32u);
        r[2] = base + mem.aot_load32(base + 8u);
    }
    r[4] = r[2];
    r[2] = 0u;
    if (r[4] >= end) return;
    if constexpr (Find) r[8] = 0xFFFFFFFFu;

    const std::uint32_t begin = r[4];
    const std::uint32_t size = end - begin;
    const std::uint32_t filter = r[5];
    // The renderer can access EDRAM concurrently. Keep those reads in guest
    // order and use raw pointers only for a bounded span in main RAM.
    constexpr std::uint32_t alias_size = GuestMemory::canonical(0xFFFFFFFFu) + 1u;
    const auto physical = GuestMemory::canonical(begin);
    if (Fast && !rt.frontier_diagnostics && GuestMemory::canonical(base) >= GuestMemory::kPhysicalBase &&
        physical >= GuestMemory::kPhysicalBase &&
        size >= 8u && size <= alias_size - physical) {
        if (const auto *bytes = rt.memory().raw_pointer(begin, size)) {
            std::uint32_t offset = 0u;
            std::uint32_t result = r[result_register];
            std::uint32_t prior_compare = r[3];
            while (offset <= size - 8u) {
                const auto *record = bytes + offset;
                if (filter == 0u || read_tag(record) == filter) {
                    if constexpr (Find) {
                        if (--result == 0xFFFFFFFFu) {
                            r[4] = begin + offset;
                            r[2] = r[4];
                            r[3] = prior_compare;
                            r[6] = result;
                            return;
                        }
                    } else {
                        ++result;
                    }
                }
                offset += read_stride(record + 4u);
                prior_compare = 1u;
            }
            r[result_register] = result;
            r[4] = begin + offset;
            r[3] = r[4] < end;
            if constexpr (!Find) r[2] = result;
            if (r[3] == 0u) return;
        }
    }

    // Keep the original accesses and register state for short headers,
    // noncontiguous memory, and when diagnostic PCs are required.
    do {
        if (filter != 0u) {
            if (rt.frontier_diagnostics) rt.diagnostic_pc = entry + 64u;
            r[2] = mem.aot_load16(r[4]) & 0x7FFFu;
        }
        if (filter == 0u || r[2] == filter) {
            if constexpr (Find) {
                --r[6];
                r[2] = r[4];
                if (r[6] == r[8]) return;
            } else {
                ++r[7];
            }
        }
        if (rt.frontier_diagnostics) rt.diagnostic_pc = entry + 80u;
        r[2] = mem.aot_load32(r[4] + 4u);
        r[4] += r[2];
        r[3] = r[4] < end;
        r[2] = Find ? 0u : r[7];
    } while (r[3] != 0u);
}

template <bool Find>
inline void run_leaf(Runtime &rt, AllegrexContext &ctx, const GuestMemory::AotFastView &mem) {
    run<Find>(rt, ctx, mem);
}

} // namespace p3p_record_scan

inline void p3p_native_record_count(Runtime &rt, AllegrexContext &ctx, const GuestMemory::AotFastView &mem) {
    p3p_record_scan::run_leaf<false>(rt, ctx, mem);
}

inline void p3p_native_record_find(Runtime &rt, AllegrexContext &ctx, const GuestMemory::AotFastView &mem) {
    p3p_record_scan::run_leaf<true>(rt, ctx, mem);
}

} // namespace psprecomp
