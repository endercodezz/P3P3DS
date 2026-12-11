// GE back end on a worker thread: see async_renderer.hpp.
//
// The queue is a single-producer / single-consumer byte ring. Records are
// [Header][payload] rounded to 8 bytes; a Wrap record sends the reader back
// to the start when a record does not fit before the end. head_ (producer)
// and tail_ (consumer) are published with release / read with acquire, so
// everything written before a record -- its payload, and guest memory the
// game wrote before the GE command -- is visible to the worker.
#include "p3p3ds/ge/async_renderer.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <type_traits>

extern "C" {
volatile std::uint32_t p3p_gpu_phase = 0; // declared in async_renderer.hpp
}

namespace p3p3ds::ge {
namespace {

// Snapshot the register and matrix prefix directly. CLUT data travels in
// its own record, so append the version separately.
static_assert(std::is_standard_layout_v<GeRegisters> && std::is_trivially_copyable_v<GeRegisters>);
constexpr std::size_t kRegisterBytes = offsetof(GeRegisters, clut);
constexpr std::size_t kStateBytes = kRegisterBytes + sizeof(GeRegisters::state_version);

struct ClutPayload {
    std::array<std::uint32_t, 256> clut;
    std::uint32_t clut_words;
    std::uint32_t pad;
    std::uint64_t clut_hash;
};
struct DrawPayload {
    psprecomp::GuestMemory *memory;
    std::uint32_t prim, count, vertex, index;
};
struct TransferPayload {
    psprecomp::GuestMemory *memory;
};
struct CallPayload {
    std::function<void(GeRenderer &)> *fn;
};

// StateDelta: what changed since the previous State/StateDelta record, then
// (index, value) word pairs and the changed matrices, in matrix_dirty bit order.
struct DeltaHeader {
    std::uint32_t registers;    // (index, value) pairs that follow
    std::uint32_t matrices;     // GeRegisters::matrix_dirty bits of the matrices that follow
    std::uint64_t state_version;
};

// Changed matrix bit -> its floats (bone 0-7, world, view, proj, tgen).
template <class Regs, class F>
void for_each_dirty_matrix(Regs &r, std::uint32_t mask, F &&f) {
    for (std::uint32_t i = 0; i < 8u; ++i)
        if (mask & (1u << i)) f(&r.bone[i * 12u], 12u);
    if (mask & GeRegisters::kWorldDirty) f(r.world.data(), 12u);
    if (mask & GeRegisters::kViewDirty) f(r.view.data(), 12u);
    if (mask & GeRegisters::kProjDirty) f(r.proj.data(), 16u);
    if (mask & GeRegisters::kTgenDirty) f(r.tgen.data(), 12u);
}

constexpr std::uint32_t round8(std::size_t n) { return static_cast<std::uint32_t>((n + 7u) & ~std::size_t{7}); }
constexpr std::size_t kMinQueue = 64u << 10;

} // namespace

AsyncRenderer::AsyncRenderer(std::unique_ptr<GeRenderer> inner, std::size_t queue_bytes, WorkerHooks hooks, bool drain_on_sync)
    : inner_(std::move(inner)), hooks_(std::move(hooks)), drain_on_sync_(drain_on_sync) {
    if (!hooks_.start) return;
    ring_.resize(round8(std::max(queue_bytes, kMinQueue)));
    threaded_ = hooks_.start(&AsyncRenderer::worker_entry, this);
    if (!threaded_) {
        ring_.clear();
        ring_.shrink_to_fit();
    }
}

AsyncRenderer::~AsyncRenderer() {
    if (!threaded_) return;
    push(Type::Stop, nullptr, 0);
    drain();
    if (hooks_.join) hooks_.join();
}

void AsyncRenderer::worker_entry(void *self) { static_cast<AsyncRenderer *>(self)->worker_loop(); }

void AsyncRenderer::worker_loop() {
    const auto cap = static_cast<std::uint32_t>(ring_.size());
    bool busy = false;
    std::uint64_t busy_start = 0;
    // Polls while records keep coming (draws arrive microseconds apart), then
    // sleeps until the game's thread publishes again (see WorkerHooks::sleep).
    constexpr std::uint32_t kSpinPolls = 50u;
    const bool can_sleep = hooks_.sleep != nullptr && hooks_.wake != nullptr;
    std::uint32_t idle_polls = 0;
    for (;;) {
        std::uint32_t t = tail_.load(std::memory_order_relaxed);
        if (t == head_.load(std::memory_order_acquire)) {
            if (busy) { // busy time is taken per stretch of work, not per record
                stats_.busy.fetch_add(now() - busy_start, std::memory_order_relaxed);
                busy = false;
            }
            if (can_sleep && ++idle_polls > kSpinPolls) {
                sleeping_.store(true, std::memory_order_seq_cst);
                if (t == head_.load(std::memory_order_seq_cst)) hooks_.sleep();
                sleeping_.store(false, std::memory_order_relaxed);
                idle_polls = 0;
            } else {
                pause();
            }
            continue;
        }
        idle_polls = 0;
        if (!busy) {
            busy = true;
            busy_start = now();
        }
        Header header;
        std::memcpy(&header, &ring_[t], sizeof header);
        const std::uint8_t *payload = &ring_[t] + sizeof(Header);
        bool stop = false;
        switch (header.type) {
        case Type::Wrap:
            tail_.store(0u, std::memory_order_release);
            continue;
        case Type::State: {
            std::memcpy(static_cast<void *>(&worker_regs_), payload, kRegisterBytes);
            std::memcpy(&worker_regs_.state_version, payload + kRegisterBytes, sizeof worker_regs_.state_version);
            break;
        }
        case Type::StateDelta: {
            DeltaHeader d;
            std::memcpy(&d, payload, sizeof d);
            const std::uint8_t *p = payload + sizeof d;
            for (std::uint32_t i = 0; i < d.registers; ++i, p += 8) {
                std::uint32_t pair[2];
                std::memcpy(pair, p, sizeof pair);
                worker_regs_.reg[pair[0] & 0xFFu] = pair[1];
            }
            for_each_dirty_matrix(worker_regs_, d.matrices, [&p](float *m, std::uint32_t n) {
                std::memcpy(m, p, n * sizeof(float));
                p += n * sizeof(float);
            });
            worker_regs_.state_version = d.state_version;
            break;
        }
        case Type::Clut: {
            ClutPayload c;
            std::memcpy(&c, payload, sizeof c);
            worker_regs_.clut = c.clut;
            worker_regs_.clut_words = c.clut_words;
            worker_regs_.clut_hash = c.clut_hash;
            break;
        }
        case Type::Draw: {
            DrawPayload d;
            std::memcpy(&d, payload, sizeof d);
            inner_->draw(*d.memory, worker_regs_, static_cast<Prim>(d.prim), d.count, d.vertex, d.index);
            break;
        }
        case Type::Transfer: {
            TransferPayload d;
            std::memcpy(&d, payload, sizeof d);
            inner_->transfer(*d.memory, worker_regs_);
            break;
        }
        case Type::Sync:
            inner_->sync();
            break;
        case Type::Call: {
            CallPayload c;
            std::memcpy(&c, payload, sizeof c);
            (*c.fn)(*inner_);
            delete c.fn;
            break;
        }
        case Type::Stop:
            stop = true;
            break;
        }
        t += header.bytes;
        if (t == cap) t = 0;
        if (stop) stats_.busy.fetch_add(now() - busy_start, std::memory_order_relaxed);
        tail_.store(t, std::memory_order_release);
        if (stop) return;
    }
}

// Room for one record of `bytes` (a multiple of 8, far below the queue size);
// waits while the worker has not freed enough. One byte always stays free, so
// head == tail means empty.
std::uint8_t *AsyncRenderer::reserve(std::uint32_t bytes) {
    const auto cap = static_cast<std::uint32_t>(ring_.size());
    const std::uint32_t h = head_.load(std::memory_order_relaxed);
    std::uint64_t wait_start = 0;
    bool waited = false;
    for (;;) {
        const std::uint32_t t = tail_.load(std::memory_order_acquire);
        const std::uint32_t to_end = cap - h;
        const std::uint32_t free = t > h ? t - h - 1u : to_end + t - 1u;
        if (bytes <= to_end) {
            if (free >= bytes) {
                pending_ = bytes == to_end ? 0u : h + bytes;
                break;
            }
        } else if (free >= to_end + bytes) {
            const Header wrap{Type::Wrap, to_end};
            std::memcpy(&ring_[h], &wrap, sizeof wrap);
            pending_ = bytes;
            if (waited) stats_.full_wait += now() - wait_start;
            stats_.posted_bytes += bytes;
            return ring_.data();
        }
        if (!waited) {
            waited = true;
            wait_start = now();
        }
        pause();
    }
    if (waited) stats_.full_wait += now() - wait_start;
    stats_.posted_bytes += bytes;
    return &ring_[h];
}

void AsyncRenderer::publish() {
    head_.store(pending_, std::memory_order_release);
    // No fence: a wake missed here is caught by the sleep's timeout.
    // One signal per sleep: exchange so the posts before the worker runs again
    // do not each make a (costly) system call.
    if (sleeping_.load(std::memory_order_relaxed) && sleeping_.exchange(false, std::memory_order_relaxed)) hooks_.wake();
}

void AsyncRenderer::push(Type type, const void *payload, std::uint32_t payload_bytes) {
    const std::uint32_t bytes = round8(sizeof(Header) + payload_bytes);
    std::uint8_t *at = reserve(bytes);
    const Header header{type, bytes};
    std::memcpy(at, &header, sizeof header);
    if (payload_bytes != 0u) std::memcpy(at + sizeof header, payload, payload_bytes);
    publish();
    ++stats_.records;
}

// The worker's register copy follows the game's only when the render state
// changed (state_version; CLUT loads change it too), the CLUT only when its
// hash changed.
void AsyncRenderer::push_state(const GeRegisters &regs) {
    if (state_sent_ && regs.state_version == sent_version_) return;
    if (state_sent_) {
        DeltaHeader d{0u, regs.matrix_dirty, regs.state_version};
        for (const auto word : regs.reg_dirty) d.registers += static_cast<std::uint32_t>(__builtin_popcount(word));
        if (d.registers != 0u || d.matrices != 0u) {
            std::uint32_t floats = 0;
            for_each_dirty_matrix(regs, d.matrices, [&floats](const float *, std::uint32_t n) { floats += n; });
            const std::uint32_t bytes = round8(sizeof(Header) + sizeof d + d.registers * 8u + floats * sizeof(float));
            if (bytes < round8(sizeof(Header) + kStateBytes)) {
                std::uint8_t *at = reserve(bytes);
                const Header header{Type::StateDelta, bytes};
                std::memcpy(at, &header, sizeof header);
                std::uint8_t *p = at + sizeof header;
                std::memcpy(p, &d, sizeof d);
                p += sizeof d;
                for (std::uint32_t w = 0; w < 8u; ++w)
                    for (std::uint32_t bits = regs.reg_dirty[w]; bits != 0u; bits &= bits - 1u) {
                        const std::uint32_t index = w * 32u + static_cast<std::uint32_t>(__builtin_ctz(bits));
                        const std::uint32_t pair[2] = {index, regs.reg[index]};
                        std::memcpy(p, pair, sizeof pair);
                        p += sizeof pair;
                    }
                for_each_dirty_matrix(regs, d.matrices, [&p](const float *m, std::uint32_t n) {
                    std::memcpy(p, m, n * sizeof(float));
                    p += n * sizeof(float);
                });
                publish();
                ++stats_.records;
                ++stats_.delta_states;
                regs.reg_dirty = {};
                regs.matrix_dirty = 0u;
                state_sent_ = true;
                sent_version_ = regs.state_version;
                ++stats_.states;
                if (clut_sent_ && regs.clut_hash == sent_clut_hash_) return;
                ClutPayload c;
                c.clut = regs.clut;
                c.clut_words = regs.clut_words;
                c.pad = 0;
                c.clut_hash = regs.clut_hash;
                push(Type::Clut, &c, sizeof c);
                clut_sent_ = true;
                sent_clut_hash_ = regs.clut_hash;
                ++stats_.cluts;
                return;
            }
        }
    }
    constexpr Header header{Type::State, round8(sizeof(Header) + kStateBytes)};
    auto *record = reserve(header.bytes);
    std::memcpy(record, &header, sizeof header);
    auto *payload = record + sizeof header;
    std::memcpy(payload, &regs, kRegisterBytes);
    std::memcpy(payload + kRegisterBytes, &regs.state_version, sizeof regs.state_version);
    publish();
    ++stats_.records;
    regs.reg_dirty = {};
    regs.matrix_dirty = 0u;
    state_sent_ = true;
    sent_version_ = regs.state_version;
    ++stats_.states;
    if (clut_sent_ && regs.clut_hash == sent_clut_hash_) return;
    ClutPayload c;
    c.clut = regs.clut;
    c.clut_words = regs.clut_words;
    c.pad = 0;
    c.clut_hash = regs.clut_hash;
    push(Type::Clut, &c, sizeof c);
    clut_sent_ = true;
    sent_clut_hash_ = regs.clut_hash;
    ++stats_.cluts;
}

void AsyncRenderer::draw(psprecomp::GuestMemory &memory, const GeRegisters &regs, Prim prim, std::uint32_t count,
                         std::uint32_t vertex_address, std::uint32_t index_address) {
    if (!threaded_) {
        inner_->draw(memory, regs, prim, count, vertex_address, index_address);
        return;
    }
    push_state(regs);
    const DrawPayload d{&memory, static_cast<std::uint32_t>(prim), count, vertex_address, index_address};
    push(Type::Draw, &d, sizeof d);
    ++stats_.draws;
}

void AsyncRenderer::transfer(psprecomp::GuestMemory &memory, const GeRegisters &regs) {
    if (!threaded_) {
        inner_->transfer(memory, regs);
        return;
    }
    push_state(regs);
    const TransferPayload d{&memory};
    push(Type::Transfer, &d, sizeof d);
}

void AsyncRenderer::sync() {
    if (!threaded_) {
        inner_->sync();
        return;
    }
    push(Type::Sync, nullptr, 0);
    if (drain_on_sync_) drain();
}

void AsyncRenderer::drain() {
    if (!threaded_) return;
    if (tail_.load(std::memory_order_acquire) == head_.load(std::memory_order_relaxed)) return;
    ++stats_.drains;
    const std::uint64_t start = now();
    while (tail_.load(std::memory_order_acquire) != head_.load(std::memory_order_relaxed)) pause();
    stats_.drain_wait += now() - start;
}

void AsyncRenderer::post(std::function<void(GeRenderer &)> fn) {
    if (!threaded_) {
        fn(*inner_);
        return;
    }
    const CallPayload c{new std::function<void(GeRenderer &)>(std::move(fn))};
    push(Type::Call, &c, sizeof c);
    ++stats_.calls;
}

} // namespace p3p3ds::ge
