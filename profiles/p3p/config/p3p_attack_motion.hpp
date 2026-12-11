#pragma once
#include "p3p_battle_state.hpp"
#include "psprecomp/runtime.hpp"

namespace psprecomp {
inline std::uint32_t attack_motion_work{};
inline unsigned attack_motion_steps{};

// ULUS-10512 model passes 1 and 2 supply elapsed clip time in f12.
// FUN_08b56ba4 multiplies it by track speed, adds the playhead, then
// applies the clip's own end/loop rules before evaluating the pose.
inline void advance_attack_motion(Runtime &rt, AllegrexContext &ctx) {
    if (!attack_motion_work || (ctx.gpr[31] != 0x08abe924 && ctx.gpr[31] != 0x08aba810) ||
        rt.memory().load32(p3p3ds::profile::battle::kBattleWork) != attack_motion_work ||
        !ctx.gpr[4] || ctx.fpr[12] == 0.0f) return;
    ctx.fpr[12] *= 2.0f;
    ++attack_motion_steps;
}
} // namespace psprecomp
