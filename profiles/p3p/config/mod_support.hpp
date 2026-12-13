#pragma once
// SPDX-License-Identifier: GPL-3.0-or-later
// ULUS-10512 only. The profile schedules extra calls to the game's CRI binder.
// The executable, archive data, and the two original volume names stay intact.
#include "mod_paths.hpp"
#include "mod_cpk.hpp"
#include "p3p3ds/kernel_state.hpp"
#include "psprecomp/runtime.hpp"

#include <array>
#include <stdexcept>
#include <string>
#include <string_view>

namespace psprecomp {
void recomp_unit_0204(Runtime &, AllegrexContext &);
}

namespace p3p3ds::profile::mods {
using psprecomp::AllegrexContext;
using psprecomp::Runtime;
using U32 = std::uint32_t;

// [VERIFIED] Original ULUS-10512 ELF (hash in aot_layout.cmake). main.c
// formats %sumd0.cpk at 08804770, calls BindCpk at 088047C0, polls status
// at 088047DC until 2, then installs VOL1. VOL2 uses a separate binder.
// 08B38B10 creates a directory binding (type 3, minimum work size 0x30).
inline constexpr U32 bind_cpk = 0x08B37C20, first_return = 0x088047C8;
inline constexpr U32 bind_dir = 0x08B38B10, status = 0x08B38FB8, delay = 0x08B7FCDC;
inline constexpr U32 resume = 0x34; // host-only continuation, outside PSP RAM
inline constexpr const char *layers[] = {"bind", "mod.cpk", "mod1.cpk", "mod2.cpk", "mod3.cpk"};
inline constexpr U32 header = 64; // bind id, status and persistent path
// This HLE profile has no resident guest kernel. Keep its private workspace
// below volatile RAM (08400000), the user image and the SysMem allocator.
inline constexpr U32 base = psprecomp::GuestMemory::kPhysicalBase;
inline constexpr U32 capacity = 0x08400000 - base;
inline constexpr U32 max_polls = 20000; // 500 us per pending result, per layer

struct Plan {
    std::array<U32, std::size(layers)> blocks{}, sizes{};
    U32 size{};
};

inline Plan discover(const hle::IoManager &io, psprecomp::GuestMemory &mem) {
    Plan plan;
    for (unsigned i = 0; i < plan.blocks.size(); ++i) {
        if (capacity - plan.size < header + 256) break;
        auto path = io.resolve(std::string(kModPrefix) + "/" + layers[i]);
        if (!path) continue;
        const auto entry = path->fs->stat(path->path);
        if (!entry || entry->directory != (i == 0)) continue;
        const U32 work = base + plan.size + header;
        const U32 available = capacity - plan.size - header;
        U32 size = 256;
        if (i == 0) {
            const auto entries = path->fs->list(path->path);
            if (!entries || entries->empty()) continue;
        } else {
            const auto file = path->fs->open(path->path);
            if (!file) continue;
            size = cpk::work_bytes(*file, mem.raw_pointer(work, available), available);
            if (!size) continue;
        }
        plan.blocks[i] = work;
        plan.sizes[i] = size;
        plan.size += header + size;
    }
    return plan;
}

// One active guest per launcher, like the native minimap override. A guest
// call can yield to another PSP thread, so never nest Runtime::run here.
struct Startup {
    Plan plan;
    AllegrexContext original;
    Runtime *owner{};
    unsigned layer{}, polls{};
    enum class Phase { Start, Binding, Polling, Sleeping } phase{};
};
inline Startup boot;

inline void advance(Runtime &rt, AllegrexContext &ctx) {
    auto &b = boot;
    auto &mem = rt.memory();
    if (b.layer >= b.plan.blocks.size()) {
        rt.stop("Unexpected mod binding continuation");
        return;
    }
    const U32 work = b.plan.blocks[b.layer];
    const auto poll = [&] {
        ctx.gpr[4] = mem.load32(work - header);
        ctx.gpr[5] = work - header + 4;
        ctx.gpr[31] = resume;
        ctx.pc = status;
        b.phase = Startup::Phase::Polling;
    };
    if (b.phase == Startup::Phase::Sleeping) { poll(); return; }
    if (b.phase == Startup::Phase::Binding) {
        if (ctx.gpr[2] == 0) { poll(); return; }
        rt.event("mod_bind_failed", {{"result", ctx.gpr[2]}}, layers[b.layer]);
        ++b.layer;
    } else if (b.phase == Startup::Phase::Polling) {
        const U32 state = mem.load32(work - header + 4);
        if (ctx.gpr[2] == 0 && state < 2 && ++b.polls >= max_polls) {
            // The guest may still own the work area. Never recycle it or
            // queue more optional requests behind a stalled binder.
            rt.event("mod_bind_timeout", {{"polls", b.polls}}, layers[b.layer]);
            b.layer = b.plan.blocks.size();
        } else if (ctx.gpr[2] == 0 && state < 2) {
            ctx.gpr[4] = 500;
            ctx.gpr[31] = resume;
            ctx.pc = delay;
            b.phase = Startup::Phase::Sleeping;
            return;
        } else {
            rt.event("mod_bind", {{"status", state}, {"result", ctx.gpr[2]}}, layers[b.layer]);
            ++b.layer;
        }
    }
    while (b.layer < b.plan.blocks.size() && !b.plan.blocks[b.layer]) ++b.layer;
    ctx = b.original;
    if (b.layer == b.plan.blocks.size()) {
        rt.unregister_function(resume);
        b = {};
        psprecomp::recomp_unit_0204(rt, ctx);
        return;
    }
    const U32 next = b.plan.blocks[b.layer];
    ctx.gpr[5] = 0;
    ctx.gpr[6] = next - header + 8;
    ctx.gpr[7] = next;
    ctx.gpr[8] = b.plan.sizes[b.layer];
    b.polls = 0;
    ctx.gpr[9] = next - header;
    ctx.gpr[31] = resume;
    ctx.pc = b.layer == 0 ? bind_dir : bind_cpk;
    b.phase = Startup::Phase::Binding;
}

inline void intercept(Runtime &rt, AllegrexContext &ctx) {
    if (ctx.gpr[31] != first_return) {
        psprecomp::recomp_unit_0204(rt, ctx);
        return;
    }
    rt.event("mod_start", {{"binder", ctx.gpr[4]}, {"path", ctx.gpr[6]}, {"work", ctx.gpr[7]},
                           {"size", ctx.gpr[8]}, {"id", ctx.gpr[9]}, {"ra", ctx.gpr[31]}});
    // Restore the generated unit before scheduling extra calls to this same PC.
    rt.register_function(bind_cpk, psprecomp::recomp_unit_0204, "recomp_unit_0204");
    rt.register_function(resume, advance, "mod_resume");
    boot.original = ctx;
    advance(rt, ctx);
}

inline void install(Runtime &rt, KernelState &kernel) {
    // A cold restart can interrupt either the initial hook or a pending poll.
    if (boot.owner == &rt) {
        if (boot.phase == Startup::Phase::Start)
            rt.register_function(bind_cpk, psprecomp::recomp_unit_0204, "recomp_unit_0204");
        else
            rt.unregister_function(resume);
    }
    boot = {};
    auto &mem = rt.memory();
    auto plan = discover(kernel.io(), mem);
    if (!plan.size) return;
    if (!rt.has_function(bind_cpk) || !rt.has_function(bind_dir) || !rt.has_function(status) || !rt.has_function(delay) ||
        rt.has_function(resume) ||
        mem.load32(first_return - 8) != (0x0C000000u | (bind_cpk >> 2)) ||
        mem.load32(bind_dir) != 0x27BDFFE0u)
        throw std::runtime_error("Mod support requires the ULUS-10512 binder and matching AOT code");
    if (plan.size > capacity || !mem.contains(base, plan.size)) throw std::runtime_error("Insufficient guest memory for mods");
    for (unsigned i = 0; i < plan.blocks.size(); ++i) {
        if (!plan.blocks[i]) continue;
        mem.store32(plan.blocks[i] - header, 0);
        mem.store32(plan.blocks[i] - header + 4, 0);
        auto dst = plan.blocks[i] - header + 8;
        const auto path = std::string(kModPrefix) + "/" + layers[i] + (i == 0 ? "/" : "");
        for (char c : path) mem.store8(dst++, c);
        mem.store8(dst, 0);
    }
    boot.owner = &rt;
    boot.plan = plan;
    rt.register_function(bind_cpk, intercept, "mod_start");
}
} // namespace p3p3ds::profile::mods
