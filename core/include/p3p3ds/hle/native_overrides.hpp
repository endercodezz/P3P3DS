#pragma once
// Native host versions of hot ULUS-10512 guest routines (addresses in
// profiles/p3p/config/native_overrides.hpp). Each one is a line-by-line
// transliteration of the generated AOT code for that routine with the guest
// registers held in locals: same memory accesses in the same order (through
// the same AotFastView accessors), same final registers. Anything the
// transliteration does not cover hands over to the AOT code at that PC.
#include <cstdint>

namespace psprecomp {
class Runtime;
}
namespace p3p3ds {
class KernelState;
}

namespace p3p3ds::hle {

struct NativeOverrideStats {
    bool layla_enabled{};
    std::uint32_t layla_code_hash{}; // hash of the guest code found at load time
    std::uint64_t layla_calls{}, layla_bytes{}, layla_handovers{};
    // check mode (sdmc:/p3p3ds/native_check.txt or host tests): calls compared
    // against the AOT code and how many differed (memory or registers).
    std::uint64_t layla_checked{}, layla_mismatches{};
    // calls decompressed on the host worker while the PSP thread waited
    std::uint64_t layla_on_worker{};
    // the calling PSP thread's priority and how many threads were held back
    // (equal or lower priority) during its first job on the worker
    std::int32_t layla_thread_priority{};
    std::uint32_t layla_held_threads{};
    // Tartarus minimap with nearest sampling: draw calls seen, GE texture-filter
    // commands rewritten, calls whose list could not be followed.
    bool minimap_enabled{};
    std::uint64_t minimap_calls{}, minimap_rewrites{}, minimap_skipped{};
};
// Registers the minimap nearest-filter wrapper (native_minimap.cpp) when the guest code matches.
void register_minimap_nearest(psprecomp::Runtime &rt, NativeOverrideStats &stats);

// Registers the overrides whose guest code matches the profile. Call after
// the generated functions and HLE modules are registered. check: run the AOT
// routine as well on every call and compare (slow; diagnostics only).
// kernel: large decompressions run on its host worker (KernelState::io()
// worker) while the calling PSP thread waits and the others keep running;
// nullptr or a worker without a thread: always on the game's thread.
void register_native_overrides(psprecomp::Runtime &rt, bool check, KernelState *kernel = nullptr);
[[nodiscard]] const NativeOverrideStats &native_override_stats() noexcept;
// FNV-1a of the guest words in [begin, end) (validation of patched code).
[[nodiscard]] std::uint32_t guest_code_hash(psprecomp::Runtime &rt, std::uint32_t begin, std::uint32_t end);

} // namespace p3p3ds::hle
