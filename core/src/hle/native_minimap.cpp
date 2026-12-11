// Tartarus minimap with nearest-neighbour texture sampling (user request).
//
// The game's minimap draw callback (profile kMinimapDraw) writes its GE commands
// into the current display list. A wrapper registered at its entry records the
// list's write pointer, makes the routine return to an unused sentinel address,
// and when it returns there rewrites the texture-filter commands (0xC6) written
// in between to nearest (bit 0: minify, bit 8: magnify). Other draws keep the
// game's filter: every 2D draw callback starts with the shared 2D setup, which
// sets the filter again (profile notes).
#include "p3p3ds/hle/native_overrides.hpp"

#include "../../../profiles/p3p/config/native_overrides.hpp"
#include "psprecomp/runtime.hpp"

namespace p3p3ds::hle {
namespace {
namespace nat = p3p3ds::profile::native;
using psprecomp::AllegrexContext;
using psprecomp::Runtime;

// The wrapper needs the AOT body registered at kMinimapDraw, but
// Runtime::lookup_function is private. Names in an explicit instantiation are not
// access-checked ([temp.spec.general]/6), so this reads the member pointer without
// editing recomp/PSPRecomp/include/psprecomp/runtime.hpp (that edit rebuilds every
// AOT unit). Replace with a public accessor at the next full rebuild.
using LookupMember = Runtime::RecompiledFunction (Runtime::*)(std::uint32_t) const noexcept;
LookupMember lookup_member();
template <LookupMember M> struct LookupAccess {
    friend LookupMember lookup_member() { return M; }
};
template struct LookupAccess<&Runtime::lookup_function>;

Runtime::RecompiledFunction g_original = nullptr;
NativeOverrideStats *g_stats = nullptr;
bool g_active = false;          // between entry and the return to the sentinel
std::uint32_t g_return = 0;     // the caller's return address
std::uint32_t g_list_start = 0; // list write pointer at entry

constexpr std::uint32_t kPhysMask = 0x0FFFFFFFu; // drop the uncached/kernel mirror bits

std::uint32_t list_current(Runtime &rt) {
    const std::uint32_t ctx = rt.memory().load32(nat::kGuContext) & kPhysMask;
    if (ctx == 0u || !rt.memory().contains(ctx + nat::kGuListCurrentOffset, 4u)) return 0u;
    return rt.memory().load32(ctx + nat::kGuListCurrentOffset) & kPhysMask;
}

// GE command 0xC6 (TFLT): min filter in bits 0-2 (bit 0 = linear), mag in bit 8 (1 = linear);
// kMinimapTfltMarker tells the 3DS renderer the draw belongs to the minimap.
bool make_nearest(psprecomp::GuestMemory &mem, std::uint32_t a, std::uint32_t w) {
    if ((w >> 24) != 0xC6u) return false;
    // Nearest (user choice, 2026-12-02: sharp over the room tiles' outlines, which
    // nearest skips where the game shrinks the 20-texel tiles to 14 pixels).
    const std::uint32_t nearest = (w & ~0x101u) | nat::kMinimapTfltMarker;
    if (nearest == w) return false;
    mem.store32(a, nearest);
    ++g_stats->minimap_rewrites;
    return true;
}

// Jump/call target as the GE computes it (GeState::relative, core/include/p3p3ds/hle/ge.hpp).
struct Addressing {
    std::uint32_t base = 0u, offset = 0u;
    // BASE, OFFSET ADDR, ORIGIN; false for other commands
    bool update(std::uint32_t a, std::uint32_t w) {
        switch (w >> 24) {
        case 0x10: base = (w & 0x000F0000u) << 8; return true;
        case 0x13: offset = (w & 0x00FFFFFFu) << 8; return true;
        case 0x14: offset = a; return true;
        default: return false;
        }
    }
    std::uint32_t target(std::uint32_t w) const { return ((base | (w & 0x00FFFFFFu)) + offset) & kPhysMask & ~3u; }
};

// A list called from the minimap's commands (the game's per-texture state lists):
// rewrites its filter commands up to its RET; nested jumps and calls end the walk.
void rewrite_called(psprecomp::GuestMemory &mem, std::uint32_t at, Addressing addr) {
    for (std::uint32_t n = 0; n < 512u; ++n, at += 4u) {
        if (!mem.contains(at, 4u)) break;
        const std::uint32_t w = mem.load32(at);
        const std::uint32_t cmd = w >> 24;
        if (cmd == 0x0Bu) return; // RET
        if (cmd == 0x08u || cmd == 0x0Au || cmd == 0x0Cu || cmd == 0x0Fu) break;
        if (!addr.update(at, w)) make_nearest(mem, at, w);
    }
    ++g_stats->minimap_skipped;
}

// Walks the GE commands in [begin, end): follows sceGuGetMemory-style jumps
// (BASE + JUMP over inline data) and calls; stops at anything it cannot follow.
void rewrite_filters(Runtime &rt, std::uint32_t begin, std::uint32_t end) {
    auto &mem = rt.memory();
    if (begin == 0u || end <= begin || end - begin > 0x40000u || !mem.contains(begin, end - begin)) {
        ++g_stats->minimap_skipped;
        return;
    }
    Addressing addr;
    for (std::uint32_t a = begin; a < end;) {
        const std::uint32_t w = mem.load32(a);
        switch (w >> 24) {
        case 0x08: { // JUMP
            const std::uint32_t target = addr.target(w);
            if (target <= a || target > end) { ++g_stats->minimap_skipped; return; }
            a = target;
            continue;
        }
        case 0x0A: // CALL
            rewrite_called(mem, addr.target(w), addr);
            break;
        case 0x0B: case 0x0C: case 0x0F: // RET, END, FINISH: not part of a draw callback
            ++g_stats->minimap_skipped;
            return;
        default:
            if (!addr.update(a, w)) make_nearest(mem, a, w);
            break;
        }
        a += 4u;
    }
}

void minimap_entry(Runtime &rt, AllegrexContext &ctx) {
    ++g_stats->minimap_calls;
    if (!g_active) {
        g_active = true;
        g_return = ctx.gpr[31];
        g_list_start = list_current(rt);
        ctx.gpr[31] = nat::kMinimapReturnSentinel;
    }
    g_original(rt, ctx); // ctx.pc == kMinimapDraw; the dispatcher continues from where it stops
    ctx.gpr[0] = 0u;
}

void minimap_return(Runtime &rt, AllegrexContext &ctx) {
    if (!g_active) {
        rt.stop("minimap return sentinel reached without a pending call");
        return;
    }
    g_active = false;
    rewrite_filters(rt, g_list_start, list_current(rt));
    ctx.pc = g_return;
}

} // namespace

void register_minimap_nearest(Runtime &rt, NativeOverrideStats &stats) {
    g_stats = &stats;
    g_active = false;
    stats.minimap_enabled = false;
    for (const auto &g : nat::kMinimapGuard)
        if (!rt.memory().contains(g.address, 4u) || rt.memory().load32(g.address) != g.word) return;
    g_original = (rt.*lookup_member())(nat::kMinimapDraw);
    if (g_original == nullptr || rt.has_function(nat::kMinimapReturnSentinel)) return;
    rt.register_function(nat::kMinimapReturnSentinel, &minimap_return, "minimap_nearest_return");
    rt.register_function(nat::kMinimapDraw, &minimap_entry, "minimap_nearest");
    stats.minimap_enabled = true;
}

} // namespace p3p3ds::hle
