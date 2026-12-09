#pragma once

namespace p3p3ds::profile {

// [VERIFIED] p3p/p3p-patches/ULUS10512.ini:6-9 (Mod Support).
inline constexpr char kModPrefix[] = "ms0:/PSP/P3P";

// The game's base archives on the disc, in the order the patched game falls back
// to them after the mod chain: p3p-cpk diff/bind compare a mod against these.
// [VERIFIED] docs/CURRENT_STATE.md (io trace: disc0:/PSP_GAME/USRDIR/umd0.cpk, umd1.cpk).
inline constexpr const char *kBaseArchives[] = {"/PSP_GAME/USRDIR/umd0.cpk", "/PSP_GAME/USRDIR/umd1.cpk"};

} // namespace p3p3ds::profile
