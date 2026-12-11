#pragma once
#include <cstdint>
#include <vector>

namespace psprecomp {
class Runtime;
}

namespace p3p3ds {
class KernelState;
}

namespace p3p3ds::hle {

void register_all_hle_modules(psprecomp::Runtime &runtime, KernelState &kernel);
void register_utils_module(psprecomp::Runtime &runtime, KernelState &kernel);
// Vblanks of the game's scePowerSetClockFrequency calls (P3P sets the clock when
// a battle starts and ends): a battle marker for unattended measurements.
[[nodiscard]] const std::vector<std::uint64_t> &power_clock_vblanks() noexcept;
void register_ctrl_module(psprecomp::Runtime &runtime, KernelState &kernel);
void register_utility_module(psprecomp::Runtime &runtime, KernelState &kernel);

} // namespace p3p3ds::hle
