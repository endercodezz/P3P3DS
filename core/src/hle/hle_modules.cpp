#include "p3p3ds/hle/hle_modules.hpp"
#include "p3p3ds/hle/display.hpp"
#include "p3p3ds/hle/audio.hpp"
#include "p3p3ds/hle/iofilemgr.hpp"
#include "p3p3ds/hle/modulemgr.hpp"
#include "p3p3ds/hle/sascore.hpp"
#include "p3p3ds/hle/mpeg.hpp"
#include "p3p3ds/hle/ge.hpp"
#include "p3p3ds/hle/sysmem.hpp"
#include "p3p3ds/hle/threadman.hpp"
#include "p3p3ds/kernel_state.hpp"
#include "psprecomp/allegrex_context.hpp"
#include "psprecomp/runtime.hpp"

#include <atomic>
#include <cstdlib>

namespace p3p3ds::hle {
namespace {

template <void (*Fallback)(psprecomp::Runtime &, psprecomp::AllegrexContext &),
          void (*Body)(KernelState &, psprecomp::AllegrexContext &)>
void fast_leaf_stub(psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) {
    auto *kernel = active_kernel_state();
    if (__builtin_expect(kernel == nullptr || rt.frontier_diagnostics || psprecomp::runtime_profile().enabled, 0)) {
        const auto caller = psprecomp::capture_runtime_execution_context();
        const std::uint32_t return_address = ctx.gpr[31];
        Fallback(rt, ctx);
        if (psprecomp::runtime_execution_context_matches(caller)) ctx.pc = return_address;
        return;
    }
    Body(*kernel, ctx);
    ctx.pc = ctx.gpr[31];
    kernel->threads().on_syscall_return(rt, ctx);
}

void fb_suspend_intr(psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) { rt.invoke_import("Kernel_Library", 0x092968F4u, ctx); }
void fb_resume_intr(psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) { rt.invoke_import("Kernel_Library", 0x5F10D406u, ctx); }
void fb_sys_time_low(psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) { rt.invoke_import("ThreadManForUser", 0x369ED59Du, ctx); }
void fb_sys_time_wide(psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) { rt.invoke_import("ThreadManForUser", 0x82BC5777u, ctx); }
void fb_thread_id_kl(psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) { rt.invoke_import("Kernel_Library", 0x293B45B8u, ctx); }
void fb_thread_id_tm(psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) { rt.invoke_import("ThreadManForUser", 0x293B45B8u, ctx); }
void fb_dcache_79d(psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) { rt.invoke_import("UtilsForUser", 0x79D1C3FAu, ctx); }
void fb_dcache_b43(psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) { rt.invoke_import("UtilsForUser", 0xB435DEC5u, ctx); }
void fb_dcache_34b(psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) { rt.invoke_import("UtilsForUser", 0x34B9FA9Eu, ctx); }
void fb_dcache_3ee(psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) { rt.invoke_import("UtilsForUser", 0x3EE30821u, ctx); }
void fb_dcache_bfa(psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) { rt.invoke_import("UtilsForUser", 0xBFA98062u, ctx); }
void fb_dcache_800(psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) { rt.invoke_import("UtilsForUser", 0x80001C4Cu, ctx); }
void fb_display_vcount(psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) { rt.invoke_import("sceDisplay", 0x9C6EAAD7u, ctx); }

void body_suspend_intr(KernelState &kernel, psprecomp::AllegrexContext &ctx) {
    ctx.set_gpr(2, kernel.interrupts_enabled() ? 1u : 0u);
    kernel.set_interrupts_enabled(false);
}
void body_resume_intr(KernelState &kernel, psprecomp::AllegrexContext &ctx) {
    kernel.set_interrupts_enabled(ctx.gpr[4] != 0u);
    ctx.set_gpr(2, 0u);
}
void body_sys_time_low(KernelState &kernel, psprecomp::AllegrexContext &ctx) {
    ctx.set_gpr(2, static_cast<std::uint32_t>(kernel.threads().now()));
}
void body_sys_time_wide(KernelState &kernel, psprecomp::AllegrexContext &ctx) {
    const std::uint64_t now = kernel.threads().now();
    ctx.set_gpr(2, static_cast<std::uint32_t>(now));
    ctx.set_gpr(3, static_cast<std::uint32_t>(now >> 32u));
}
void body_thread_id(KernelState &kernel, psprecomp::AllegrexContext &ctx) {
    ctx.set_gpr(2, static_cast<std::uint32_t>(kernel.threads().current_thread_id()));
}
void body_dcache_wb(KernelState &, psprecomp::AllegrexContext &ctx) {
    std::atomic_thread_fence(std::memory_order_seq_cst);
    ctx.set_gpr(2, 0u);
}
void body_display_vcount(KernelState &kernel, psprecomp::AllegrexContext &ctx) {
    ctx.set_gpr(2, static_cast<std::uint32_t>(kernel.threads().vblank_count()));
}

// Fast leaf stubs never block or run guest code (a thread switch can only come
// from on_syscall_return's preemption check); Runtime::invoke_chained_import
// runs them at the call site instead of unwinding every nested native frame to
// the outer dispatcher for each of the ~22,000 interrupt suspend/resume calls
// per second of a battle.
void register_fast(psprecomp::Runtime &runtime, std::uint32_t stub, psprecomp::Runtime::RecompiledFunction function,
                   const char *name) {
    runtime.register_function(stub, function, name);
}

void install_fast_leaf_stubs(psprecomp::Runtime &runtime, KernelState &kernel) {
    if (std::getenv("PSPRECOMP_HLE_HISTOGRAM") != nullptr) return;
    for (const auto &[lib, nid, stub] : kernel.modules().host_imports()) {
        if (stub == 0u || (stub & 3u) != 0u) continue;
        if (lib == "Kernel_Library") {
            if (nid == 0x092968F4u) register_fast(runtime, stub, &fast_leaf_stub<fb_suspend_intr, body_suspend_intr>, "fast_sceKernelCpuSuspendIntr");
            else if (nid == 0x5F10D406u) register_fast(runtime, stub, &fast_leaf_stub<fb_resume_intr, body_resume_intr>, "fast_sceKernelCpuResumeIntr");
            else if (nid == 0x293B45B8u) register_fast(runtime, stub, &fast_leaf_stub<fb_thread_id_kl, body_thread_id>, "fast_sceKernelGetThreadId");
        } else if (lib == "ThreadManForUser") {
            if (nid == 0x369ED59Du) register_fast(runtime, stub, &fast_leaf_stub<fb_sys_time_low, body_sys_time_low>, "fast_sceKernelGetSystemTimeLow");
            else if (nid == 0x82BC5777u) register_fast(runtime, stub, &fast_leaf_stub<fb_sys_time_wide, body_sys_time_wide>, "fast_sceKernelGetSystemTimeWide");
            else if (nid == 0x293B45B8u) register_fast(runtime, stub, &fast_leaf_stub<fb_thread_id_tm, body_thread_id>, "fast_sceKernelGetThreadId");
        } else if (lib == "UtilsForUser") {
            if (nid == 0x79D1C3FAu) register_fast(runtime, stub, &fast_leaf_stub<fb_dcache_79d, body_dcache_wb>, "fast_dcache_79d");
            else if (nid == 0xB435DEC5u) register_fast(runtime, stub, &fast_leaf_stub<fb_dcache_b43, body_dcache_wb>, "fast_dcache_b43");
            else if (nid == 0x34B9FA9Eu) register_fast(runtime, stub, &fast_leaf_stub<fb_dcache_34b, body_dcache_wb>, "fast_dcache_34b");
            else if (nid == 0x3EE30821u) register_fast(runtime, stub, &fast_leaf_stub<fb_dcache_3ee, body_dcache_wb>, "fast_dcache_3ee");
            else if (nid == 0xBFA98062u) register_fast(runtime, stub, &fast_leaf_stub<fb_dcache_bfa, body_dcache_wb>, "fast_dcache_bfa");
            else if (nid == 0x80001C4Cu) register_fast(runtime, stub, &fast_leaf_stub<fb_dcache_800, body_dcache_wb>, "fast_dcache_800");
        } else if (lib == "sceDisplay") {
            if (nid == 0x9C6EAAD7u) register_fast(runtime, stub, &fast_leaf_stub<fb_display_vcount, body_display_vcount>, "fast_sceDisplayGetVcount");
        }
    }
}

} // namespace

void register_all_hle_modules(psprecomp::Runtime &runtime, KernelState &kernel) {
    install_threadman_post_import_hook();
    register_sysmem_user_for_user(runtime, kernel);
    register_threadman_for_user(runtime, kernel);
    register_display_module(runtime, kernel);
    register_ge_module(runtime, kernel);
    register_umd_module(runtime, kernel);
    register_audio_module(runtime, kernel);
    register_iofilemgr_module(runtime, kernel);
    register_modulemgr_module(runtime, kernel);
    register_sascore_module(runtime, kernel);
    register_mpeg_module(runtime, kernel);
    register_utility_module(runtime, kernel);
    register_utils_module(runtime, kernel);
    register_ctrl_module(runtime, kernel);

    // ModuleMgrForUser::0xD8B73127 - sceKernelGetModuleIdByAddress
    runtime.register_hle("ModuleMgrForUser", 0xD8B73127u,
        [](psprecomp::Runtime &, psprecomp::AllegrexContext &ctx) {
            // DIRTY_FIRST_FRAME: return main game module UID 1
            ctx.set_gpr(2, 1u);
        });

    // Kernel_Library::0xA089ECA4 - sceKernelMemset
    runtime.register_hle("Kernel_Library", 0xA089ECA4u,
        [](psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) {
            const std::uint32_t dest = ctx.gpr[4];
            const std::uint8_t val = static_cast<std::uint8_t>(ctx.gpr[5]);
            const std::uint32_t size = ctx.gpr[6];
            for (std::uint32_t i = 0; i < size; ++i) {
                rt.memory().store8(dest + i, val);
            }
            ctx.set_gpr(2, dest);
        });

    // Kernel_Library::sceKernelMemcpy (PSPSDK/uOFW NID, not TryLock).
    runtime.register_hle("Kernel_Library", 0x1839852Au,
        [](psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) {
            const auto dst = ctx.gpr[4], src = ctx.gpr[5], size = ctx.gpr[6];
            if (size && (!rt.memory().contains(dst, size) || !rt.memory().contains(src, size))) {
                rt.stop("sceKernelMemcpy invalid guest range"); return;
            }
            // Forward guest copy; do not use host pointers that bypass VRAM accounting.
            for (std::uint32_t i = 0; i < size; ++i)
                rt.memory().store8(dst + i, rt.memory().load8(src + i));
            ctx.set_gpr(2, dst);
        });

    // LoadExecForUser::0x4AC57943 - sceKernelRegisterExitCallback
    runtime.register_hle("LoadExecForUser", 0x4AC57943u,
        [](psprecomp::Runtime &, psprecomp::AllegrexContext &ctx) {
            // DIRTY_FIRST_FRAME: exit callback registered
            ctx.set_gpr(2, 0u);
        });

    // sceImpose::0x36AA6E91 - sceImposeSetLanguageMode
    runtime.register_hle("sceImpose", 0x36AA6E91u,
        [](psprecomp::Runtime &, psprecomp::AllegrexContext &ctx) {
            // DIRTY_FIRST_FRAME: language mode set
            ctx.set_gpr(2, 0u);
        });

    // sceUtility::0x2A2B3DE0 - sceUtilityLoadNetModule / sceUtilityLoadModule
    runtime.register_hle("sceUtility", 0x2A2B3DE0u,
        [](psprecomp::Runtime &, psprecomp::AllegrexContext &ctx) {
            // DIRTY_FIRST_FRAME: utility module loaded
            ctx.set_gpr(2, 0u);
        });

    install_fast_leaf_stubs(runtime, kernel);
}

} // namespace p3p3ds::hle
