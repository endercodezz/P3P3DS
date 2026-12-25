// ThreadMan primitives through the registered HLE entry points.
// Expected codes: references/pspautotests/tests/threads/{semaphores,events,lwmutex}/*.expected,
// references/uofw/src/kd/usersystemlib/lwmutex.c, references/uofw/src/kd/audio/audio.c.
#include "p3p3ds/hle/hle_modules.hpp"
#include "p3p3ds/kernel_state.hpp"
#include "psprecomp/runtime.hpp"

#include <cstdint>
#include <initializer_list>
#include <iostream>
#include <string>
#include <vector>

using namespace p3p3ds::hle;

namespace {
int failures = 0;
#define CHECK(x) do { if (!(x)) { std::cerr << __LINE__ << ": " << #x << "\n"; ++failures; } } while (0)

constexpr std::uint32_t kStub = 0x08A00000u;   // fake import stub PC
constexpr std::uint32_t kRet = 0x08A00100u;    // caller return address
constexpr std::uint32_t kName = 0x08900000u;
constexpr std::uint32_t kScratch = 0x08900100u;

struct Env {
    psprecomp::Runtime rt;
    p3p3ds::KernelState k;
    std::int32_t a{}, b{}, c{};
    Env() {
        register_all_hle_modules(rt, k);
        k.threads().set_import_stubs({kStub});
        rt.memory().store32(kName, 0x74736574u); // "test"
        rt.memory().store32(kName + 4u, 0u);
        a = k.threads().init_root_thread("A", 0x08804000u, 0x09FFFF00u, 0u);
        rt.cpu().pc = 0x08804000u;
    }
    // One PSP syscall from the current thread, mirroring the generated import
    // wrapper: $ra is taken as the resume PC unless the call switched threads.
    std::uint32_t call(const char *lib, std::uint32_t nid, std::initializer_list<std::uint32_t> args) {
        auto &ctx = rt.cpu();
        std::uint32_t reg = 4u;
        for (auto v : args) ctx.gpr[reg++] = v;
        ctx.gpr[31] = kRet;
        ctx.pc = kStub;
        const auto token = psprecomp::capture_runtime_execution_context();
        rt.invoke_import(lib, nid, ctx);
        if (!rt.stopped() && psprecomp::runtime_execution_context_matches(token) && ctx.pc == kStub) ctx.pc = kRet;
        return ctx.gpr[2];
    }
    std::uint32_t tm(std::uint32_t nid, std::initializer_list<std::uint32_t> args) { return call("ThreadManForUser", nid, args); }
    std::uint32_t kl(std::uint32_t nid, std::initializer_list<std::uint32_t> args) { return call("Kernel_Library", nid, args); }
    std::int32_t spawn(std::int32_t priority) {
        const auto uid = static_cast<std::int32_t>(tm(0x446D8DE6u, {kName, 0x08810000u, static_cast<std::uint32_t>(priority), 0x1000u, 0u, 0u}));
        tm(0xF475845Du, {static_cast<std::uint32_t>(uid), 0u, 0u});
        return uid;
    }
    std::int32_t current() const { return k.threads().current_thread_id(); }
};

std::uint32_t e(std::int32_t code) { return static_cast<std::uint32_t>(code); }
std::int32_t s32(std::uint32_t uid) { return static_cast<std::int32_t>(uid); }

void start_thread_with_null_args() {
    constexpr std::uint32_t entry = 0x08810000u;
    constexpr std::uint32_t stack_size = 0x1000u;
    // threads/threads/start.expected: "With NULL ptr" starts with (0, NULL).
    // An absent argument block must also take up no space on the stack.
    for (const auto size : {8u, stack_size}) {
        Env env;
        const auto uid = env.tm(0x446D8DE6u, {kName, entry, 40u, stack_size, 0u, 0u});
        CHECK(static_cast<std::int32_t>(uid) > 0);
        CHECK(env.tm(0xF475845Du, {uid, 0xFFFFFFFFu, 0u}) == e(SCE_KERNEL_ERROR_ILLEGAL_ADDR));
        CHECK(env.tm(0xF475845Du, {uid, size, 0u}) == 0u);
        CHECK(env.current() == env.a && env.rt.cpu().pc == kRet);
        env.tm(0xCEADEB47u, {1000u});
        CHECK(e(env.current()) == uid && env.rt.cpu().pc == entry);
        CHECK(env.rt.cpu().gpr[4] == 0u && env.rt.cpu().gpr[5] == 0u);
    }
}

// signal.expected "Same + 2": waiting threads count against the maximum.
void semaphore_signal_limits() {
    Env env;
    env.b = env.spawn(40);
    const auto sema = env.tm(0xD6DA4BA1u, {kName, 0u, 0u, 1u, 0u});
    const auto *object = env.k.threads().get_sema(static_cast<std::int32_t>(sema));
    env.tm(0x4E3A1105u, {sema, 1u, 0u}); // A waits, B runs
    CHECK(env.current() == env.b);
    CHECK(env.tm(0x3F53E640u, {sema, 3u}) == e(SCE_KERNEL_ERROR_SEMA_OVERFLOW)); // one too many, even with A released
    CHECK(env.current() == env.b && object->count == 0 && object->waiters.size() == 1u);
    env.tm(0x3F53E640u, {sema, 2u});
    CHECK(env.current() == env.a);
    CHECK(env.rt.cpu().gpr[2] == 0u);
    CHECK(object->count == 1 && object->waiters.empty());

    // Negative signals are legal; large ones must not wrap to a positive count.
    CHECK(env.tm(0x3F53E640u, {sema, 0x80000000u}) == 0u);
    CHECK(env.tm(0x3F53E640u, {sema, 0x80000000u}) == 0u);
    CHECK(env.tm(0x58B1F937u, {sema, 1u}) == e(SCE_KERNEL_ERROR_SEMA_ZERO));
    CHECK(env.tm(0x3F53E640u, {sema, 1u}) == 0u);
    CHECK(object->count < 0);
    CHECK(!env.rt.stopped());
}

void semaphores() {
    Env env;
    CHECK(env.tm(0xD6DA4BA1u, {0u, 0u, 0u, 2u, 0u}) == e(SCE_KERNEL_ERROR_ERROR));          // NULL name
    CHECK(env.tm(0xD6DA4BA1u, {kName, 0x200u, 0u, 2u, 0u}) == e(SCE_KERNEL_ERROR_ILLEGAL_ATTR));
    const auto sema = env.tm(0xD6DA4BA1u, {kName, 0u, 1u, 1u, 0u});
    CHECK(static_cast<std::int32_t>(sema) > 0);
    // signal.expected: +2 over max fails; negative signals are accepted.
    CHECK(env.tm(0x3F53E640u, {sema, 1u}) == e(SCE_KERNEL_ERROR_SEMA_OVERFLOW));
    // wait.expected: count > max or <= 0 is ILLEGAL_COUNT.
    CHECK(env.tm(0x4E3A1105u, {sema, 2u, 0u}) == e(SCE_KERNEL_ERROR_ILLEGAL_COUNT));
    CHECK(env.tm(0x4E3A1105u, {sema, 0u, 0u}) == e(SCE_KERNEL_ERROR_ILLEGAL_COUNT));
    CHECK(env.tm(0x4E3A1105u, {sema, 1u, 0u}) == 0u);
    // poll.expected: the count is checked first, also for an empty semaphore and id 0.
    CHECK(env.tm(0x58B1F937u, {sema, 0u}) == e(SCE_KERNEL_ERROR_ILLEGAL_COUNT));
    CHECK(env.tm(0x58B1F937u, {0u, 0u}) == e(SCE_KERNEL_ERROR_ILLEGAL_COUNT));
    CHECK(env.tm(0x58B1F937u, {0u, 1u}) == e(SCE_KERNEL_ERROR_UNKNOWN_SEMID));
    CHECK(env.tm(0x3F53E640u, {sema, 1u}) == 0u);
    CHECK(env.tm(0x58B1F937u, {sema, 0u}) == e(SCE_KERNEL_ERROR_ILLEGAL_COUNT));
    CHECK(env.tm(0x58B1F937u, {sema, 1u}) == 0u);
    // Zero timeout never blocks.
    env.rt.memory().store32(kScratch, 0u);
    CHECK(env.tm(0x4E3A1105u, {sema, 1u, kScratch}) == e(SCE_KERNEL_ERROR_WAIT_TIMEOUT));
    CHECK(env.k.threads().get_sema(static_cast<std::int32_t>(sema))->waiters.empty());
    CHECK(env.tm(0x4E3A1105u, {0x7FFFu, 1u, 0u}) == e(SCE_KERNEL_ERROR_UNKNOWN_SEMID));

    // Blocking: A (prio 32) waits, B (prio 40) runs and signals, A (higher
    // priority) preempts B immediately and returns 0.
    env.b = env.spawn(40);
    CHECK(env.current() == env.a);
    env.tm(0x4E3A1105u, {sema, 1u, 0u});
    CHECK(env.current() == env.b);
    CHECK(env.k.threads().get_thread(env.a)->status == InternalThreadState::Waiting);
    env.tm(0x3F53E640u, {sema, 1u});
    CHECK(env.current() == env.a);
    CHECK(env.rt.cpu().gpr[2] == 0u && env.rt.cpu().pc == kRet);
    CHECK(env.k.threads().get_sema(static_cast<std::int32_t>(sema))->count == 0);

    // Timeout: A waits 5000us; B then delays 10000us; A wakes first with TIMEOUT.
    env.rt.memory().store32(kScratch, 5000u);
    const auto start = env.k.threads().now();
    env.tm(0x4E3A1105u, {sema, 1u, kScratch});
    CHECK(env.current() == env.b);
    env.tm(0xCEADEB47u, {10000u});
    CHECK(env.current() == env.a);
    CHECK(env.rt.cpu().gpr[2] == e(SCE_KERNEL_ERROR_WAIT_TIMEOUT));
    CHECK(env.rt.memory().load32(kScratch) == 0u);
    CHECK(env.k.threads().now() >= start + 5000u && env.k.threads().now() < start + 10000u);

    // Delete wakes waiters with WAIT_DELETE.
    env.tm(0x4E3A1105u, {sema, 1u, 0u}); // A waits, B still delayed -> idle until B wakes
    CHECK(env.current() == env.b);
    env.tm(0x28B6489Cu, {sema});
    CHECK(env.current() == env.a);
    CHECK(env.rt.cpu().gpr[2] == e(SCE_KERNEL_ERROR_WAIT_DELETE));
    CHECK(env.tm(0x3F53E640u, {sema, 1u}) == e(SCE_KERNEL_ERROR_UNKNOWN_SEMID));
    CHECK(!env.rt.stopped());
}

void event_flags() {
    Env env;
    const auto flag = env.tm(0x55C20A00u, {kName, 0u, 0xFFFFFFFFu, 0u});
    CHECK(static_cast<std::int32_t>(flag) > 0);
    const std::uint32_t out = kScratch;
    // wait.expected: pattern 0 -> EVF_ILPAT, bad mode -> ILLEGAL_MODE.
    CHECK(env.tm(0x402FCF22u, {flag, 0u, 0u, out, 0u}) == e(SCE_KERNEL_ERROR_EVF_ILPAT));
    CHECK(env.tm(0x402FCF22u, {flag, 1u, 0x04u, out, 0u}) == e(SCE_KERNEL_ERROR_ILLEGAL_MODE));
    CHECK(env.tm(0x402FCF22u, {flag, 1u, 0x30u, out, 0u}) == e(SCE_KERNEL_ERROR_ILLEGAL_MODE));
    // "Clear 0x00000001: OK (bits=FFFFFFFF) ... cur=FFFFFFFE"
    CHECK(env.tm(0x402FCF22u, {flag, 1u, 0x20u, out, 0u}) == 0u);
    CHECK(env.rt.memory().load32(out) == 0xFFFFFFFFu);
    CHECK(env.k.threads().get_event_flag(static_cast<std::int32_t>(flag))->bits == 0xFFFFFFFEu);
    // ClearEventFlag keeps the given bits.
    CHECK(env.tm(0x812346E4u, {flag, 0x0000FFFFu}) == 0u);
    CHECK(env.k.threads().get_event_flag(static_cast<std::int32_t>(flag))->bits == 0x0000FFFEu);
    // Poll that does not match: EVF_COND and current bits reported.
    CHECK(env.tm(0x30FD7D3Au, {flag, 0xFFFFFFFFu, 0u, out}) == e(SCE_KERNEL_ERROR_EVF_COND));
    CHECK(env.rt.memory().load32(out) == 0x0000FFFEu);
    CHECK(env.tm(0x30FD7D3Au, {flag, 0x10000u, 1u, out}) == e(SCE_KERNEL_ERROR_EVF_COND));

    // A waits for bit 16 (OR|CLEAR); B sets it and A preempts.
    env.b = env.spawn(40);
    env.tm(0x402FCF22u, {flag, 0x10000u, 0x21u, out, 0u});
    CHECK(env.current() == env.b);
    // A second waiter without WAITMULTIPLE fails with EVF_MULTI.
    CHECK(env.tm(0x402FCF22u, {flag, 0x20000u, 0x01u, out, 0u}) == e(SCE_KERNEL_ERROR_EVF_MULTI));
    env.tm(0x1FB15A32u, {flag, 0x10000u});
    CHECK(env.current() == env.a);
    CHECK(env.rt.cpu().gpr[2] == 0u);
    CHECK(env.rt.memory().load32(out) == 0x0001FFFEu);
    CHECK(env.k.threads().get_event_flag(static_cast<std::int32_t>(flag))->bits == 0x0000FFFEu);
    CHECK(env.tm(0xEF9E4C70u, {flag}) == 0u);
    CHECK(env.tm(0x1FB15A32u, {flag, 1u}) == e(SCE_KERNEL_ERROR_UNKNOWN_EVFID));
}

// semaphores/shared.h SETUP_SCHED_TEST: a thread that keeps waiting with a 1 us timeout
// leaves time for a lower-priority thread (signal.expected "Other + 1": C2E1).
void short_timeouts() {
    Env env;
    auto &m = env.rt.memory();
    env.b = env.spawn(40);
    const auto sema = env.tm(0xD6DA4BA1u, {kName, 0u, 0u, 1u, 0u});
    const auto flag = env.tm(0x55C20A00u, {kName, 0u, 0u, 0u});
    // Virtual time of one expired wait, with B making syscalls meanwhile.
    auto wait = [&](bool event_flag, std::uint32_t timeout) {
        m.store32(kScratch, timeout);
        const auto start = env.k.threads().now();
        if (event_flag) env.tm(0x402FCF22u, {flag, 1u, 0u, 0u, kScratch});
        else env.tm(0x4E3A1105u, {sema, 1u, kScratch});
        int calls = 0;
        while (env.current() == env.b && calls < 2000) { env.tm(0x293B45B8u, {}); ++calls; } // sceKernelGetThreadId
        CHECK(calls >= 10);
        CHECK(env.current() == env.a && env.rt.cpu().gpr[2] == e(SCE_KERNEL_ERROR_WAIT_TIMEOUT));
        CHECK(m.load32(kScratch) == 0u);
        return env.k.threads().now() - start;
    };
    for (const bool event_flag : {false, true}) {
        for (int i = 0; i < 3; ++i) CHECK(wait(event_flag, 1u) >= 25u);
        CHECK(wait(event_flag, 3u) < 100u);
        CHECK(wait(event_flag, 4u) >= 250u);
        CHECK(wait(event_flag, 249u) >= 250u);
        const auto longer = wait(event_flag, 1000u); // not changed
        CHECK(longer >= 1000u && longer < 1010u);
    }
    CHECK(!env.rt.stopped());
}

// events/wait.expected "After delete": the waiter gets WAIT_DELETE and the flag's bits.
void event_flag_delete() {
    for (const std::uint32_t bits : {0u, 0x0Fu}) {
        Env env;
        auto &m = env.rt.memory();
        env.b = env.spawn(40);
        const auto flag = env.tm(0x55C20A00u, {kName, 0u, bits, 0u});
        m.store32(kScratch, 0xDEADBEEFu);
        env.tm(0x402FCF22u, {flag, 0xFFFFFFFFu, 0u, kScratch, 0u}); // A waits, B runs
        CHECK(env.current() == env.b && m.load32(kScratch) == 0xDEADBEEFu);
        env.tm(0xEF9E4C70u, {flag});
        CHECK(env.current() == env.a && env.rt.cpu().gpr[2] == e(SCE_KERNEL_ERROR_WAIT_DELETE));
        CHECK(m.load32(kScratch) == bits);
        CHECK(env.k.threads().get_event_flag(static_cast<std::int32_t>(flag)) == nullptr);
    }
}

void event_flag_timeouts() {
    Env env;
    auto &m = env.rt.memory();
    const auto flag = env.tm(0x55C20A00u, {kName, 0u, 0x0000FFFFu, 0u});
    const auto timeout = kScratch + 4u;
    m.store32(kScratch, 0xDEADBEEFu);
    m.store32(timeout, 0u);
    CHECK(env.tm(0x402FCF22u, {flag, 0xFFFFFFFFu, 0u, kScratch, timeout}) == e(SCE_KERNEL_ERROR_WAIT_TIMEOUT));
    CHECK(m.load32(kScratch) == 0xDEADBEEFu);

    // wait.expected: a timed-out AND|CLEAR reports the current bits without consuming them.
    m.store32(timeout, 500u);
    CHECK(env.tm(0x402FCF22u, {flag, 0xFFFFFFFFu, 0x20u, kScratch, timeout}) == e(SCE_KERNEL_ERROR_WAIT_TIMEOUT));
    CHECK(m.load32(timeout) == 0u);
    CHECK(m.load32(kScratch) == 0x0000FFFFu);
    CHECK(env.k.threads().get_event_flag(static_cast<std::int32_t>(flag))->bits == 0x0000FFFFu);
}

void lw_mutexes() {
    Env env;
    const std::uint32_t wa = 0x08900200u;
    // create.expected: attr > 0x3FF, negative count and count 2 non-recursive fail.
    CHECK(env.tm(0x19CFF145u, {wa, kName, 0x400u, 0u, 0u}) == e(SCE_KERNEL_ERROR_ILLEGAL_ATTR));
    CHECK(env.tm(0x19CFF145u, {wa, kName, 0u, 2u, 0u}) == e(SCE_KERNEL_ERROR_ILLEGAL_COUNT));
    CHECK(env.tm(0x19CFF145u, {wa, kName, 0u, 0xFFFFFFFFu, 0u}) == e(SCE_KERNEL_ERROR_ILLEGAL_COUNT));
    CHECK(env.tm(0x19CFF145u, {wa, 0u, 0u, 0u, 0u}) == e(SCE_KERNEL_ERROR_ERROR));
    CHECK(env.tm(0x19CFF145u, {wa, kName, 0u, 0u, 0u}) == 0u);
    CHECK(static_cast<std::int32_t>(env.rt.memory().load32(wa + 16u)) > 0);
    // lock.expected: count 0/2/-1 -> ILLEGAL_COUNT; relock -> 0x800201CF.
    CHECK(env.kl(0xBEA46419u, {wa, 0u, 0u}) == e(SCE_KERNEL_ERROR_ILLEGAL_COUNT));
    CHECK(env.kl(0xBEA46419u, {wa, 2u, 0u}) == e(SCE_KERNEL_ERROR_ILLEGAL_COUNT));
    CHECK(env.kl(0xBEA46419u, {wa, 1u, 0u}) == 0u);
    CHECK(env.rt.memory().load32(wa + 0u) == 1u && env.rt.memory().load32(wa + 4u) == static_cast<std::uint32_t>(env.a));
    CHECK(env.kl(0xBEA46419u, {wa, 1u, 0u}) == e(SCE_KERNEL_ERROR_LWMUTEX_RECURSIVE));
    // Interrupts suspended: blocking lock refuses (uOFW lwmutex.c).
    const auto state = env.kl(0x092968F4u, {});
    CHECK(env.kl(0xBEA46419u, {wa, 1u, 0u}) == e(SCE_KERNEL_ERROR_CAN_NOT_WAIT));
    env.kl(0x5F10D406u, {state});

    // Contention: B (prio 20, higher) blocks on the lock A holds.
    env.b = env.spawn(20);
    CHECK(env.current() == env.b); // preempted A at start
    env.kl(0xBEA46419u, {wa, 1u, 0u});
    CHECK(env.current() == env.a);
    CHECK(env.rt.memory().load32(wa + 12u) == 1u); // numWaitThreads
    CHECK(env.kl(0x15B6446Bu, {wa, 2u}) == e(SCE_KERNEL_ERROR_ILLEGAL_COUNT));
    env.kl(0x15B6446Bu, {wa, 1u});
    CHECK(env.current() == env.b);                  // ownership handed over, B preempts
    CHECK(env.rt.cpu().gpr[2] == 0u);
    CHECK(env.rt.memory().load32(wa + 4u) == static_cast<std::uint32_t>(env.b));
    CHECK(env.rt.memory().load32(wa + 12u) == 0u);
    CHECK(env.kl(0x15B6446Bu, {wa, 1u}) == 0u);
    CHECK(env.kl(0x15B6446Bu, {wa, 1u}) == e(SCE_KERNEL_ERROR_LWMUTEX_UNLOCKED));

    // Recursive overflow (lock.expected "Lock 1 => INT_MAX (recursive)").
    const std::uint32_t wr = 0x08900300u;
    CHECK(env.tm(0x19CFF145u, {wr, kName, 0x200u, 1u, 0u}) == 0u);
    CHECK(env.kl(0xBEA46419u, {wr, 0x7FFFFFFFu, 0u}) == e(SCE_KERNEL_ERROR_LWMUTEX_LOCK_OVERFLOW));
    CHECK(env.kl(0xBEA46419u, {wr, 2u, 0u}) == 0u);
    CHECK(env.rt.memory().load32(wr) == 3u);
    CHECK(env.tm(0x60107536u, {wr}) == 0u);
    CHECK(env.kl(0x15B6446Bu, {wr, 1u}) == e(SCE_KERNEL_ERROR_LWMUTEX_NOT_FOUND));
}

void mutexes() {
    Env env;
    const auto m = env.tm(0xB7D098C6u, {kName, 0u, 0u, 0u});
    CHECK(static_cast<std::int32_t>(m) > 0);
    CHECK(env.tm(0xB011B11Fu, {m, 1u, 0u}) == 0u);
    CHECK(env.tm(0xB011B11Fu, {m, 1u, 0u}) == e(SCE_KERNEL_ERROR_MUTEX_RECURSIVE));
    env.b = env.spawn(40);
    env.tm(0xCEADEB47u, {100u});                   // A sleeps, B runs
    CHECK(env.current() == env.b);
    CHECK(env.tm(0x6B30100Fu, {m, 1u}) == e(SCE_KERNEL_ERROR_MUTEX_UNLOCKED));
    env.tm(0xB011B11Fu, {m, 1u, 0u});              // B blocks; idle until A's delay ends
    CHECK(env.current() == env.a);
    env.tm(0x6B30100Fu, {m, 1u});                  // hand over to B (lower priority: no preempt)
    CHECK(env.current() == env.a);
    CHECK(env.k.threads().get_mutex(static_cast<std::int32_t>(m))->owner == env.b);
}

// references/pspautotests/tests/threads/mutex/lock.expected: "Woke up after
// other thread exited."
void mutex_released_when_owner_exits() {
    Env env;
    const auto m = env.tm(0xB7D098C6u, {kName, 0u, 0u, 0u});
    env.b = env.spawn(20);                         // higher priority: B runs at once
    CHECK(env.current() == env.b);
    CHECK(env.tm(0xB011B11Fu, {m, 1u, 0u}) == 0u);
    env.tm(0xCEADEB47u, {100u});                   // B delays -> A
    CHECK(env.current() == env.a);
    env.tm(0xB011B11Fu, {m, 1u, 0u});              // A blocks; B runs when its delay ends
    CHECK(env.current() == env.b);
    env.tm(0xAA73C935u, {0u});                     // B exits holding the mutex
    CHECK(!env.rt.stopped());
    CHECK(env.current() == env.a);
    CHECK(env.rt.cpu().gpr[2] == 0u);
    const auto *mutex = env.k.threads().get_mutex(static_cast<std::int32_t>(m));
    CHECK(mutex->owner == env.a);
    CHECK(mutex->count == 1);
    CHECK(env.tm(0x6B30100Fu, {m, 1u}) == 0u);
}

void mutex_free_after_owner_exit_without_waiters() {
    Env env;
    const auto m = env.tm(0xB7D098C6u, {kName, 0x200u, 0u, 0u}); // recursive
    env.b = env.spawn(20);
    CHECK(env.tm(0xB011B11Fu, {m, 3u, 0u}) == 0u);
    env.tm(0xAA73C935u, {0u});
    CHECK(env.current() == env.a);
    const auto *mutex = env.k.threads().get_mutex(static_cast<std::int32_t>(m));
    CHECK(mutex->owner == 0);
    CHECK(mutex->count == 0);
    CHECK(env.tm(0xB011B11Fu, {m, 1u, 0u}) == 0u);
}

// references/pspautotests/tests/threads/lwmutex/lock.expected: "Did not wake on
// thread exit: OK". The lock lives in the guest's workarea, not in the kernel.
void lw_mutex_stays_locked_when_owner_exits() {
    Env env;
    const std::uint32_t wa = 0x08900200u;
    CHECK(env.tm(0x19CFF145u, {wa, kName, 0u, 0u, 0u}) == 0u);
    env.b = env.spawn(20);
    CHECK(env.kl(0xBEA46419u, {wa, 1u, 0u}) == 0u);
    env.tm(0xAA73C935u, {0u});
    CHECK(env.current() == env.a);
    CHECK(env.rt.memory().load32(wa + 0u) == 1u);
    CHECK(env.rt.memory().load32(wa + 4u) == static_cast<std::uint32_t>(env.b));
}

void delays_sleep_and_thread_end() {
    Env env;
    env.b = env.spawn(40);
    const auto t0 = env.k.threads().now();
    env.tm(0xCEADEB47u, {3000u});                  // A delays -> B
    CHECK(env.current() == env.b);
    // Wakeup before sleep is counted.
    CHECK(env.tm(0xD59EAD2Fu, {static_cast<std::uint32_t>(env.b)}) == 0u);
    CHECK(env.tm(0x9ACE131Eu, {}) == 0u && env.current() == env.b);
    const auto t_low = env.tm(0x369ED59Du, {});
    CHECK(t_low + ThreadManager::kSyscallCostUs == static_cast<std::uint32_t>(env.k.threads().now()));
    env.tm(0x9ACE131Eu, {});                        // B sleeps; A's delay expires
    CHECK(env.current() == env.a);
    CHECK(env.k.threads().now() >= t0 + 3000u);
    CHECK(env.k.threads().idle_advances() >= 1u);
    // WaitThreadEnd returns the exit status once B exits.
    env.tm(0x278C0DF5u, {static_cast<std::uint32_t>(env.b), 0u}); // A waits for B
    CHECK(env.current() == env.a || env.current() == env.b);
    CHECK(env.rt.stopped()); // B sleeps forever and A waits: deadlock is reported
    CHECK(env.rt.stop_reason().find("Deadlock") != std::string::npos);
}

void thread_end_status() {
    Env env;
    env.b = env.spawn(40);
    env.tm(0x278C0DF5u, {static_cast<std::uint32_t>(env.b), 0u});
    CHECK(env.current() == env.b);
    env.tm(0xAA73C935u, {0x1234u});                 // B exits
    CHECK(env.current() == env.a);
    CHECK(env.rt.cpu().gpr[2] == 0x1234u);
    CHECK(env.tm(0x278C0DF5u, {static_cast<std::uint32_t>(env.b), 0u}) == 0x1234u);
    CHECK(env.tm(0x9FA03CD3u, {static_cast<std::uint32_t>(env.b)}) == 0u);
}

void callbacks() {
    Env env;
    const auto cb = env.tm(0xE81CAF8Fu, {kName, 0x08820000u, 0x1234u});
    CHECK(env.tm(0x349D6D6Cu, {}) == 0u);           // nothing pending
    CHECK(env.tm(0xC11BA8C4u, {cb, 0x32u}) == 0u);
    env.tm(0x349D6D6Cu, {});                        // runs the callback frame
    auto &ctx = env.rt.cpu();
    CHECK(ctx.pc == 0x08820000u && ctx.gpr[4] == 1u && ctx.gpr[5] == 0x32u && ctx.gpr[6] == 0x1234u);
    CHECK(ctx.gpr[31] == ThreadManager::kCallbackReturnSentinel);
    ctx.gpr[2] = 0u;                                // callback returns 0: keep it
    env.k.threads().callback_returned(env.rt, ctx);
    CHECK(ctx.pc == kRet && ctx.gpr[2] == 1u);      // sceKernelCheckCallback -> 1
    CHECK(env.k.threads().get_callback(static_cast<std::int32_t>(cb)) != nullptr);

    // A CB delay with a notification arriving while waiting runs the callback,
    // then keeps waiting; returning non-zero deletes the callback.
    env.b = env.spawn(40);
    env.tm(0x68DA9E36u, {5000u});                   // A: DelayThreadCB
    CHECK(env.current() == env.b);
    env.tm(0xC11BA8C4u, {cb, 7u});                  // B notifies A's callback -> A preempts
    CHECK(env.current() == env.a && ctx.pc == 0x08820000u && ctx.gpr[5] == 7u);
    ctx.gpr[2] = 1u;
    env.k.threads().callback_returned(env.rt, ctx);
    CHECK(env.k.threads().get_callback(static_cast<std::int32_t>(cb)) == nullptr);
    CHECK(env.current() == env.b);                  // A back in its delay
    env.tm(0xCEADEB47u, {10000u});
    CHECK(env.current() == env.a && ctx.pc == kRet && ctx.gpr[2] == 0u);
}

void audio_blocking() {
    Env env;
    auto ch = env.call("sceAudio", 0x5EC81C55u, {0xFFFFFFFFu, 1024u, 0u});
    CHECK(ch == 7u);
    const auto t0 = env.k.threads().now();
    CHECK(env.call("sceAudio", 0x136CAF51u, {ch, 0x8000u, kScratch}) == 1024u); // plays now
    CHECK(env.call("sceAudio", 0x136CAF51u, {ch, 0x8000u, kScratch}) == 1024u); // queued
    CHECK(env.call("sceAudio", 0x136CAF51u, {ch, 0x10000u, kScratch}) == 0x8026000Bu); // volume
    // Third buffer: slot busy until the second starts -> the only thread idles,
    // then resumes at the stub to retry (uOFW loop).
    env.call("sceAudio", 0x136CAF51u, {ch, 0x8000u, kScratch});
    CHECK(env.rt.cpu().pc == kStub);
    CHECK(env.k.threads().now() >= t0 + 1024u * 1000000u / 44100u);
    CHECK(env.call("sceAudio", 0x136CAF51u, {ch, 0x8000u, kScratch}) == 1024u); // retry succeeds
    CHECK(env.k.audio().channel_state(ch).buffers == 3u);
}

// A thread woken from a retry wait and preempted in the same post-import hook
// (its wake and a higher-priority thread's deadline 1 us apart) must still
// resume at the stub and retry, not at $ra with a stale $v0.
void retry_survives_preemption() {
    int preempted_after_wake = 0;
    for (std::int64_t offset = -4; offset <= 4; ++offset) {
        Env env;
        env.b = env.spawn(40);
        const auto ch = env.call("sceAudio", 0x5EC81C55u, {0xFFFFFFFFu, 1024u, 0u});
        env.call("sceAudio", 0x136CAF51u, {ch, 0x8000u, kScratch}); // A: plays now
        env.call("sceAudio", 0x136CAF51u, {ch, 0x8000u, kScratch}); // A: queued
        // A (prio 32) delays until about when the slot frees; B (prio 40) runs.
        const auto free_at = static_cast<std::int64_t>(env.k.audio().channel_state(ch).slot_free_at);
        const auto now = static_cast<std::int64_t>(env.k.threads().now());
        const auto delay = free_at + static_cast<std::int64_t>(ThreadManager::kSyscallCostUs) + offset - now;
        if (delay <= 0) continue;
        env.tm(0xCEADEB47u, {static_cast<std::uint32_t>(delay)});
        CHECK(env.current() == env.b);
        env.call("sceAudio", 0x136CAF51u, {ch, 0x8000u, kScratch}); // B: slot busy -> retry wait
        CHECK(env.k.audio().channel_state(ch).buffers == 2u);
        if (env.current() == env.a && env.k.threads().get_thread(env.b)->status == InternalThreadState::Ready)
            ++preempted_after_wake;
        if (env.current() == env.a) env.tm(0x9ACE131Eu, {}); // A sleeps -> B continues
        CHECK(env.current() == env.b);
        CHECK(env.rt.cpu().pc == kStub);                     // retry, not $ra
        env.call("sceAudio", 0x136CAF51u, {ch, 0x8000u, kScratch}); // retry succeeds
        // A's delay may expire right after it and preempt B: read B's own result.
        const auto &b_ctx = env.current() == env.b ? env.rt.cpu() : env.k.threads().get_thread(env.b)->context;
        CHECK(b_ctx.gpr[2] == 1024u && b_ctx.pc == kRet);
        CHECK(env.k.audio().channel_state(ch).buffers == 3u);
    }
    CHECK(preempted_after_wake > 0); // the scenario was really exercised
}

// New threads start with identity VFPU source/target prefixes (0xE4).
void new_thread_vfpu_prefixes() {
    Env env;
    env.b = env.spawn(40);
    const auto *t = env.k.threads().get_thread(env.b);
    CHECK(t->context.vfpu_ctrl[0] == 0xE4u && t->context.vfpu_ctrl[1] == 0xE4u && t->context.vfpu_ctrl[2] == 0u);
    CHECK(env.rt.cpu().vfpu_ctrl[0] == 0xE4u && env.rt.cpu().vfpu_ctrl[1] == 0xE4u);
}

void fast_leaf_stubs_and_preempt_flag() {
    constexpr std::uint32_t kStubSuspend = 0x08A00200u;
    constexpr std::uint32_t kStubResume = 0x08A00204u;
    constexpr std::uint32_t kStubTimeLow = 0x08A00208u;
    constexpr std::uint32_t kStubTimeWide = 0x08A0020Cu;
    constexpr std::uint32_t kStubThreadId = 0x08A00210u;
    constexpr std::uint32_t kStubDcache = 0x08A00214u;
    constexpr std::uint32_t kStubVcount = 0x08A00218u;
    psprecomp::Runtime rt;
    p3p3ds::KernelState k;
    k.modules().set_host_imports({
        {"Kernel_Library", 0x092968F4u, kStubSuspend},
        {"Kernel_Library", 0x5F10D406u, kStubResume},
        {"ThreadManForUser", 0x369ED59Du, kStubTimeLow},
        {"ThreadManForUser", 0x82BC5777u, kStubTimeWide},
        {"Kernel_Library", 0x293B45B8u, kStubThreadId},
        {"UtilsForUser", 0x79D1C3FAu, kStubDcache},
        {"sceDisplay", 0x9C6EAAD7u, kStubVcount},
    });
    register_all_hle_modules(rt, k);
    k.threads().set_import_stubs({kStub, kStubSuspend, kStubResume, kStubTimeLow, kStubTimeWide, kStubThreadId, kStubDcache, kStubVcount});
    rt.memory().store32(kName, 0x74736574u);
    rt.memory().store32(kName + 4u, 0u);
    const auto a = k.threads().init_root_thread("A", 0x08804000u, 0x09FFFF00u, 0u);
    const auto b = k.threads().create_thread("B", 0x08810000u, 20, 0x1000u, 0u, 0u, rt.memory());
    const auto c = k.threads().create_thread("C", 0x08812000u, 40, 0x1000u, 0u, 0u, rt.memory());

    auto run_stub = [&](std::uint32_t stub, std::uint32_t a0 = 0u) {
        auto &ctx = rt.cpu();
        ctx.gpr[4] = a0;
        ctx.gpr[31] = kRet;
        ctx.pc = stub;
        rt.run(stub, 1u);
        return ctx.gpr[2];
    };

    // Start low-priority C ready so ready_queue_ is non-empty, then exercise fast leaf stubs on A.
    CHECK(k.threads().start_thread(c, 0u, 0u, rt.memory(), rt.cpu(), false) == 0);
    const auto t0 = k.threads().now();
    CHECK(run_stub(kStubSuspend) == 1u);
    CHECK(!k.interrupts_enabled());
    CHECK(rt.cpu().pc == kRet);
    CHECK(run_stub(kStubResume, 1u) == 0u);
    CHECK(k.interrupts_enabled());
    CHECK(run_stub(kStubThreadId) == static_cast<std::uint32_t>(a));
    CHECK(run_stub(kStubDcache) == 0u);
    CHECK(run_stub(kStubVcount) == static_cast<std::uint32_t>(k.threads().vblank_count()));
    const auto t_low = run_stub(kStubTimeLow);
    CHECK(t_low + ThreadManager::kSyscallCostUs == static_cast<std::uint32_t>(k.threads().now()));
    CHECK(run_stub(kStubTimeWide) == static_cast<std::uint32_t>(t_low + ThreadManager::kSyscallCostUs));
    CHECK(k.threads().now() == t0 + 7u * ThreadManager::kSyscallCostUs);
    CHECK(k.threads().current_thread_id() == a);

    // Priority raise + deadline expiration during a fast leaf syscall must still preempt immediately.
    CHECK(k.threads().start_thread(b, 0u, 0u, rt.memory(), rt.cpu(), false) == 0);
    k.threads().suspend_thread(b);
    rt.cpu().pc = kRet;
    k.threads().resume_thread(rt, rt.cpu(), b); // higher prio B -> preempt_check_needed_ triggers switch
    CHECK(k.threads().current_thread_id() == b);
    CHECK(k.threads().delay_current(rt, rt.cpu(), ThreadManager::kSyscallCostUs, false) == std::nullopt);
    CHECK(k.threads().current_thread_id() == a);
    run_stub(kStubTimeLow); // advances 1 us -> B's delay expires inside fast stub and preempts A!
    CHECK(k.threads().current_thread_id() == b);
}

// pspautotests threads/create.expected: 0xffffffff and 0xffff0000 bytes fail
// with NO_MEMORY; rounding such a size up must not wrap to an empty stack.
void huge_stack_sizes() {
    Env env;
    constexpr std::uint32_t kTop = 0x09FF0000u;
    for (std::uint32_t a = kTop - 256u; a < kTop; a += 4u) env.rt.memory().store32(a, 0x5A5A5A5Au);
    const auto threads = env.k.threads().thread_count();
    for (const auto size : {0xFFFFFFFFu, 0xFFFFFF01u, 0xFFFFFF00u, 0xFFFF0000u, 0x80000000u})
        CHECK(env.tm(0x446D8DE6u, {kName, 0x08810000u, 40u, size, 0u, 0u}) == e(SCE_KERNEL_ERROR_NO_MEMORY));
    CHECK(env.k.threads().thread_count() == threads);
    bool untouched = true;
    for (std::uint32_t a = kTop - 256u; a < kTop; a += 4u) untouched &= env.rt.memory().load32(a) == 0x5A5A5A5Au;
    CHECK(untouched);
}

// A count above 1 on a held non-recursive lwmutex must not enter the wait
// queue: the unlock would hand the mutex over with that count, and the new
// owner could never unlock it (count 1 leaves it locked, count 2 is illegal).
void lw_mutex_rejects_bad_count_when_contended() {
    Env env;
    auto &m = env.rt.memory();
    const std::uint32_t wa = kScratch + 0x40u;
    CHECK(env.tm(0x19CFF145u, {wa, kName, 0u, 1u, 0u}) == 0u); // A holds it
    env.b = env.spawn(40);
    env.tm(0xCEADEB47u, {1000000u});                            // A delays -> B
    CHECK(env.current() == env.b);
    for (const auto nid : {0xBEA46419u, 0x1FC64E09u}) {         // Lock, LockCB
        CHECK(env.kl(nid, {wa, 2u, 0u}) == e(SCE_KERNEL_ERROR_ILLEGAL_COUNT));
        CHECK(env.current() == env.b && m.load32(wa + 12u) == 0u);
    }
    CHECK(env.k.threads().try_lock_lw_mutex(m, wa, 2) == SCE_KERNEL_ERROR_LWMUTEX_LOCKED); // uOFW TryLockLwMutex_600
    env.kl(0xBEA46419u, {wa, 1u, 0u});                          // a valid request still waits
    CHECK(env.current() == env.a && m.load32(wa + 12u) == 1u);
    CHECK(env.kl(0x15B6446Bu, {wa, 1u}) == 0u);
    CHECK(m.load32(wa) == 1u && m.load32(wa + 4u) == static_cast<std::uint32_t>(env.b));

    // A recursive lwmutex takes the count over to the waiter.
    const std::uint32_t rec = kScratch + 0x80u;
    CHECK(env.tm(0x19CFF145u, {rec, kName, 0x200u, 1u, 0u}) == 0u);
    env.c = env.spawn(36);
    env.tm(0xCEADEB47u, {1000000u});                            // A delays -> C
    CHECK(env.current() == env.c);
    env.kl(0xBEA46419u, {rec, 3u, 0u});
    CHECK(env.k.threads().get_thread(env.c)->status == InternalThreadState::Waiting);
    env.tm(0xCEADEB47u, {2000000u});                            // B delays -> A
    CHECK(env.current() == env.a);
    CHECK(env.kl(0x15B6446Bu, {rec, 1u}) == 0u);
    CHECK(m.load32(rec) == 3u && m.load32(rec + 4u) == static_cast<std::uint32_t>(env.c));
}

// events/create/create.expected: THPRI (0x100) is illegal, WAITMULTIPLE is not.
void event_flag_attributes() {
    Env env;
    for (const auto attr : {0x100u, 0x122u, 0x300u, 0x900u, 0x1200u})
        CHECK(env.tm(0x55C20A00u, {kName, attr, 0u, 0u}) == e(SCE_KERNEL_ERROR_ILLEGAL_ATTR));
    for (const auto attr : {0u, 0x10u, 0x200u, 0x222u})
        CHECK(static_cast<std::int32_t>(env.tm(0x55C20A00u, {kName, attr, 0u, 0u})) > 0);
}

// callbacks/delete.expected "Associated with a deleted thread": the callbacks
// of a deleted thread are gone.
void callbacks_deleted_with_their_thread() {
    Env env;
    env.b = env.spawn(40);
    env.tm(0xCEADEB47u, {1000u});                    // A delays -> B
    CHECK(env.current() == env.b);
    const auto cb = env.tm(0xE81CAF8Fu, {kName, 0x08820000u, 0u});
    env.tm(0xAA73C935u, {0u});                       // B exits
    CHECK(env.current() == env.a);
    CHECK(env.k.threads().get_callback(static_cast<std::int32_t>(cb)) != nullptr);
    CHECK(env.tm(0x9FA03CD3u, {static_cast<std::uint32_t>(env.b)}) == 0u);
    CHECK(env.tm(0xEDBA5844u, {cb}) == e(SCE_KERNEL_ERROR_UNKNOWN_CBID));
    CHECK(env.tm(0xC11BA8C4u, {cb, 0u}) == e(SCE_KERNEL_ERROR_UNKNOWN_CBID));
}

// Puts A in the CB wait `lib::nid(args)` and lets B notify A's callback.
// Returns with A inside the callback.
void enter_callback_during_wait(Env &env, const char *lib, std::uint32_t nid, std::initializer_list<std::uint32_t> args) {
    const auto cb = env.tm(0xE81CAF8Fu, {kName, 0x08820000u, 0u});
    env.call(lib, nid, args);
    CHECK(env.current() == env.b);
    env.tm(0xC11BA8C4u, {cb, 7u});
    CHECK(env.current() == env.a && env.rt.cpu().pc == 0x08820000u);
}

void return_from_callback(Env &env) {
    env.rt.cpu().gpr[2] = 0u;
    env.k.threads().callback_returned(env.rt, env.rt.cpu());
}

// The awaited thread ends while the waiter runs a callback: the wait is over
// when the callback returns.
// #279: the callback that made a CB waiter ready is deleted before the waiter runs. The wait goes
// on: it must not return early, nor stay queued on its object after it returned.
void callback_deleted_before_its_thread_runs() {
    constexpr std::uint32_t handler = 0x08820000u;
    for (const bool event_flag : {false, true}) {
        Env env;
        auto &tm = env.k.threads();
        const auto object = event_flag ? env.tm(0x55C20A00u, {kName, 0u, 0u, 0u}) : env.tm(0xD6DA4BA1u, {kName, 0u, 0u, 1u, 0u});
        env.b = env.spawn(40);
        const auto cb = env.tm(0xE81CAF8Fu, {kName, handler, 0u});
        if (event_flag) env.tm(0x328C546Au, {object, 1u, 0u, 0u, 0u}); // WaitEventFlagCB
        else env.tm(0x6D212BACu, {object, 1u, 0u});                    // WaitSemaCB
        CHECK(env.current() == env.b);
        env.tm(0x71BC9871u, {e(env.b), 20u}); // B above A, so that A only becomes ready
        env.tm(0xC11BA8C4u, {cb, 7u});
        CHECK(tm.get_thread(env.a)->status == InternalThreadState::Ready);
        CHECK(env.tm(0xEDBA5844u, {cb}) == 0u);
        CHECK(tm.get_thread(env.a)->status == InternalThreadState::Waiting);
        CHECK(env.tm(0xEDBA5844u, {cb}) == e(SCE_KERNEL_ERROR_UNKNOWN_CBID));
        env.tm(0xCEADEB47u, {1000u}); // B sleeps: A must still wait
        CHECK(env.current() == env.b);
        const auto waiters = [&] { return event_flag ? tm.get_event_flag(s32(object))->waiters.size() : tm.get_sema(s32(object))->waiters.size(); };
        CHECK(waiters() == 1u);
        if (event_flag) env.tm(0x1FB15A32u, {object, 1u});
        else env.tm(0x3F53E640u, {object, 1u});
        CHECK(waiters() == 0u);
        env.tm(0xCEADEB47u, {1000u});
        CHECK(env.current() == env.a && env.rt.cpu().pc == kRet && env.rt.cpu().gpr[2] == 0u);
    }
    {   // DelayThreadCB keeps its deadline, and another pending callback still runs.
        Env env;
        env.b = env.spawn(40);
        const auto cb = env.tm(0xE81CAF8Fu, {kName, handler, 0u});
        const auto other = env.tm(0xE81CAF8Fu, {kName, handler + 0x100u, 0u});
        const auto start = env.k.threads().now();
        env.tm(0x68DA9E36u, {5000u});
        env.tm(0x71BC9871u, {e(env.b), 20u});
        env.tm(0xC11BA8C4u, {cb, 7u});
        env.tm(0xEDBA5844u, {cb});
        env.tm(0xCEADEB47u, {50000u});
        CHECK(env.current() == env.a && env.rt.cpu().pc == kRet);
        CHECK(env.k.threads().now() >= start + 5000u && env.k.threads().now() < start + 50000u);
        const auto again = env.tm(0xE81CAF8Fu, {kName, handler, 0u});
        env.tm(0x68DA9E36u, {500000u});
        CHECK(env.current() == env.b);
        env.tm(0xC11BA8C4u, {again, 1u});
        env.tm(0xC11BA8C4u, {other, 2u});
        env.tm(0xEDBA5844u, {again});
        env.tm(0xCEADEB47u, {1000u});
        CHECK(env.current() == env.a && env.rt.cpu().pc == handler + 0x100u);
    }
}

void thread_end_during_callback() {
    Env env;
    env.b = env.spawn(40);
    const auto b = static_cast<std::uint32_t>(env.b);
    enter_callback_during_wait(env, "ThreadManForUser", 0x840E8133u, {b, 0u}); // WaitThreadEndCB
    env.tm(0x71BC9871u, {b, 20u});                   // the callback raises B above A
    CHECK(env.current() == env.b);
    env.tm(0xAA73C935u, {0x77u});                    // B exits
    CHECK(env.current() == env.a);
    return_from_callback(env);
    CHECK(!env.rt.stopped());
    CHECK(env.current() == env.a && env.rt.cpu().pc == kRet && env.rt.cpu().gpr[2] == 0x77u);
}

// Same for sceKernelSleepThreadCB and a wakeup that arrives in the callback.
void wakeup_during_callback() {
    Env env;
    env.b = env.spawn(40);
    const auto b = static_cast<std::uint32_t>(env.b);
    enter_callback_during_wait(env, "ThreadManForUser", 0x82826F70u, {}); // SleepThreadCB
    env.tm(0x71BC9871u, {b, 20u});
    CHECK(env.current() == env.b);
    CHECK(env.tm(0xD59EAD2Fu, {static_cast<std::uint32_t>(env.a)}) == 0u);
    env.tm(0xCEADEB47u, {1000u});                    // B delays -> A, still in the callback
    CHECK(env.current() == env.a && env.rt.cpu().pc == kRet); // the callback's own syscall returned
    return_from_callback(env);
    CHECK(env.current() == env.a && env.rt.cpu().pc == kRet && env.rt.cpu().gpr[2] == 0u);
    CHECK(env.k.threads().get_thread(env.a)->wakeup_count == 0);
}

// A vblank that passes while the waiter runs a callback ends the wait with 0,
// like one that passes while it sleeps; it is not a timeout.
void vblank_during_callback() {
    Env env;
    env.b = env.spawn(40);
    enter_callback_during_wait(env, "sceDisplay", 0x46F186C3u, {}); // WaitVblankStartCB
    const auto vblank = env.k.threads().vblank_count();
    while (env.k.threads().vblank_count() == vblank) env.tm(0x369ED59Du, {}); // GetSystemTimeLow
    CHECK(env.current() == env.a);
    return_from_callback(env);
    CHECK(env.current() == env.a && env.rt.cpu().pc == kRet && env.rt.cpu().gpr[2] == 0u);
}

// A thread that exits from a callback leaves the queue it was waiting in:
// the object must go to the next live waiter.
void exit_inside_callback_leaves_wait_queue() {
    Env env;
    const auto sema = env.tm(0xD6DA4BA1u, {kName, 0u, 0u, 1u, 0u});
    env.b = env.spawn(40);
    enter_callback_during_wait(env, "ThreadManForUser", 0x6D212BACu, {sema, 1u, 0u}); // WaitSemaCB
    env.tm(0xAA73C935u, {0u});                       // A exits inside the callback
    CHECK(env.current() == env.b);
    CHECK(env.k.threads().get_sema(static_cast<std::int32_t>(sema))->waiters.empty());
    env.tm(0x3F53E640u, {sema, 1u});
    CHECK(env.k.threads().get_sema(static_cast<std::int32_t>(sema))->count == 1);
}

// threads/lwmutex/lock.c starts the same thread again after it has ended.
void finished_thread_starts_again() {
    Env env;
    env.b = env.spawn(40);
    const auto b = static_cast<std::uint32_t>(env.b);
    env.tm(0x278C0DF5u, {b, 0u});
    env.k.threads().note_guest_execution(env.b, 0x08810000u); // B's entry ran
    env.tm(0xAA73C935u, {5u});
    CHECK(env.current() == env.a && env.rt.cpu().gpr[2] == 5u);
    CHECK(env.tm(0xF475845Du, {b, 0u, 0u}) == 0u);
    CHECK(env.tm(0xF475845Du, {b, 0u, 0u}) == e(SCE_KERNEL_ERROR_NOT_DORMANT));
    env.tm(0x278C0DF5u, {b, 0u});
    CHECK(env.current() == env.b && env.rt.cpu().pc == 0x08810000u);
    CHECK(env.k.threads().verified_thread_entry(env.rt.cpu(), env.b).has_value());
    // threads/change.expected, restarted priorities (caller 0x20, initial 40).
    env.tm(0x71BC9871u, {0u, 60u});
    env.tm(0xAA73C935u, {6u});
    CHECK(env.current() == env.a && env.rt.cpu().gpr[2] == 6u);
    const auto *t = env.k.threads().get_thread(env.b);
    CHECK(env.tm(0xF475845Du, {b, 0u, 0u}) == 0u && t->current_priority == 60);
    CHECK(env.tm(0x71BC9871u, {b, 10u}) == 0u || env.current() == env.b);
    CHECK(env.current() == env.b && t->current_priority == 10);
    env.tm(0xAA73C935u, {0u});
    CHECK(env.current() == env.a);
    CHECK(env.tm(0xF475845Du, {b, 0u, 0u}) == 0u && t->current_priority == 40 && env.current() == env.a);
}
} // namespace

