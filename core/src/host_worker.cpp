// Host work off the game's thread: see host_worker.hpp.
#include "p3p3ds/host_worker.hpp"

#include <utility>

namespace p3p3ds {

bool &on_host_worker_thread() noexcept {
    static thread_local bool on_worker = false;
    return on_worker;
}

bool HostWorker::start(HostWorkerHooks hooks, std::uint64_t (*clock)()) {
    if (threaded_ || !hooks.start || hooks.signal == nullptr || hooks.idle_wait == nullptr) return false;
    hooks_ = std::move(hooks);
    clock_ = clock;
    stop_ = false;
    threaded_ = hooks_.start(&HostWorker::entry, this);
    return threaded_;
}

void HostWorker::stop() {
    if (!threaded_) return;
    {
        std::lock_guard guard(lock_);
        stop_ = true;
    }
    hooks_.signal();
    if (hooks_.join) hooks_.join();
    threaded_ = false;
}

std::uint64_t HostWorker::submit(Job job) {
    ++stats_.jobs;
    if (!threaded_) {
        ++stats_.inline_jobs;
        const std::uint64_t ticket = next_ticket_++;
        const std::int64_t result = job();
        {
            std::lock_guard guard(lock_);
            results_[ticket] = result;
        }
        completed_.store(ticket, std::memory_order_release);
        return ticket;
    }
    std::uint64_t ticket = 0;
    {
        std::lock_guard guard(lock_);
        ticket = next_ticket_++;
        queue_.push_back({ticket, std::move(job)});
    }
    hooks_.signal();
    return ticket;
}

std::int64_t HostWorker::take_result(std::uint64_t ticket) {
    std::lock_guard guard(lock_);
    const auto it = results_.find(ticket);
    if (it == results_.end()) return 0;
    const std::int64_t result = it->second;
    results_.erase(it);
    return result;
}

void HostWorker::retry_pause(bool others_ready) {
    ++stats_.retries;
    if (!others_ready && hooks_.retry_wait != nullptr) hooks_.retry_wait();
}

void HostWorker::entry(void *self) { static_cast<HostWorker *>(self)->loop(); }

void HostWorker::loop() {
    on_host_worker_thread() = true;
    for (;;) {
        Queued item;
        {
            std::lock_guard guard(lock_);
            if (!queue_.empty()) {
                item = std::move(queue_.front());
                queue_.pop_front();
            } else if (stop_) {
                return;
            }
        }
        if (!item.job) {
            hooks_.idle_wait();
            continue;
        }
        const std::uint64_t start = clock_ != nullptr ? clock_() : 0u;
        const std::int64_t result = item.job();
        if (clock_ != nullptr) stats_.busy.fetch_add(clock_() - start, std::memory_order_relaxed);
        {
            std::lock_guard guard(lock_);
            results_[item.ticket] = result;
        }
        completed_.store(item.ticket, std::memory_order_release);
    }
}

} // namespace p3p3ds
