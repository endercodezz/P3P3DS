#pragma once
// Native bodies for ULUS-10512 leaf routines that the AOT generator emits in
// place of the translated code (profiles/p3p/config/native_leaves.txt).
//  [VERIFIED] 2026-11-28, Azahar sampling of slow battle frames: memcpy
//  0x08B73910 (from 0x08B58E8C) and memset 0x08B73CF0 took about 6.3 + 1.5 ms
//  of each 46.8 ms frame as translated code (one checked access per word).
// Exact transcriptions of the guest instructions: same memory effects in the
// same order and same final registers (test_native_libc runs them against the
// interpreter on the EBOOT). Bulk host copies only when both ranges are plain
// RAM and do not overlap; VRAM, overlaps and odd sizes take the guest's loops.
#include "psprecomp/runtime.hpp"

#include <cstdint>
#include <cstring>
#include <span>

namespace psprecomp {

#if defined(PSPRECOMP_AOT_ASSUME_NO_WRITE_WATCH)
inline constexpr bool kP3pNativeBulk = true;
#else
inline constexpr bool kP3pNativeBulk = false; // host write watch: per-access stores
#endif

inline bool p3p_plain_ram(Runtime &rt, std::uint32_t address, std::uint32_t length) {
    const std::uint32_t c = GuestMemory::canonical(address);
    return length != 0u && length <= (16u << 20) && c >= GuestMemory::kPhysicalBase && rt.memory().contains(address, length);
}

inline bool p3p_disjoint(std::uint32_t a, std::uint32_t b, std::uint32_t length) {
    const std::uint32_t x = GuestMemory::canonical(a), y = GuestMemory::canonical(b);
    return x + length <= y || y + length <= x;
}

inline bool p3p_vram(std::uint32_t address, std::uint32_t length) {
    const std::uint32_t c = GuestMemory::canonical(address);
    return c >= GuestMemory::kVramPhysicalBase && length <= GuestMemory::kVramSize &&
           c - GuestMemory::kVramPhysicalBase <= GuestMemory::kVramSize - length;
}

// One bulk copy of a non-overlapping word-aligned block, or false. Into video
// memory through copy_in: the per-word path (write accounting, renderer
// notification for every word) cost about 100 ms for the battle-start copy.
inline bool p3p_bulk_copy(Runtime &rt, std::uint32_t dst, std::uint32_t src, std::uint32_t length) {
    if (p3p_plain_ram(rt, src, length)) {
        const std::uint8_t *from = rt.memory().raw_pointer(src, length);
        if (p3p_plain_ram(rt, dst, length) && p3p_disjoint(src, dst, length)) {
            std::memcpy(rt.memory().raw_pointer(dst, length), from, length);
            return true;
        }
        if (p3p_vram(dst, length)) {
            rt.memory().copy_in(dst, std::span<const std::uint8_t>(from, length));
            return true;
        }
    } else if (p3p_vram(src, length) && p3p_plain_ram(rt, dst, length)) {
        const std::uint8_t *from = rt.memory().raw_pointer(src, length);
        if (from == nullptr) return false;
        std::memcpy(rt.memory().raw_pointer(dst, length), from, length);
        return true;
    }
    return false;
}

// memcpy(dst=a0, src=a1, n=a2) -> v0 = dst (0x08B73910, 292 bytes).
template <bool Bulk, bool Trace = false>
inline auto p3p_native_memcpy_impl(Runtime &rt, AllegrexContext &ctx, const GuestMemory::AotFastView &m) {
    auto &r = ctx.gpr;
    [[maybe_unused]] bool used_bulk = false;
    const std::uint32_t dst = r[4], src = r[5], n = r[6];
    std::uint32_t v0 = (src | dst) & 3u, v1 = r[3], a0 = dst, a1 = src, a3 = src, t0 = r[8], t1 = r[9], t2 = r[10],
                  t4 = r[12];
    const std::uint32_t t3 = dst;
    if (v0 == 0u) {
        t2 = n >> 4u;
        t4 = n & 15u;
        t0 = a0;
        if (t2 != 0u) {
            t1 = 0u;
            const std::uint32_t bytes = t2 * 16u;
            if (Bulk && t2 < (1u << 20) && p3p_bulk_copy(rt, t0, a3, bytes)) {
                if constexpr (Trace) used_bulk = true;
                v0 = m.aot_load32(a3 + bytes - 16u);
                v1 = m.aot_load32(a3 + bytes - 12u);
                a0 = m.aot_load32(a3 + bytes - 8u);
                a1 = m.aot_load32(a3 + bytes - 4u);
                t1 = t2;
                a3 += bytes;
                t0 += bytes;
            } else {
                do {
                    v1 = m.aot_load32(a3 + 4u);
                    a0 = m.aot_load32(a3 + 8u);
                    a1 = m.aot_load32(a3 + 12u);
                    v0 = m.aot_load32(a3);
                    ++t1;
                    m.aot_store32(t0 + 4u, v1);
                    a3 += 16u;
                    m.aot_store32(t0, v0);
                    m.aot_store32(t0 + 8u, a0);
                    m.aot_store32(t0 + 12u, a1);
                    t0 += 16u;
                } while (t1 != t2);
            }
        }
        t2 = t4 >> 2u;
        v1 = n & 3u;
        if (t2 != 0u) {
            t1 = 0u;
            do {
                v0 = m.aot_load32(a3);
                ++t1;
                a3 += 4u;
                m.aot_store32(t0, v0);
                t0 += 4u;
            } while (t2 != t1);
        }
        a1 = a3;
        if (static_cast<std::int32_t>(v1) > 0) {
            a3 = t0;
            v1 = t0 + v1;
            do {
                v0 = m.aot_load8(a1);
                m.aot_store8(a3, static_cast<std::uint8_t>(v0));
                ++a3;
                ++a1;
            } while (a3 != v1);
        }
    } else {
        a1 = static_cast<std::uint32_t>(static_cast<std::int32_t>(n) >> 31) >> 30u;
        v1 = static_cast<std::int32_t>(n) < 0 ? 1u : 0u;
        a0 = v1 == 0u ? n : n + 3u;
        v0 = (n + a1) & 3u;
        a0 = static_cast<std::uint32_t>(static_cast<std::int32_t>(a0) >> 2);
        v1 = v0 - a1;
        a1 = a3;
        a3 = t3;
        if (a0 != 0u) {
            t0 = 0u;
            const std::uint32_t bytes = a0 * 4u;
            if (Bulk && a0 < (1u << 22) && p3p_bulk_copy(rt, a3, a1, bytes)) {
                if constexpr (Trace) used_bulk = true;
                std::memcpy(&v0, rt.memory().raw_pointer(a1 + bytes - 4u, 4u), 4u);
                t0 = a0;
                a1 += bytes;
                a3 += bytes;
            } else {
                auto &mem = rt.memory();
                do {
                    ++t0;
                    v0 = mem.aot_load_word_left(a1 + 3u, v0);
                    v0 = mem.aot_load_word_right(a1, v0);
                    a1 += 4u;
                    mem.aot_store_word_left(a3 + 3u, v0);
                    mem.aot_store_word_right(a3, v0);
                    a3 += 4u;
                } while (a0 != t0);
            }
        }
        const bool tail = static_cast<std::int32_t>(v1) > 0;
        v1 = a3 + v1;
        if (tail) {
            do {
                v0 = m.aot_load8(a1);
                m.aot_store8(a3, static_cast<std::uint8_t>(v0));
                ++a3;
                ++a1;
            } while (a3 != v1);
        }
    }
    v0 = t3;
    r[2] = v0; r[3] = v1; r[4] = a0; r[5] = a1; r[7] = a3; r[8] = t0; r[9] = t1; r[10] = t2; r[11] = t3; r[12] = t4;
    if constexpr (Trace) return used_bulk;
}

// memset(dst=a0, byte=a1, n=a2) -> v0 = dst (0x08B73CF0, 216 bytes).
template <bool Bulk>
inline void p3p_native_memset_impl(Runtime &rt, AllegrexContext &ctx, const GuestMemory::AotFastView &m) {
    auto &r = ctx.gpr;
    const std::uint32_t a0 = r[4];
    std::uint32_t v0, v1 = r[3], a1 = r[5], a2 = r[6], a3 = a0, t0 = r[8];
    const auto seb = [](std::uint32_t x) { return static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int8_t>(x))); };
    const auto fill_bytes = [&](std::uint32_t at, std::uint32_t count, std::uint8_t byte) {
        if (Bulk && p3p_plain_ram(rt, at, count)) std::memset(rt.memory().raw_pointer(at, count), byte, count);
        else for (std::uint32_t i = 0; i < count; ++i) m.aot_store8(at + i, byte);
    };
    v0 = a2 < 16u ? 1u : 0u;
    if (v0 == 0u) {
        v1 = a0 & 3u;
        if (v1 != 0u) {
            v0 = v1 < 4u ? 1u : 0u;
            t0 = seb(a1);
            ++v1;
            if (v0 != 0u) {
                do {
                    ++v1;
                    v0 = (v1 - 1u) < 4u ? 1u : 0u;
                    m.aot_store8(a3, static_cast<std::uint8_t>(t0));
                    --a2;
                    ++a3;
                } while (v0 != 0u);
            }
        }
        a1 &= 0xFFu;
        v1 = a1;
        if (a1 != 0u) {
            v0 = a1 << 8u;
            v0 = a1 | v0;
            v1 = v0 << 16u;
            v1 = v0 | v1;
        }
        t0 = a2 >> 3u;
        a2 &= 7u;
        if (t0 != 0u) {
            const std::uint32_t bytes = t0 * 8u;
            if (Bulk && t0 < (1u << 21) && p3p_plain_ram(rt, a3, bytes)) {
                std::memset(rt.memory().raw_pointer(a3, bytes), static_cast<int>(v1 & 0xFFu), bytes);
                a3 += bytes;
            } else {
                for (std::uint32_t i = 0; i != t0; ++i, a3 += 8u) {
                    m.aot_store32(a3, v1);
                    m.aot_store32(a3 + 4u, v1);
                }
            }
            v0 = t0;
        }
        v0 = a2 < 4u ? 1u : 0u;
        if (v0 == 0u) {
            m.aot_store32(a3, v1);
            a2 -= 4u;
            a3 += 4u;
        }
    }
    v1 = a3;
    if (a2 != 0u) {
        a1 = seb(a1);
        v0 = a2 + a3;
        fill_bytes(v1, v0 - v1, static_cast<std::uint8_t>(a1));
        v1 = v0;
    }
    v0 = a0;
    r[2] = v0; r[3] = v1; r[5] = a1; r[6] = a2; r[7] = a3; r[8] = t0;
}

inline void p3p_native_memcpy(Runtime &rt, AllegrexContext &ctx, const GuestMemory::AotFastView &m) {
    p3p_native_memcpy_impl<kP3pNativeBulk>(rt, ctx, m);
}
inline void p3p_native_memset(Runtime &rt, AllegrexContext &ctx, const GuestMemory::AotFastView &m) {
    p3p_native_memset_impl<kP3pNativeBulk>(rt, ctx, m);
}

} // namespace psprecomp
