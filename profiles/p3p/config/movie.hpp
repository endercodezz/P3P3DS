#pragma once
// ULUS-10512 movie files, for developer tools that read them from the user's ISO
// (platform/3ds/mvd_probe.cpp, #198).

namespace p3p3ds::profile {

// [VERIFIED] PC runner: the opening movie the game plays (100 s, 2,997 pictures;
// docs/CURRENT_STATE.md "Opening movie, title screen and attract loop").
inline constexpr char kOpeningMovie[] = "PSP_GAME/USRDIR/sound/pmsf/P3OPMV_P3P.pmsf";

} // namespace p3p3ds::profile
