#pragma once
// Optional wall-time accounting (runner --profile) of the parts of a run that
// are not AOT code: interpreter fallback, GE rendering and host file reads
// (VFS sources; they run inside HLE calls). HLE time is kept by
// psprecomp::runtime_profile(). Off by default: no clock reads.
#include <chrono>
#include <cstdint>

namespace p3p3ds {

struct HostProfile {
    bool enabled{};
    // The *_ns fields count `clock` units: steady-clock nanoseconds by
    // default; a host with a cheaper counter sets clock and ns_per_unit (New
    // 3DS: raw system ticks, no division per measurement).
    std::uint64_t (*clock)() noexcept = nullptr;
    double ns_per_unit{1.0};
    // Units one clock read adds to a timed interval (New 3DS: svcGetSystemTick
    // is a system call, about 340 ticks in Azahar). Measured by the host at
    // start and subtracted from every timed scope; 0: not measured.
    std::uint64_t clock_cost{};
    std::uint64_t interpreter_ns{}, interpreter_entries{};
    std::uint64_t render_ns{}, render_calls{};
    std::uint64_t io_ns{}, io_calls{}, io_bytes{};
    std::uint64_t ge_commands{}; // GE display-list commands executed (counted always, one add per command)
    // Guest time between a list enqueue and the game's next wait for the GE
    // (sceGeDrawSync / sceGeListSync mode 0): what a GE back end on another
    // core could overlap. And the GE finish callbacks' own guest code.
    std::uint64_t ge_window_ns{}, ge_windows{}, ge_callback_ns{}, ge_callbacks{};
    // Whole GeManager::pump calls (list parsing + draw posting, which render_ns
    // samples): parsing = pump - render.
    std::uint64_t ge_pump_ns{}, ge_pumps{};
    std::uint32_t render_sample{}; // sampled render scopes (SampledProfileScope)
    bool time_draws{true};
};

// True on the host worker thread (host_worker.cpp): its time is not the
// game's thread's, so the scopes below skip it.
bool &on_host_worker_thread() noexcept;

inline HostProfile &host_profile() noexcept {
    static HostProfile profile;
    return profile;
}

inline std::uint64_t profile_now(const HostProfile &p) noexcept {
    if (p.clock != nullptr) return p.clock();
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

// Adds the scope's duration to `ns` and increments `calls` when profiling is on.
class ProfileScope {
public:
    ProfileScope(std::uint64_t &ns, std::uint64_t &calls) noexcept
        : ns_(ns), calls_(calls), on_(host_profile().enabled && !on_host_worker_thread()) {
        if (on_) start_ = profile_now(host_profile());
    }
    ~ProfileScope() {
        if (!on_) return;
        const std::uint64_t elapsed = profile_now(host_profile()) - start_;
        const std::uint64_t cost = host_profile().clock_cost;
        ns_ += elapsed > cost ? elapsed - cost : 0u;
        ++calls_;
    }
    ProfileScope(const ProfileScope &) = delete;
    ProfileScope &operator=(const ProfileScope &) = delete;

private:
    std::uint64_t &ns_, &calls_;
    bool on_;
    std::uint64_t start_{};
};

// For frequent scopes of similar cost (one per GE primitive): every call is
// counted, one in 2^kShift is timed and its duration (less the clock's own
// cost) added 2^kShift times. 1 in 32: battles post ~54,000 draws per second
// and each timed one costs two clock reads (system calls on the New 3DS).
class SampledProfileScope {
public:
    static constexpr std::uint32_t kShift = 5;
    SampledProfileScope(std::uint64_t &ns, std::uint64_t &calls) noexcept : ns_(ns) {
        auto &p = host_profile();
        if (!p.enabled) return;
        ++calls;
        on_ = p.time_draws && (++p.render_sample & ((1u << kShift) - 1u)) == 0u;
        if (on_) start_ = profile_now(p);
    }
    ~SampledProfileScope() {
        if (!on_) return;
        const std::uint64_t elapsed = profile_now(host_profile()) - start_;
        const std::uint64_t cost = host_profile().clock_cost;
        ns_ += (elapsed > cost ? elapsed - cost : 0u) << kShift;
    }
    SampledProfileScope(const SampledProfileScope &) = delete;
    SampledProfileScope &operator=(const SampledProfileScope &) = delete;

private:
    std::uint64_t &ns_;
    bool on_{};
    std::uint64_t start_{};
};

} // namespace p3p3ds