namespace { void audio_contracts(); }
int main() {
    start_thread_with_null_args();
    semaphores();
    semaphore_signal_limits();
    event_flags();
    event_flag_timeouts();
    event_flag_delete();
    short_timeouts();
    lw_mutexes();
    mutexes();
    mutex_released_when_owner_exits();
    mutex_free_after_owner_exit_without_waiters();
    lw_mutex_stays_locked_when_owner_exits();
    delays_sleep_and_thread_end();
    thread_end_status();
    callbacks();
    audio_blocking();
    retry_survives_preemption();
    new_thread_vfpu_prefixes();
    fast_leaf_stubs_and_preempt_flag();
    huge_stack_sizes();
    lw_mutex_rejects_bad_count_when_contended();
    event_flag_attributes();
    callbacks_deleted_with_their_thread();
    callback_deleted_before_its_thread_runs();
    thread_end_during_callback();
    wakeup_during_callback();
    vblank_during_callback();
    exit_inside_callback_leaves_wait_queue();
    finished_thread_starts_again();
    audio_contracts();
    std::cout << "threadman sync failures=" << failures << "\n";
    return failures == 0 ? 0 : 1;
}

// sceAudio channel contracts (references/uofw/src/kd/audio/audio.c).
namespace {
void audio_contracts() {
    Env env;
    std::vector<std::vector<std::int16_t>> pcm;
    env.k.audio().set_sink([&](unsigned, std::uint64_t, const std::vector<std::int16_t> &s) { pcm.push_back(s); });
    const auto a = [&](std::uint32_t nid, std::initializer_list<std::uint32_t> args) { return env.call("sceAudio", nid, args); };
    const auto ch = a(0x5EC81C55u, {0xFFFFFFFFu, 64u, 0u});
    CHECK(ch == 7u);
    CHECK(a(0x95FD0C2Du, {8u, 0u}) == 0x80260003u);          // ChangeChannelConfig: bad channel
    CHECK(a(0x95FD0C2Du, {ch, 0x20u}) == 0x80260007u);       // invalid format
    CHECK(a(0x95FD0C2Du, {ch, 0x10u}) == 0u);                // mono
    CHECK(a(0x95FD0C2Du, {6u, 0u}) == 0x80260008u);          // not reserved
    CHECK(a(0xB7E1D8E7u, {ch, 0x10000u, 0u}) == 0x8026000Bu); // volume range
    CHECK(a(0xB7E1D8E7u, {ch, 0x8000u, 0x4000u}) == 0u);
    CHECK(a(0xCB2E439Eu, {ch, 65u}) == 0x80260006u);         // SetChannelDataLen alignment
    CHECK(a(0xCB2E439Eu, {6u, 64u}) == 0x80260001u);
    // Mono panned output: sink receives volume-scaled stereo.
    env.rt.memory().store16(kScratch, 0x1000u);
    for (std::uint32_t i = 1; i < 64u; ++i) env.rt.memory().store16(kScratch + i * 2u, 0u);
    CHECK(a(0xE2D56B2Du, {ch, 0x8000u, 0x4000u, kScratch}) == 64u);
    CHECK(pcm.size() == 1u && pcm[0].size() == 128u && pcm[0][0] == 0x1000 && pcm[0][1] == 0x0800);
    CHECK(a(0xB011922Fu, {ch}) > 0u);                        // rest length while playing
    CHECK(a(0xE2D56B2Du, {ch, 0x8000u, 0x8000u, kScratch}) == 64u); // queued behind
    CHECK(a(0xE2D56B2Du, {ch, 0x8000u, 0x8000u, kScratch}) == 0x80260002u); // non-blocking busy
    CHECK(a(0x95FD0C2Du, {ch, 0u}) == 0x80260002u);          // config while queued
    CHECK(a(0x6FC46853u, {ch}) == 0u);                        // release
    CHECK(a(0x6FC46853u, {ch}) == 0x80260008u);
    // Output2 (SRC channel)
    CHECK(a(0x01562BA3u, {16u}) == 0x80000104u);
    for (const auto count : {0u, 4112u, 0x80000400u, 0xFFFFFFFFu}) // also where count * channels wraps
        CHECK(a(0x01562BA3u, {count}) == 0x80000104u);
    CHECK(a(0x01562BA3u, {1024u}) == 0u);
    CHECK(a(0x01562BA3u, {1024u}) == 0x80268002u);
    CHECK(a(0x2D53F36Eu, {0x100000u, kScratch}) == 0x8026000Bu);
    CHECK(a(0x2D53F36Eu, {0x8000u, kScratch}) == 1024u);
    CHECK(a(0x43196845u, {}) == 0x80268002u);                 // still playing
    env.tm(0xCEADEB47u, {100000u});
    CHECK(a(0x43196845u, {}) == 0u);
}
} // namespace
