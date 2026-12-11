#pragma once
// Host work off the game's thread: large UMD reads and native decompression.
// One worker thread runs submitted jobs in submission order. The PSP thread
// that submitted a job waits for it with a retried PSP wait (ThreadManager
// WaitInfo::retry), so the other PSP threads (sound, rendering) keep running
// on the game's thread meanwhile instead of stalling behind a host call.
//
// Without a worker thread (PC runner, unit tests, thread creation failed)
// submit() runs the job before it returns: the PSP-visible behaviour is then
// exactly the synchronous one, and deterministic replays stay unchanged.
#include <atomic>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <mutex>

namespace p3p3ds {

struct HostWorkerHooks {
    // Runs entry(arg) on another thread; false when no thread could be created.
    std::function<bool(void (*entry)(void *), void *arg)> start;
    std::function<void()> join;   // waits for that thread after it returned
    void (*signal)() = nullptr;   // wakes the worker (job queued or stop)
    void (*idle_wait)() = nullptr; // worker side: sleeps until signal() (or a short timeout)
    // Game's thread: a short host sleep (about 0.5 ms) when a PSP thread found
    // its job unfinished, so virtual time cannot run ahead of the work.
    void (*retry_wait)() = nullptr;
};

struct HostWorkerStats {
    std::uint64_t jobs{}, inline_jobs{}, retries{};
    std::atomic<std::uint64_t> busy{}; // clock units the worker spent in jobs (clock hook)
};

class HostWorker {
public:
    using Job = std::function<std::int64_t()>;

    HostWorker() = default;
    HostWorker(const HostWorker &) = delete;
    HostWorker &operator=(const HostWorker &) = delete;
    ~HostWorker() { stop(); }

    // Starts the worker thread; false: jobs keep running inline.
    bool start(HostWorkerHooks hooks, std::uint64_t (*clock)() = nullptr);
    void stop();
    [[nodiscard]] bool threaded() const noexcept { return threaded_; }

    // Queues a job and returns its ticket (never 0). Inline mode: the job has
    // already run when submit() returns.
    std::uint64_t submit(Job job);
    [[nodiscard]] bool done(std::uint64_t ticket) const noexcept {
        return completed_.load(std::memory_order_acquire) >= ticket;
    }
    [[nodiscard]] std::uint64_t completed_jobs() const noexcept {
        return completed_.load(std::memory_order_acquire);
    }
    // Result of a finished job; removes it (call once, after done()).
    std::int64_t take_result(std::uint64_t ticket);
    // Called by a PSP thread's retry that found its job unfinished: counts the
    // retry and, when no other PSP thread can run (others_ready false), waits
    // a little host time (retry_wait hook) so virtual time cannot run ahead.
    void retry_pause(bool others_ready = false);

    [[nodiscard]] const HostWorkerStats &stats() const noexcept { return stats_; }

private:
    static void entry(void *self);
    void loop();

    struct Queued { std::uint64_t ticket{}; Job job; };
    HostWorkerHooks hooks_;
    std::uint64_t (*clock_)() = nullptr;
    bool threaded_{};
    mutable std::mutex lock_;
    std::deque<Queued> queue_;
    std::map<std::uint64_t, std::int64_t> results_;
    bool stop_{};
    std::uint64_t next_ticket_{1};
    std::atomic<std::uint64_t> completed_{0};
    HostWorkerStats stats_;
};

// True on the worker thread: host profiling (game's-thread time accounting)
// skips work done there.
bool &on_host_worker_thread() noexcept;

} // namespace p3p3ds
