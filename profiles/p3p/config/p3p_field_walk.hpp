#pragma once

#include "psprecomp/runtime.hpp"
#include <algorithm>
#include <bit>

namespace psprecomp {

// ULUS-10512 FUN_088d56f0 reads these before choosing a movement vector.
// Check all original values before applying the New 3DS field controls.
inline bool tune_field_pad(GuestMemory &mem) {
    constexpr std::uint32_t low = 0x08BAC5BC, high = 0x08BAC5C0, run = 0x08BAC5D4;
    if (mem.load32(low) != std::bit_cast<std::uint32_t>(-48.f) ||
        mem.load32(high) != std::bit_cast<std::uint32_t>(48.f) ||
        mem.load32(run) != std::bit_cast<std::uint32_t>(125.f)) return false;
    mem.store32(low, std::bit_cast<std::uint32_t>(-12.f));
    mem.store32(high, std::bit_cast<std::uint32_t>(12.f));
    mem.store32(run, std::bit_cast<std::uint32_t>(100.f));
    return true;
}

inline float field_walk_scale(double elapsed_seconds) {
    // Resume at ordinary stride after a pause or a new input. Limit the
    // distance submitted to the game's movement routine on a single update.
    if (!(elapsed_seconds > 0 && elapsed_seconds <= 0.1)) return 1.0f;
    return static_cast<float>(std::clamp(1.15 * 30.0 * elapsed_seconds, 0.65, 1.75));
}

// ULUS-10512: FUN_088a6e38() returns the global field work at 0x08C3C6C0;
// offset +0x0c holds the "player pad proc" sdkTask created by FUN_088d6204
// with callback FUN_088d56f0 (0x088D56F0) and 0x90-byte work at +0x38.
// sdkTask.c (FUN_08a99fc0) marks live tasks with (flags & 0x0f) == 2,
// skips tasks with bit 0x20 set (e.g. Camp Menu pauses the field root tree
// via 0x08A9A95C), and blanks pad input when bit 0x10 is set.
// FUN_088d56f0 only reads movement input when work[0] == 1 and neither lock
// flag work[0x17] (+0x5c, FUN_088d5690) nor work[0x18] (+0x60, FUN_088d62e0)
// is 1.
inline bool tartarus_walk_active(const GuestMemory &mem) {
    constexpr std::uint32_t kFieldWork = 0x08C3C6C0u;
    constexpr std::uint32_t kPlayerPadTaskOffset = 0x0Cu;
    constexpr std::uint32_t kPlayerPadCallback = 0x088D56F0u;
    if (!mem.contains(kFieldWork + kPlayerPadTaskOffset, 4u)) return false;
    const std::uint32_t task = mem.load32(kFieldWork + kPlayerPadTaskOffset);
    if (!task || !mem.contains(task, 0x40u)) return false;
    if (mem.load32(task + 0x30u) != kPlayerPadCallback) return false;
    const std::uint32_t flags = mem.load32(task + 0x1Cu);
    if ((flags & 0x0Fu) != 2u || (flags & 0x30u) != 0u) return false;
    const std::uint32_t work = mem.load32(task + 0x38u);
    if (!work || !mem.contains(work, 0x90u)) return false;
    return mem.load32(work + 0x00u) == 1u &&
           mem.load32(work + 0x5Cu) != 1u &&
           mem.load32(work + 0x60u) != 1u;
}

inline void adjust_field_stride(Runtime &rt, AllegrexContext &ctx) {
#ifdef __3DS__
    float field_stride_factor(Runtime &);
    // [VERIFIED] ULUS-10512 FUN_088d56f0, after analogue magnitude
    // calculation and before FUN_088bd7e4 scales the movement vector.
    ctx.fpr[20] *= field_stride_factor(rt);
#else
    (void)rt;
    (void)ctx;
#endif
}
} // namespace psprecomp
