#pragma once

namespace p3p3ds::profile {

// Profile alias shared by the PC runner and 3DS (mod_support.hpp).
inline constexpr char kModPrefix[] = "ms0:/PSP/P3P";

// The game's base archives on the disc, in the order the game falls back
// to them after the mod chain: p3p-cpk diff/bind compare a mod against these.
// [VERIFIED] docs/CURRENT_STATE.md (io trace: disc0:/PSP_GAME/USRDIR/umd0.cpk, umd1.cpk).
inline constexpr const char *kBaseArchives[] = {"/PSP_GAME/USRDIR/umd0.cpk", "/PSP_GAME/USRDIR/umd1.cpk"};

} // namespace p3p3ds::profile
