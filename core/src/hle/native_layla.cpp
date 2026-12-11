// Native CRI LAYLA decompression for ULUS-10512 (see hle/native_overrides.hpp
// and profiles/p3p/config/native_overrides.hpp for the addresses and evidence).
//
// layla_native() is the generated AOT code of the wrapper (0x08B493BC) and of
// the core it reaches with a goto (0x08B4B2F4), statement by statement, with
// the guest registers in locals instead of ctx.gpr: the byte stores of the
// copy loops can then no longer alias the register file, which made the AOT
// version reload registers after every store. Memory goes through the same
// AotFastView / GuestMemory accessors as the AOT code, in the same order.
// Labels keep their guest addresses (W_ wrapper, C_ core).
#include "p3p3ds/hle/native_overrides.hpp"

#include "p3p3ds/kernel_state.hpp"

#include "../../../profiles/p3p/config/native_overrides.hpp"
#include "psprecomp/runtime.hpp"

#include <cstring>
#include <vector>

namespace p3p3ds::hle {
namespace {
namespace nat = p3p3ds::profile::native;
using psprecomp::AllegrexContext;
using psprecomp::Runtime;

NativeOverrideStats g_stats;
bool g_check = false;
KernelState *g_kernel = nullptr;
// Set by layla_native on the worker when it stopped at a hand-over.
bool g_worker_handover = false;

// One decompression on the host worker at a time (the game loads from one
// thread); another PSP thread calling meanwhile waits its turn.
struct LaylaJob {
    std::uint64_t ticket{};
    std::int32_t thread{};
    AllegrexContext ctx{};
    bool handover{};
};
LaylaJob g_job;
// Decompressions this large go to the worker: about 0.11 ms per KiB on the
// game's thread (Azahar, 2026-11-28), longer than the sound buffer above
// roughly 600 KiB, and the floor-change files are 0.9-1.3 MiB.
constexpr std::uint32_t kWorkerMinBytes = 64u * 1024u;

// The guest registers the two routines read or write, as plain locals of
// layla_native (never address-taken, so byte stores cannot alias them);
// LAYLA_SPILL writes them back to ctx at every exit and hand-over.
#define LAYLA_REGS(X) X(2) X(3) X(4) X(5) X(6) X(7) X(8) X(9) X(10) X(11) X(12) X(13) X(14) X(15) X(16) X(17) X(18) X(24) X(29) X(31)
#define LAYLA_DECLARE(n) std::uint32_t r##n = ctx.gpr[n];
#define LAYLA_STORE(n) ctx.gpr[n] = r##n;
#define LAYLA_SPILL() do { LAYLA_REGS(LAYLA_STORE) } while (0)

bool in_routine(std::uint32_t pc) {
    return (pc >= nat::kLaylaWrapper && pc < nat::kLaylaWrapperEnd) || (pc >= nat::kLaylaCore && pc < nat::kLaylaCoreEnd);
}

// Runs the AOT code from `pc` with the current registers. A unit returns to
// the outer dispatcher after 2048 local jumps (the copy table counts), with
// ctx.pc inside the routine: the dispatcher continues there in normal runs;
// `finish` (check mode) keeps going until the routine has returned.
void hand_over(Runtime &rt, AllegrexContext &ctx, std::uint32_t pc, bool finish = false) {
    ctx.pc = pc; // registers already spilled
    do rt.invoke_native_fast_path(ctx.pc, ctx);
    while (finish && in_routine(ctx.pc) && ctx.pc != nat::kLaylaWrapper && !rt.stopped());
}

// aot_core: run the wrapper natively but the core and everything after it as
// AOT code (the reference of the check mode).
// on_worker: running on the host worker thread (layla_async): a hand-over to
// AOT code stops there instead (registers spilled, ctx.pc = target) and the
// game's thread continues it (g_job.handover).
void layla_native(Runtime &rt, AllegrexContext &ctx, bool aot_core, bool on_worker = false) {
    auto &mem = rt.memory();
    const auto m = mem.aot_fast_view();
    LAYLA_REGS(LAYLA_DECLARE)
    using u32 = std::uint32_t;
    using i32 = std::int32_t;
    using u8 = std::uint8_t;
    u32 jump_target = 0;

    // ---- wrapper (0x08B493BC) ----
    r29 = (r29 + u32(-16));
    r13 = (r5 + r6);
    m.aot_store32(r29 + u32(0), r16);
    r12 = (r13 + u32(-256));
    r16 = (r4 + u32(4));
    r2 = (r12 | r16);
    r2 = (r2 & 3u);
    m.aot_store32(r29 + u32(8), r18);
    r14 = (r5 + 0u);
    r18 = (r8 + 0u);
    m.aot_store32(r29 + u32(4), r17);
    r9 = (r16 + 0u);
    r17 = (r4 + 0u);
    { const bool branch_taken = r2 == 0u;
    m.aot_store32(r29 + u32(12), r31);
      if (branch_taken) goto W_08B49530;
      goto W_08B493F8;
    }
W_08B493F8:
    r2 = (mem.aot_load_word_left(r12 + u32(3), r2));
    r2 = (mem.aot_load_word_right(r12 + u32(0), r2));
    r3 = (mem.aot_load_word_left(r12 + u32(7), r3));
    r3 = (mem.aot_load_word_right(r12 + u32(4), r3));
    r4 = (mem.aot_load_word_left(r12 + u32(11), r4));
    r4 = (mem.aot_load_word_right(r12 + u32(8), r4));
    r5 = (mem.aot_load_word_left(r12 + u32(15), r5));
    r5 = (mem.aot_load_word_right(r12 + u32(12), r5));
    mem.aot_store_word_left(r9 + u32(3), r2);
    mem.aot_store_word_right(r9 + u32(0), r2);
    mem.aot_store_word_left(r9 + u32(7), r3);
    mem.aot_store_word_right(r9 + u32(4), r3);
    mem.aot_store_word_left(r9 + u32(11), r4);
    mem.aot_store_word_right(r9 + u32(8), r4);
    mem.aot_store_word_left(r9 + u32(15), r5);
    mem.aot_store_word_right(r9 + u32(12), r5);
    r12 = (r12 + u32(16));
    { const bool branch_taken = r12 != r13;
    r9 = (r9 + u32(16));
      if (branch_taken) goto W_08B493F8;
      goto W_08B49444;
    }
W_08B49444:
    r7 = (r18 + u32(256));
    goto W_08B49448;
W_08B49448:
    r6 = (r6 + u32(-256));
    r8 = (r10 + u32(-256));
    r5 = (r14 + 0u);
    r31 = nat::kLaylaWrapperResume;
    r4 = (0u + 0u);
    if (aot_core) {
        LAYLA_SPILL();
        hand_over(rt, ctx, nat::kLaylaCore, true);
        return;
    }
    goto C_08B4B2F4;
W_08B4945C:
    r7 = (r2 + 0u);
    r2 = (0u + 0u);
    r3 = (0u + 0u);
    { const bool branch_taken = i32(r7) <= 0;
    r31 = (m.aot_load32(r29 + u32(12)));
      if (branch_taken) goto W_08B494E8;
      goto W_08B49470;
    }
W_08B49470:
    r2 = (r16 | r18);
    r2 = (r2 & 3u);
    r8 = (r18 + 0u);
    r6 = (r16 + 0u);
    { const bool branch_taken = r2 == 0u;
    r9 = (r17 + u32(260));
      if (branch_taken) goto W_08B494FC;
      goto W_08B49488;
    }
W_08B49488:
    r4 = (r9 + 0u);
    goto W_08B4948C;
W_08B4948C:
    r9 = (mem.aot_load_word_left(r6 + u32(3), r9));
    r9 = (mem.aot_load_word_right(r6 + u32(0), r9));
    r2 = (mem.aot_load_word_left(r6 + u32(7), r2));
    r2 = (mem.aot_load_word_right(r6 + u32(4), r2));
    r3 = (mem.aot_load_word_left(r6 + u32(11), r3));
    r3 = (mem.aot_load_word_right(r6 + u32(8), r3));
    r5 = (mem.aot_load_word_left(r6 + u32(15), r5));
    r5 = (mem.aot_load_word_right(r6 + u32(12), r5));
    mem.aot_store_word_left(r8 + u32(3), r9);
    mem.aot_store_word_right(r8 + u32(0), r9);
    mem.aot_store_word_left(r8 + u32(7), r2);
    mem.aot_store_word_right(r8 + u32(4), r2);
    mem.aot_store_word_left(r8 + u32(11), r3);
    mem.aot_store_word_right(r8 + u32(8), r3);
    mem.aot_store_word_left(r8 + u32(15), r5);
    mem.aot_store_word_right(r8 + u32(12), r5);
    r6 = (r6 + u32(16));
    { const bool branch_taken = r6 != r4;
    r8 = (r8 + u32(16));
      if (branch_taken) goto W_08B4948C;
      goto W_08B494D8;
    }
W_08B494D8:
    r7 = (r7 + u32(256));
    goto W_08B494DC;
W_08B494DC:
    r2 = (r7 + 0u);
    r3 = (u32(i32(r7) >> 31u));
    r31 = (m.aot_load32(r29 + u32(12)));
    goto W_08B494E8;
W_08B494E8:
    r18 = (m.aot_load32(r29 + u32(8)));
    r17 = (m.aot_load32(r29 + u32(4)));
    r16 = (m.aot_load32(r29 + u32(0)));
    jump_target = r31;
    r29 = (r29 + u32(16));
    LAYLA_SPILL();
    ctx.pc = jump_target;
    ++g_stats.layla_calls;
    if (i32(r2) > 0) g_stats.layla_bytes += r2;
    return;
W_08B494FC:
    r2 = (m.aot_load32(r6 + u32(0)));
    r3 = (m.aot_load32(r6 + u32(4)));
    r4 = (m.aot_load32(r6 + u32(8)));
    r5 = (m.aot_load32(r6 + u32(12)));
    m.aot_store32(r8 + u32(0), r2);
    r6 = (r6 + u32(16));
    r8 = (r8 + u32(16));
    m.aot_store32(r8 + u32(-12), r3);
    m.aot_store32(r8 + u32(-8), r4);
    { const bool branch_taken = r6 != r9;
    m.aot_store32(r8 + u32(-4), r5);
      if (branch_taken) goto W_08B494FC;
      goto W_08B49528;
    }
W_08B49528:
    r7 = (r7 + u32(256));
    goto W_08B494DC;
W_08B49530:
    r2 = (m.aot_load32(r12 + u32(0)));
    r3 = (m.aot_load32(r12 + u32(4)));
    r4 = (m.aot_load32(r12 + u32(8)));
    r5 = (m.aot_load32(r12 + u32(12)));
    m.aot_store32(r9 + u32(0), r2);
    r12 = (r12 + u32(16));
    r9 = (r9 + u32(16));
    m.aot_store32(r9 + u32(-12), r3);
    m.aot_store32(r9 + u32(-8), r4);
    { const bool branch_taken = r12 != r13;
    m.aot_store32(r9 + u32(-4), r5);
      if (branch_taken) goto W_08B49530;
      goto W_08B4955C;
    }
W_08B4955C:
    r7 = (r18 + u32(256));
    goto W_08B49448;

    // ---- core (0x08B4B2F4) ----
C_08B4B2F4:
    r14 = (r7 + r8);
    r2 = (r7 < r5 ? 1u : 0u);
    r13 = (r7 + 0u);
    r15 = (r2 < u32(1) ? 1u : 0u);
    r10 = (r5 + r6);
    r7 = (r14 + 0u);
    r8 = (0u + 0u);
    { const bool branch_taken = r14 == r13;
    r9 = (0u + 0u);
      if (branch_taken) goto C_08B4B3E4;
      goto C_08B4B318;
    }
C_08B4B318:
    r24 = (2244u << 16u);
    r2 = (i32(r9) < 25 ? 1u : 0u);
    goto C_08B4B320;
C_08B4B320:
    { const bool branch_taken = r2 == 0u;
    r5 = (r9 + u32(8));
      if (branch_taken) goto C_08B4B3A0;
      goto C_08B4B328;
    }
C_08B4B328:
    r2 = (0u + u32(25));
    r2 = (r2 - r9);
    r3 = (i32(r5) < 25 ? 1u : 0u);
    { const bool branch_taken = r3 != 0u;
    r4 = (r2 & 31u);
      if (branch_taken) goto C_08B4B66C;
      goto C_08B4B33C;
    }
C_08B4B33C:
    r10 = (r10 + u32(-1));
    r3 = (m.aot_load8(r10 + u32(0)));
    r9 = (r9 + u32(8));
    r2 = (r8 << 8u);
    r4 = (i32(r9) < 25 ? 1u : 0u);
    { const bool branch_taken = r4 == 0u;
    r8 = (r2 | r3);
      if (branch_taken) goto C_08B4B3A0;
      goto C_08B4B358;
    }
C_08B4B358:
    r6 = (r10 + 0u);
    goto C_08B4B35C;
C_08B4B35C:
    r4 = (m.aot_load8(r6 + u32(-1)));
    r2 = (r8 << 8u);
    r5 = (m.aot_load8(r6 + u32(-2)));
    r8 = (r2 | r4);
    r3 = (r8 << 8u);
    r4 = (m.aot_load8(r6 + u32(-3)));
    r8 = (r3 | r5);
    r6 = (r6 + u32(-4));
    r2 = (r8 << 8u);
    r3 = (m.aot_load8(r6 + u32(0)));
    r8 = (r2 | r4);
    r9 = (r9 + u32(32));
    r2 = (r8 << 8u);
    r4 = (i32(r9) < 25 ? 1u : 0u);
    r8 = (r2 | r3);
    { const bool branch_taken = r4 != 0u;
    r10 = (r10 + u32(-4));
      if (branch_taken) goto C_08B4B35C;
      goto C_08B4B3A0;
    }
C_08B4B3A0:
    r2 = (r9 << 2u);
    r4 = (r24 + u32(-24176));
    r2 = (r2 + r4);
    r3 = (m.aot_load32(r2 + u32(0)));
    r3 = (r8 & r3);
    { const bool branch_taken = r3 != 0u;
    r9 = (r9 + u32(-1));
      if (branch_taken) goto C_08B4B400;
      goto C_08B4B3BC;
    }
C_08B4B3BC:
    r2 = (0u + u32(1));
    { const bool branch_taken = r15 == r2;
    r3 = (r7 + u32(-1));
      if (branch_taken) goto C_08B4B3EC;
      goto C_08B4B3C8;
    }
C_08B4B3C8:
    r2 = (r9 + u32(-8));
    r9 = (r2 + 0u);
    r7 = (r3 + 0u);
    r2 = (r8 >> (r2 & 31u));
    goto C_08B4B3D8;
C_08B4B3D8:
    m.aot_store8(r7 + u32(0), static_cast<u8>(r2));
    goto C_08B4B3DC;
C_08B4B3DC:
    if (r7 != r13) {
    r2 = (i32(r9) < 25 ? 1u : 0u);
        goto C_08B4B320;
    }
    goto C_08B4B3E4;
C_08B4B3E4:
    jump_target = r31;
    r2 = (r14 - r7);
    if (jump_target == nat::kLaylaWrapperResume) goto W_08B4945C;
    LAYLA_SPILL();
    if (on_worker) { ctx.pc = jump_target; g_worker_handover = true; return; }
    hand_over(rt, ctx, jump_target);
    ++g_stats.layla_handovers;
    return;
C_08B4B3EC:
    r2 = (r3 < r10 ? 1u : 0u);
    { const bool branch_taken = r2 == 0u;
    r7 = (r14 + 0u);
      if (branch_taken) goto C_08B4B3C8;
      goto C_08B4B3F8;
    }
C_08B4B3F8:
    goto C_08B4B3E4;
C_08B4B400:
    r2 = (r9 + u32(-13));
    r4 = (r2 + u32(-2));
    r3 = (r8 >> (r4 & 31u));
    r2 = (r8 >> (r2 & 31u));
    r6 = (r2 & 8191u);
    r3 = (r3 & 3u);
    r2 = (0u + u32(3));
    r9 = (r4 + 0u);
    { const bool branch_taken = r3 == r2;
    r5 = (0u + 0u);
      if (branch_taken) goto C_08B4B5E0;
      goto C_08B4B428;
    }
C_08B4B428:
    r2 = (r5 + r3);
    goto C_08B4B42C;
C_08B4B42C:
    r3 = (0u + u32(1));
    { const bool branch_taken = r15 == r3;
    r5 = (r2 + u32(3));
      if (branch_taken) goto C_08B4B5C8;
      goto C_08B4B438;
    }
C_08B4B438:
    r3 = (r5 + u32(-3));
    goto C_08B4B43C;
C_08B4B43C:
    r4 = (r7 + r6);
    r2 = (r3 < u32(5) ? 1u : 0u);
    { const bool branch_taken = r2 == 0u;
    r6 = (r4 + u32(3));
      if (branch_taken) goto C_08B4B514;
      goto C_08B4B44C;
    }
C_08B4B44C:
    r2 = (r3 << 2u);
    r3 = (2233u << 16u);
    r3 = (r3 + u32(22524));
    r2 = (r2 + r3);
    r4 = (m.aot_load32(r2 + u32(0)));
    jump_target = r4;
    // The copy table (validated at registration) sends short back-references
    // into an unrolled byte-copy chain; anything else continues as AOT code.
    if (jump_target == nat::kLaylaCopyTargets[0]) goto C_08B4B468;
    if (jump_target == nat::kLaylaCopyTargets[1]) goto C_08B4B494;
    if (jump_target == nat::kLaylaCopyTargets[2]) goto C_08B4B4B4;
    if (jump_target == nat::kLaylaCopyTargets[3]) goto C_08B4B4D4;
    if (jump_target == nat::kLaylaCopyTargets[4]) goto C_08B4B4F4;
    LAYLA_SPILL();
    if (on_worker) { ctx.pc = jump_target; g_worker_handover = true; return; }
    hand_over(rt, ctx, jump_target);
    ++g_stats.layla_handovers;
    return;
C_08B4B468:
    r6 = (r6 + u32(-1));
    r2 = (m.aot_load8(r6 + u32(0)));
    r7 = (r7 + u32(-1));
    goto C_08B4B474;
C_08B4B474:
    m.aot_store8(r7 + u32(0), static_cast<u8>(r2));
    r6 = (r6 + u32(-1));
    r7 = (r7 + u32(-1));
    r2 = (m.aot_load8(r6 + u32(0)));
    m.aot_store8(r7 + u32(0), static_cast<u8>(r2));
    r7 = (r7 + u32(-1));
    r2 = (m.aot_load8(r6 + u32(-1)));
    goto C_08B4B3D8;
C_08B4B494:
    r6 = (r6 + u32(-1));
    r2 = (m.aot_load8(r6 + u32(0)));
    r7 = (r7 + u32(-1));
    goto C_08B4B4A0;
C_08B4B4A0:
    m.aot_store8(r7 + u32(0), static_cast<u8>(r2));
    r6 = (r6 + u32(-1));
    r7 = (r7 + u32(-1));
    r2 = (m.aot_load8(r6 + u32(0)));
    goto C_08B4B474;
C_08B4B4B4:
    r6 = (r6 + u32(-1));
    r2 = (m.aot_load8(r6 + u32(0)));
    r7 = (r7 + u32(-1));
    goto C_08B4B4C0;
C_08B4B4C0:
    m.aot_store8(r7 + u32(0), static_cast<u8>(r2));
    r6 = (r6 + u32(-1));
    r7 = (r7 + u32(-1));
    r2 = (m.aot_load8(r6 + u32(0)));
    goto C_08B4B4A0;
C_08B4B4D4:
    r6 = (r6 + u32(-1));
    r2 = (m.aot_load8(r6 + u32(0)));
    r7 = (r7 + u32(-1));
    goto C_08B4B4E0;
C_08B4B4E0:
    m.aot_store8(r7 + u32(0), static_cast<u8>(r2));
    r6 = (r6 + u32(-1));
    r7 = (r7 + u32(-1));
    r2 = (m.aot_load8(r6 + u32(0)));
    goto C_08B4B4C0;
C_08B4B4F4:
    r6 = (r6 + u32(-1));
    r2 = (m.aot_load8(r6 + u32(0)));
    r7 = (r7 + u32(-1));
    r6 = (r6 + u32(-1));
    m.aot_store8(r7 + u32(0), static_cast<u8>(r2));
    r7 = (r7 + u32(-1));
    r2 = (m.aot_load8(r6 + u32(0)));
    goto C_08B4B4E0;
C_08B4B514:
    r11 = (r6 - r5);
    r2 = (r11 < r6 ? 1u : 0u);
    { const bool branch_taken = r2 == 0u;
    r12 = (r4 + u32(2));
      if (branch_taken) goto C_08B4B3DC;
      goto C_08B4B524;
    }
C_08B4B524:
    r2 = (r11 - r6);
    r3 = (r11 < r12 ? 1u : 0u);
    { const bool branch_taken = r3 != 0u;
    r5 = (r2 & 3u);
      if (branch_taken) goto C_08B4B58C;
      goto C_08B4B534;
    }
C_08B4B534:
    r6 = (r6 + u32(-1));
    r2 = (m.aot_load8(r6 + u32(0)));
    r7 = (r7 + u32(-1));
    r5 = (r11 < r6 ? 1u : 0u);
    { const bool branch_taken = r5 == 0u;
    m.aot_store8(r7 + u32(0), static_cast<u8>(r2));
      if (branch_taken) goto C_08B4B3DC;
      goto C_08B4B54C;
    }
C_08B4B54C:
    r4 = (r7 + 0u);
    goto C_08B4B550;
C_08B4B550:
    r3 = (m.aot_load8(r6 + u32(-1)));
    r7 = (r7 + u32(-4));
    m.aot_store8(r4 + u32(-1), static_cast<u8>(r3));
    r2 = (m.aot_load8(r6 + u32(-2)));
    m.aot_store8(r4 + u32(-2), static_cast<u8>(r2));
    r3 = (m.aot_load8(r6 + u32(-3)));
    r6 = (r6 + u32(-4));
    r5 = (r11 < r6 ? 1u : 0u);
    m.aot_store8(r4 + u32(-3), static_cast<u8>(r3));
    r4 = (r4 + u32(-4));
    r2 = (m.aot_load8(r6 + u32(0)));
    { const bool branch_taken = r5 != 0u;
    m.aot_store8(r4 + u32(0), static_cast<u8>(r2));
      if (branch_taken) goto C_08B4B550;
      goto C_08B4B584;
    }
C_08B4B584:
    goto C_08B4B3DC;
C_08B4B58C:
    { const bool branch_taken = r5 == 0u;
    r2 = (i32(r5) < 3 ? 1u : 0u);
      if (branch_taken) goto C_08B4B54C;
      goto C_08B4B594;
    }
C_08B4B594:
    { const bool branch_taken = r2 == 0u;
    r2 = (i32(r5) < 2 ? 1u : 0u);
      if (branch_taken) goto C_08B4B534;
      goto C_08B4B59C;
    }
C_08B4B59C:
    if (r2 != 0u) {
    r2 = (m.aot_load8(r4 + u32(2)));
        goto C_08B4B5B8;
    }
    goto C_08B4B5A4;
C_08B4B5A4:
    r6 = (r6 + u32(-1));
    r2 = (m.aot_load8(r6 + u32(0)));
    r7 = (r7 + u32(-1));
    m.aot_store8(r7 + u32(0), static_cast<u8>(r2));
    goto C_08B4B534;
C_08B4B5B8:
    r7 = (r7 + u32(-1));
    r6 = (r12 + 0u);
    m.aot_store8(r7 + u32(0), static_cast<u8>(r2));
    goto C_08B4B5A4;
C_08B4B5C8:
    r2 = (r7 - r5);
    r2 = (r2 < r10 ? 1u : 0u);
    if (r2 == 0u) {
    r3 = (r5 + u32(-3));
        goto C_08B4B43C;
    }
    goto C_08B4B5D8;
C_08B4B5D8:
    r7 = (r14 + 0u);
    goto C_08B4B3E4;
C_08B4B5E0:
    r2 = (r4 + u32(-3));
    r3 = (r8 >> (r2 & 31u));
    r9 = (r2 + 0u);
    r3 = (r3 & 7u);
    r2 = (0u + u32(7));
    { const bool branch_taken = r3 != r2;
    r5 = (0u + u32(3));
      if (branch_taken) goto C_08B4B428;
      goto C_08B4B5FC;
    }
C_08B4B5FC:
    r2 = (r9 + u32(-5));
    r3 = (r8 >> (r2 & 31u));
    r9 = (r2 + 0u);
    r3 = (r3 & 31u);
    r2 = (0u + u32(31));
    { const bool branch_taken = r3 != r2;
    r5 = (0u + u32(10));
      if (branch_taken) goto C_08B4B428;
      goto C_08B4B618;
    }
C_08B4B618:
    r10 = (r10 + u32(-1));
    r4 = (m.aot_load8(r10 + u32(0)));
    r3 = (r8 << 8u);
    r8 = (r3 | r4);
    r2 = (r8 >> (r9 & 31u));
    r3 = (r2 & 255u);
    r2 = (0u + u32(255));
    { const bool branch_taken = r3 != r2;
    r5 = (0u + u32(41));
      if (branch_taken) goto C_08B4B428;
      goto C_08B4B63C;
    }
C_08B4B63C:
    r5 = (0u + u32(296));
    r11 = (0u + u32(255));
    goto C_08B4B644;
C_08B4B644:
    r10 = (r10 + u32(-1));
    r4 = (m.aot_load8(r10 + u32(0)));
    r3 = (r8 << 8u);
    r8 = (r3 | r4);
    r2 = (r8 >> (r9 & 31u));
    r3 = (r2 & 255u);
    { const bool branch_taken = r3 != r11;
    r2 = (r5 + r3);
      if (branch_taken) goto C_08B4B42C;
      goto C_08B4B664;
    }
C_08B4B664:
    r5 = (r5 + u32(255));
    goto C_08B4B644;
C_08B4B66C:
    { const bool branch_taken = r4 == 0u;
    r2 = (i32(r4) < 9 ? 1u : 0u);
      if (branch_taken) goto C_08B4B358;
      goto C_08B4B674;
    }
C_08B4B674:
    { const bool branch_taken = r2 != 0u;
    r2 = (i32(r4) < 17 ? 1u : 0u);
      if (branch_taken) goto C_08B4B33C;
      goto C_08B4B67C;
    }
C_08B4B67C:
    if (r2 != 0u) {
    r10 = (r10 + u32(-1));
        goto C_08B4B6A8;
    }
    goto C_08B4B684;
C_08B4B684:
    r2 = (i32(r4) < 25 ? 1u : 0u);
    { const bool branch_taken = r2 == 0u;
    r6 = (r10 + 0u);
      if (branch_taken) goto C_08B4B35C;
      goto C_08B4B690;
    }
C_08B4B690:
    r10 = (r10 + u32(-1));
    r3 = (m.aot_load8(r10 + u32(0)));
    r2 = (r8 << 8u);
    r9 = (r5 + 0u);
    r8 = (r2 | r3);
    r10 = (r10 + u32(-1));
    goto C_08B4B6A8;
C_08B4B6A8:
    r3 = (m.aot_load8(r10 + u32(0)));
    r2 = (r8 << 8u);
    r9 = (r9 + u32(8));
    r8 = (r2 | r3);
    goto C_08B4B33C;
}

// One guest memory span saved before a checked call.
struct Span {
    std::uint32_t address{};
    std::vector<std::uint8_t> before, aot;
};

// Check mode: AOT reference first (native wrapper prologue, AOT core and
// epilogue), memory put back, then the native version; any difference in the
// spans the routine can touch or in the registers counts as a mismatch and the
// AOT result is kept.
void layla_checked(Runtime &rt, AllegrexContext &ctx) {
    auto &mem = rt.memory();
    const std::uint32_t work = ctx.gpr[4], src = ctx.gpr[5], src_size = ctx.gpr[6], dst = ctx.gpr[8], dst_size = ctx.gpr[10];
    const std::uint32_t sp = ctx.gpr[29];
    const std::uint32_t dst_lo = dst >= 4096u ? dst - 4096u : dst;
    std::vector<Span> spans = {{work, {}, {}}, {src, {}, {}}, {dst_lo, {}, {}}, {sp - 16u, {}, {}}};
    const std::uint32_t lengths[4] = {264u, src_size, dst_size + (dst - dst_lo) + 16u, 16u};
    for (int i = 0; i < 4; ++i) {
        const auto *p = mem.raw_pointer(spans[i].address, lengths[i]);
        if (p == nullptr || lengths[i] > (8u << 20)) { // outside RAM: no comparison, plain native run
            layla_native(rt, ctx, false);
            return;
        }
        spans[i].before.assign(p, p + lengths[i]);
    }
    AllegrexContext reference = ctx;
    layla_native(rt, reference, true);
    for (auto &s : spans) {
        const auto *p = mem.raw_pointer(s.address, s.before.size());
        s.aot.assign(p, p + s.before.size());
    }
    for (auto &s : spans) std::memcpy(mem.raw_pointer(s.address, s.before.size()), s.before.data(), s.before.size());
    layla_native(rt, ctx, false);
    bool same = ctx.gpr == reference.gpr && ctx.pc == reference.pc;
    for (const auto &s : spans)
        same = same && std::memcmp(mem.raw_pointer(s.address, s.aot.size()), s.aot.data(), s.aot.size()) == 0;
    ++g_stats.layla_checked;
    if (!same) {
        ++g_stats.layla_mismatches;
        for (auto &s : spans) std::memcpy(mem.raw_pointer(s.address, s.aot.size()), s.aot.data(), s.aot.size());
        ctx = reference;
    }
}

bool in_ram(Runtime &rt, std::uint32_t address, std::uint32_t length) {
    return length <= (8u << 20) && rt.memory().raw_pointer(address, length) != nullptr;
}

void wait_retry(Runtime &rt, AllegrexContext &ctx, std::uint64_t micros) {
    auto &tm = g_kernel->threads();
    ctx.pc = nat::kLaylaWrapper; // resume at the wrapper: layla_entry runs again
    WaitInfo wait{WaitType::Io, 0, tm.now() + micros};
    wait.retry = true;
    tm.block_current(rt, ctx, wait);
}

// Large decompressions on the host worker: the calling PSP thread waits
// (retried at the wrapper entry) and the other PSP threads -- sound,
// rendering -- run meanwhile. Same code, same result (layla_native on a copy
// of the registers); only when the game's thread sees it changes. Returns
// false when the call should run here instead.
bool layla_async(Runtime &rt, AllegrexContext &ctx) {
    if (g_kernel == nullptr) return false;
    auto &worker = g_kernel->io().worker();
    auto &tm = g_kernel->threads();
    const auto *cur = tm.current_thread();
    if (g_job.ticket != 0u) {
        if (cur == nullptr || cur->uid != g_job.thread || !worker.done(g_job.ticket)) {
            worker.retry_pause(tm.other_thread_ready());
            wait_retry(rt, ctx, IoManager::kHostRetryUs);
            return true;
        }
        (void)worker.take_result(g_job.ticket);
        tm.set_host_job_owner(0);
        ctx.gpr = g_job.ctx.gpr; // the routine reads and writes general registers only
        ctx.pc = g_job.ctx.pc;
        const bool handover = g_job.handover;
        g_job = LaylaJob{};
        if (handover) {
            hand_over(rt, ctx, ctx.pc);
            ++g_stats.layla_handovers;
        }
        return true;
    }
    if (!worker.threaded() || cur == nullptr || cur->callback) return false;
    const std::uint32_t work = ctx.gpr[4], src = ctx.gpr[5], src_size = ctx.gpr[6], dst = ctx.gpr[8], dst_size = ctx.gpr[10];
    if (dst_size < kWorkerMinBytes || !in_ram(rt, work, 264u) || !in_ram(rt, src, src_size) ||
        !in_ram(rt, dst >= 4096u ? dst - 4096u : dst, dst_size + 4096u + 16u) || !in_ram(rt, ctx.gpr[29] - 16u, 16u))
        return false;
    g_job.ctx = ctx;
    g_job.thread = cur->uid;
    g_job.handover = false;
    if (g_stats.layla_on_worker++ == 0u) {
        g_stats.layla_thread_priority = cur->current_priority;
        g_stats.layla_held_threads = tm.threads_below(cur->uid);
    }
    // Only higher-priority PSP threads run until the job is done (see
    // ThreadManager::set_host_job_owner).
    tm.set_host_job_owner(cur->uid);
    Runtime *runtime = &rt;
    g_job.ticket = worker.submit([runtime]() -> std::int64_t {
        g_worker_handover = false;
        layla_native(*runtime, g_job.ctx, false, true);
        g_job.handover = g_worker_handover;
        return 0;
    });
    wait_retry(rt, ctx, dst_size / 16u); // first look after about the in-place time
    return true;
}

void layla_entry(Runtime &rt, AllegrexContext &ctx) {
    if (g_check) layla_checked(rt, ctx);
    else if (!layla_async(rt, ctx)) layla_native(rt, ctx, false);
}

} // namespace

std::uint32_t guest_code_hash(Runtime &rt, std::uint32_t begin, std::uint32_t end) {
    std::uint32_t h = 0x811C9DC5u;
    for (std::uint32_t a = begin; a < end; a += 4u) {
        const std::uint32_t w = rt.memory().load32(a);
        for (int k = 0; k < 4; ++k) h = (h ^ ((w >> (8 * k)) & 0xFFu)) * 0x01000193u;
    }
    return h;
}

void register_native_overrides(Runtime &rt, bool check, KernelState *kernel) {
    g_stats = NativeOverrideStats{};
    g_check = check;
    g_kernel = kernel;
    g_job = LaylaJob{};
    std::uint32_t h = guest_code_hash(rt, nat::kLaylaWrapper, nat::kLaylaWrapperEnd);
    h ^= guest_code_hash(rt, nat::kLaylaCore, nat::kLaylaCoreEnd) * 0x9E3779B1u;
    g_stats.layla_code_hash = h;
    bool tables = true;
    for (std::uint32_t n = 0; n <= 32u; ++n)
        tables = tables && rt.memory().load32(nat::kLaylaMaskTable + 4u * n) == (n == 0u ? 0u : 1u << (n - 1u));
    for (std::uint32_t i = 0; i < 5u; ++i)
        tables = tables && rt.memory().load32(nat::kLaylaCopyTable + 4u * i) == nat::kLaylaCopyTargets[i];
    // Every hand-over target must exist as an AOT entry (invoke_native_fast_path).
    bool entries = rt.has_function(nat::kLaylaCore) && rt.has_function(nat::kLaylaWrapperResume);
    for (const auto t : nat::kLaylaCopyTargets) entries = entries && rt.has_function(t);
    if (nat::kLaylaCodeHash != 0u && h == nat::kLaylaCodeHash && tables && entries) {
        rt.register_function(nat::kLaylaWrapper, &layla_entry, "native_layla");
        g_stats.layla_enabled = true;
    }
    register_minimap_nearest(rt, g_stats);
}

const NativeOverrideStats &native_override_stats() noexcept { return g_stats; }

} // namespace p3p3ds::hle
