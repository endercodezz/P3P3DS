#pragma once
// ULUS-10512 battle state, read by the 3DS input layer (Circle Pad as D-pad in battle).
// Relocated runtime addresses (load base 0x08804000).
//
//  [VERIFIED] 2026-12-02, Ghidra (FUN_089b974c, FUN_089b9600):
//  FUN_089b974c (battle setup, "../skeleton/src/battle/btlMain.c") allocates the
//  0xF14-byte battle work and stores it in kBattleWork, then sets game flag 0x1407
//  and creates the "battle" / "battle draw 3d" tasks. The "battle" task's exit
//  routine FUN_089b9600 frees it and writes 0 to kBattleWork. So the word is
//  non-zero exactly from battle setup to battle teardown (menus, results included).
#include <cstdint>
#include "psprecomp/guest_memory.hpp"

namespace p3p3ds::profile::battle {

inline constexpr std::uint32_t kBattleWork = 0x08C40D08u; // u32 pointer, 0 outside battle

// [VERIFIED] FUN_08b14550 calls sceDisplayWaitVblankStartMultiCB(2)
// at 0x08B14558. Five battle updates wait nine vblanks instead of ten.
inline constexpr std::uint32_t kFrameWaitReturn = 0x08B14560u;
// [VERIFIED] FUN_089ce06c dispatches eligible action nodes through the
// 12-byte records at 08bfb0a8. Each record's third word names the state.
inline bool attack_playing(const psprecomp::GuestMemory &mem, std::uint32_t work) {
    if (!mem.contains(work, 0x174)) return false;
    auto node = mem.load32(work + 0x170);
    for (unsigned i = 0; node && i < 64; ++i) {
        if (!mem.contains(node, 0x4c8)) return false;
        if ((mem.load16(node + 0x18) & 1) && !(mem.load16(node + 0x1a) & 4)) {
            switch (mem.load16(node + 0xc)) {
            case 13: // PURSUIT
            case 17: // ATTACK
            case 18: // SKILL
            case 20: // SUMMON
            case 31: // ROUNDUP
                return true;
            }
        }
        node = mem.load32(node + 0x4c4);
    }
    return false;
}
// FUN_089bb410 appends a task to one of four lists and gives it a two-word
// identifier. Follow the last task captured per list across later updates.
struct AttackPlayback {
    struct Task { std::uint32_t address{}, low{}, high{}; };
    Task tails[4]{};
    Task previous[4]{};
    std::uint32_t battle{};
    bool dispatched{};

    bool active(const psprecomp::GuestMemory &mem, std::uint32_t work) {
        if (work != battle) { *this = {}; battle = work; }
        if (!work || !mem.contains(work, 0x1b4)) return false;
        const bool action = attack_playing(mem, work);
        bool playing = action;
        for (unsigned queue = 0; queue < 4; ++queue) {
            const auto list = work + 0x194 + 8 * queue;
            auto &task = tails[queue];
            const auto tail = mem.load32(list);
            Task current{};
            if (tail && mem.contains(tail, 0x84))
                current = {tail, mem.load32(tail + 0x58), mem.load32(tail + 0x5c)};
            const auto before = previous[queue];
            previous[queue] = current;
            if ((action || dispatched) && current.address &&
                (before.address != tail || before.low != current.low || before.high != current.high)) {
                task = current;
            }
            if (!task.address) continue;
            bool found = false;
            auto node = tail;
            for (unsigned i = 0; node && i < 128 && mem.contains(node, 0x84); ++i) {
                if (node == task.address) {
                    found = mem.load32(node + 0x58) == task.low && mem.load32(node + 0x5c) == task.high;
                    break;
                }
                node = mem.load32(node + 0x80);
            }
            if (!found) task = {};
            playing |= found;
        }
        dispatched = action;
        return playing;
    }
};
inline bool shorten_frame_wait(unsigned &phase, std::uint32_t caller, bool battle) {
    if (caller != kFrameWaitReturn) return false;
    if (!battle) { phase = 0; return false; }
    phase = (phase + 1) % 5;
    return phase == 0;
}

} // namespace p3p3ds::profile::battle
