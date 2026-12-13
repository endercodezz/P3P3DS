// Guest memory shared by SysMem blocks, thread stacks and loaded modules (#7).
// Expected results: references/pspautotests/tests/sysmem/partition.expected,
// threads/threads/{create,start}.expected; placement rules:
// references/uofw/src/kd/sysmem/memory.c (_allocSysMemory).
#include "p3p3ds/hle/hle_modules.hpp"
#include "p3p3ds/kernel_state.hpp"
#include "p3p3ds/vfs.hpp"
#include "psprecomp/runtime.hpp"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iostream>
#include <map>
#include <random>
#include <string>
#include <vector>

using namespace p3p3ds::hle;

namespace {
int failures = 0;
#define CHECK(x) do { if (!(x)) { std::cerr << __LINE__ << ": " << #x << "\n"; ++failures; } } while (0)

constexpr std::uint32_t kStub = 0x08A00000u, kRet = 0x08A00100u, kName = 0x08900000u, kScratch = 0x08900100u;
constexpr std::uint32_t kBase = SysMemManager::kDefaultUserHeapBase, kEnd = SysMemManager::kDefaultUserHeapEnd;
constexpr std::uint32_t kLow = 0u, kHigh = 1u, kAddr = 2u, kLowAligned = 3u, kHighAligned = 4u;
constexpr std::uint32_t kAllocFailed = 0x800200D9u, kNoMemory = 0x80020190u;

struct Env {
    psprecomp::Runtime rt;
    p3p3ds::KernelState k;
    std::int32_t root{};
    Env() {
        register_all_hle_modules(rt, k);
        k.threads().set_import_stubs({kStub});
        str("test");
        root = k.threads().init_root_thread("root", 0x08804000u, 0x09FFFF00u, 0u);
        rt.cpu().pc = 0x08804000u;
    }
    std::uint32_t str(const std::string &s) {
        for (std::uint32_t i = 0; i <= s.size(); ++i) rt.memory().store8(kName + i, i < s.size() ? static_cast<std::uint8_t>(s[i]) : 0u);
        return kName;
    }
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
    std::uint32_t alloc(std::uint32_t type, std::uint32_t size, std::uint32_t addr = 0u, std::uint32_t partition = 2u) {
        return call("SysMemUserForUser", 0x237DBD4Fu, {partition, kName, type, size, addr});
    }
    std::uint32_t head(std::uint32_t uid) { return call("SysMemUserForUser", 0x9D9A5BA1u, {uid}); }
    std::uint32_t free(std::uint32_t uid) { return call("SysMemUserForUser", 0xB6D61D02u, {uid}); }
    std::uint32_t total_free() { return call("SysMemUserForUser", 0xF919F628u, {}); }
    std::uint32_t max_free() { return call("SysMemUserForUser", 0xA291F107u, {}); }
    std::uint32_t tm(std::uint32_t nid, std::initializer_list<std::uint32_t> args) { return call("ThreadManForUser", nid, args); }
    std::uint32_t thread(std::uint32_t stack_size, std::uint32_t attr = 0u) {
        return tm(0x446D8DE6u, {kName, 0x08810000u, 40u, stack_size, attr, 0u});
    }
    std::uint32_t delete_thread(std::uint32_t uid) { return tm(0x9FA03CD3u, {uid}); }
    std::uint32_t stack(std::uint32_t uid) {
        const auto *t = k.threads().get_thread(static_cast<std::int32_t>(uid));
        return t != nullptr ? t->stack_address : 0u;
    }
};
bool ok(std::uint32_t uid) { return static_cast<std::int32_t>(uid) > 0; }

void blocks_are_placed_and_reused() {
    Env env;
    const auto a = env.alloc(kLow, 0x1000u), b = env.alloc(kLow, 0x1u), c = env.alloc(kLow, 0x1000u);
    CHECK(env.head(a) == kBase && env.head(b) == kBase + 0x1000u);
    CHECK(env.head(c) == kBase + 0x1100u);                           // "Minimum difference: 100"
    const auto h1 = env.alloc(kHigh, 0x1000u), h2 = env.alloc(kHigh, 0x10u);
    CHECK(env.head(h1) == kEnd - 0x1000u && env.head(h2) == kEnd - 0x1100u);
    // A freed block is reused by the first request that fits.
    CHECK(env.free(a) == 0u);
    CHECK(env.head(env.alloc(kLow, 0x1100u)) == kBase + 0x2100u);    // too big for the hole
    const auto again = env.alloc(kLow, 0x800u);
    CHECK(env.head(again) == kBase);
    CHECK(env.free(h1) == 0u);
    CHECK(env.head(env.alloc(kHigh, 0x1000u)) == kEnd - 0x1000u);
    // Neighbouring holes merge: A and B together take a block of both sizes.
    CHECK(env.free(again) == 0u && env.free(b) == 0u);
    CHECK(env.head(env.alloc(kLow, 0x1100u)) == kBase);
    CHECK(env.free(b) == 0x800200CBu && env.head(b) == 0u);
    // Freed memory never runs out.
    for (int i = 0; i < 100; ++i) {
        const auto uid = env.alloc(kLow, 0x00800000u);
        CHECK(ok(uid));
        if (!ok(uid)) break;
        CHECK(env.free(uid) == 0u);
    }
}

void fixed_address_blocks_do_not_overlap() {
    Env env;
    CHECK(env.alloc(kAddr, 0x1000u, kBase - 0x1000u) == kAllocFailed);
    CHECK(env.alloc(kAddr, 0x1000u, kEnd) == kAllocFailed);
    CHECK(env.alloc(kAddr, kEnd - kBase, kBase) == kAllocFailed);     // uOFW: not a whole free range
    const auto top = env.alloc(kAddr, 0x1000u, kEnd - 0x1000u);
    CHECK(env.head(top) == kEnd - 0x1000u && env.free(top) == 0u);
    CHECK(env.alloc(kAddr, 0xFFFFF000u, kBase + 0x2000u) == kAllocFailed); // address + size wraps
    const auto a = env.alloc(kAddr, 0x1000u, kBase + 0x1000u);
    CHECK(env.head(a) == kBase + 0x1000u);
    for (const auto address : {kBase + 0x1000u, kBase + 0x1F00u, kBase + 0x0100u})
        CHECK(env.alloc(kAddr, 0x1000u, address) == kAllocFailed);
    CHECK(env.head(env.alloc(kLow, 0x1000u)) == kBase);              // the hole below
    CHECK(env.head(env.alloc(kLow, 0x1000u)) == kBase + 0x2000u);    // not over the fixed block
    // pspautotests sysmem/partition "Near high": the address must be a multiple of 256.
    for (const auto offset : {0x01u, 0x10u, 0x80u, 0xFFu})
        CHECK(env.alloc(kAddr, 0x100u, kBase + 0x4000u + offset) == kAllocFailed);
    CHECK(env.head(env.alloc(kAddr, 0x100u, kBase + 0x4000u)) == kBase + 0x4000u);
}

void requests_are_validated() {
    Env env;
    for (const auto size : {0u, 0xFFFFFFFFu, 0xFFFFFF01u, 0x80000000u, 0x01800000u})
        for (const auto type : {kLow, kHigh}) CHECK(env.alloc(type, size) == kAllocFailed);
    for (const auto type : {5u, 10u, 0xFFFFFFFFu}) CHECK(env.alloc(type, 0x1000u) == 0x800200D8u);
    for (const auto type : {kLowAligned, kHighAligned}) {
        for (const auto align : {0u, 3u, 7u, 0x60u, 0xFFFFFFFFu}) CHECK(env.alloc(type, 0x1000u, align) == 0x800200E4u);
        for (const auto align : {0x04000000u, 0x80000000u}) CHECK(env.alloc(type, 0x1000u, align) == kAllocFailed);
        for (const auto align : {1u, 0x100u, 0x4000u, 0x100000u}) {
            const auto uid = env.alloc(type, 0x1000u, align);
            CHECK(ok(uid) && env.head(uid) % std::max(align, 0x100u) == 0u);
        }
    }
    for (const auto partition : {0u, 7u, 0xFFFFFFFFu}) CHECK(env.alloc(kLow, 0x100u, 0u, partition) == 0x800200D2u);
    for (const auto partition : {1u, 3u, 4u}) CHECK(env.alloc(kLow, 0x100u, 0u, partition) == 0x800200D6u);
    CHECK(env.call("SysMemUserForUser", 0x237DBD4Fu, {2u, 0u, kLow, 0x100u, 0u}) == 0x80020001u); // NULL name
    env.str(std::string(64u, 'n'));
    CHECK(ok(env.alloc(kLow, 0x100u)));                              // "Long name: OK"
}

void free_sizes_follow_allocations() {
    Env env;
    const auto all = kEnd - kBase;
    CHECK(env.total_free() == all && env.max_free() == all);
    const auto a = env.alloc(kLow, 0x1001u), b = env.alloc(kLow, 0x1000u);
    CHECK(env.total_free() == all - 0x2100u && env.max_free() == all - 0x2100u);
    const auto t = env.thread(0x1000u);
    CHECK(env.max_free() == all - 0x3100u);                          // stacks are in the same partition
    CHECK(env.free(a) == 0u);
    CHECK(env.total_free() == all - 0x2000u && env.max_free() == all - 0x3100u);
    CHECK(env.free(b) == 0u && env.delete_thread(t) == 0u);
    CHECK(env.total_free() == all && env.max_free() == all);
    CHECK(!env.rt.stopped());
}

// The repro of the issue: a heap block up to the end of the partition and a stack.
void heap_and_stacks_do_not_overlap() {
    {
        Env env;
        const auto heap = env.alloc(kLow, kEnd - kBase);
        CHECK(ok(heap));
        CHECK(env.thread(0x4000u) == kNoMemory);
        CHECK(env.free(heap) == 0u);
        CHECK(ok(env.thread(0x4000u)));
    }
    Env env;
    const auto t = env.thread(0x4000u);
    CHECK(env.stack(t) == kEnd - 0x4000u);
    CHECK(env.alloc(kLow, kEnd - kBase) == kAllocFailed);
    CHECK(ok(env.alloc(kLow, kEnd - kBase - 0x4000u)));
    CHECK(env.thread(0x200u) == kNoMemory);
}

void stacks_are_reused() {
    Env env;
    const auto first = env.thread(0x10000u);
    const auto address = env.stack(first);
    CHECK(env.delete_thread(first) == 0u);
    for (int i = 0; i < 1000; ++i) {                                 // 255 before the fix
        const auto uid = env.thread(0x10000u);
        CHECK(ok(uid) && env.stack(uid) == address);
        if (!ok(uid)) break;
        CHECK(env.delete_thread(uid) == 0u);
    }
    // A failed delete keeps the stack: the thread has not finished.
    const auto running = env.thread(0x1000u);
    CHECK(env.tm(0xF475845Du, {running, 0u, 0u}) == 0u);
    CHECK(env.delete_thread(running) == 0x800201A4u);
    const auto other = env.thread(0x1000u);
    CHECK(env.stack(other) + 0x1000u == env.stack(running));
}

// threads/start.expected: "stack allocated low", "stack cleared to something after delete".
void stack_attributes() {
    Env env;
    const auto low = env.thread(0x1000u, 0x00400000u);
    CHECK(env.stack(low) == kBase);
    CHECK(env.delete_thread(low) == 0u);
    for (const auto clear : {false, true}) {
        const auto uid = env.thread(0x1000u, clear ? 0x00200000u : 0u);
        const auto address = env.stack(uid);
        env.rt.memory().store32(address + 0x800u, 0x12345678u);
        CHECK(env.delete_thread(uid) == 0u);
        CHECK(env.rt.memory().load32(address + 0x800u) == (clear ? 0u : 0x12345678u));
        CHECK(env.rt.memory().load32(address + 0x10u) == (clear ? 0u : 0xFFFFFFFFu));
    }
}

// Random blocks and stacks: live ranges never overlap, nothing leaks.
void random_allocations() {
    Env env;
    std::mt19937 rng(7u); // fixed seed: the sequence is the same in every run
    struct Live { std::uint32_t uid, end; bool thread; };
    std::map<std::uint32_t, Live> live; // by address
    std::uint32_t bad = 0;
    for (int step = 0; step < 20000; ++step) {
        if (!live.empty() && (rng() % 100u < 45u || live.size() > 60u)) {
            auto it = std::next(live.begin(), static_cast<std::ptrdiff_t>(rng() % live.size()));
            bad += (it->second.thread ? env.delete_thread(it->second.uid) : env.free(it->second.uid)) != 0u;
            live.erase(it);
            continue;
        }
        const bool thread = rng() % 3u == 0u;
        const std::uint32_t size = 0x200u + rng() % (thread ? 0x10000u : 0x100000u), type = rng() % 5u;
        const std::uint32_t arg = type == kAddr ? kBase + rng() % (kEnd - kBase) : 1u << (rng() % 17u);
        const auto uid = thread ? env.thread(size, rng() % 4u == 0u ? 0x00500000u : 0x00100000u) : env.alloc(type, size, arg);
        if (!ok(uid)) { bad += uid != (thread ? kNoMemory : kAllocFailed); continue; }
        const auto address = thread ? env.stack(uid) : env.head(uid);
        const auto end = address + size;
        const auto next = live.lower_bound(address);
        bad += address < kBase || end > kEnd;
        bad += next != live.end() && next->first < end;
        bad += next != live.begin() && std::prev(next)->second.end > address;
        live[address] = {uid, end, thread};
    }
    CHECK(bad == 0u);
    for (const auto &[address, l] : live) CHECK((l.thread ? env.delete_thread(l.uid) : env.free(l.uid)) == 0u);
    CHECK(env.max_free() == kEnd - kBase);
}

// ---- Modules ----------------------------------------------------------------

// Minimal PSP PRX: code at 0 (module_start), module info at 0x40 and one
// import stub at 0x20. Tables hold absolute addresses for load address kBase,
// so it needs no relocations.
std::vector<std::uint8_t> make_prx(std::uint32_t vaddr = 0u, std::uint32_t memory_size = 0x200u,
                                   std::uint32_t export_base = 0u) {
    constexpr std::uint32_t kImage = 0x100u, kImageSize = 0x200u;
    std::vector<std::uint8_t> f(kImage + kImageSize + 0x200u, 0u);
    auto w16 = [&](std::size_t at, std::uint32_t v) { for (int i = 0; i < 2; ++i) f[at + i] = static_cast<std::uint8_t>(v >> (8 * i)); };
    auto w32 = [&](std::size_t at, std::uint32_t v) { for (int i = 0; i < 4; ++i) f[at + i] = static_cast<std::uint8_t>(v >> (8 * i)); };
    const std::uint32_t sections = kImage + kImageSize, names = sections + 3u * 40u;
    const std::uint8_t ident[] = {0x7F, 'E', 'L', 'F', 1, 1, 1};
    std::copy(std::begin(ident), std::end(ident), f.begin());
    w16(16, 0xFFA0u); w16(18, 8u); w32(20, 1u); w32(24, 0u); w32(28, 52u); w32(32, sections);
    w16(40, 52u); w16(42, 32u); w16(44, 1u); w16(46, 40u); w16(48, 3u); w16(50, 2u);
    w32(52, 1u); w32(56, kImage); w32(60, vaddr); w32(68, kImageSize); w32(72, memory_size); w32(76, 7u); w32(80, 16u); // PT_LOAD
    // Sections: null, module info, names.
    w32(sections + 40u, 1u); w32(sections + 44u, 1u); w32(sections + 52u, 0x40u); w32(sections + 56u, kImage + 0x40u); w32(sections + 60u, 52u);
    w32(sections + 80u, 24u); w32(sections + 84u, 3u); w32(sections + 96u, names); w32(sections + 100u, 40u);
    std::memcpy(f.data() + names + 1u, ".rodata.sceModuleInfo", 22);
    std::memcpy(f.data() + names + 24u, ".shstrtab", 10);
    w32(kImage, 0x03E00008u); // jr $ra
    std::memcpy(f.data() + kImage + 0x44u, "synthetic", 10);
    if (export_base) {
        // Two copies with absolute tables, one named export and no imports.
        w32(kImage + 0x40u + 36u, export_base + 0x80u);
        w32(kImage + 0x40u + 40u, export_base + 0x90u);
        w32(kImage + 0x80u, export_base + 0xA0u);
        f[kImage + 0x88u] = 4;
        w16(kImage + 0x8Au, 1);
        w32(kImage + 0x8Cu, export_base + 0xC0u);
        std::memcpy(f.data() + kImage + 0xA0u, "TestLib", 8);
        w32(kImage + 0xC0u, 123);
        w32(kImage + 0xC4u, export_base + 0x10u);
        return f;
    }
    w32(kImage + 0x40u + 44u, kBase + 0x80u); w32(kImage + 0x40u + 48u, kBase + 0x94u); // import table
    w32(kImage + 0x80u, kBase + 0xA0u); f[kImage + 0x88u] = 5u; w16(kImage + 0x8Au, 1u);
    w32(kImage + 0x8Cu, kBase + 0xC0u); w32(kImage + 0x90u, kBase + 0x20u);
    std::memcpy(f.data() + kImage + 0xA0u, "UtilsForUser", 13);
    w32(kImage + 0xC0u, 0x79D1C3FAu);
    return f;
}

constexpr std::uint32_t kLoadModule = 0x977DE386u, kStartModule = 0x50F0C1ECu;

struct ModuleEnv : Env {
    ModuleEnv() {
        const auto dir = std::filesystem::path(".tmp") / "test_guest_memory";
        std::filesystem::create_directories(dir);
        write(dir / "mod.prx", make_prx());
        write(dir / "huge.prx", make_prx(0x200u, 0xFFFFFFF0u));
        k.io().mount("host0:", std::make_shared<p3p3ds::vfs::HostFileSystem>(dir));
    }
    static void write(const std::filesystem::path &path, const std::vector<std::uint8_t> &bytes) {
        std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    }
    std::uint32_t mm(std::uint32_t nid, std::initializer_list<std::uint32_t> args) { return call("ModuleMgrForUser", nid, args); }
    std::uint32_t load(const char *name) { return mm(kLoadModule, {str(name)}); }
    // module_start returns `status`; gives the result of sceKernelStartModule.
    std::uint32_t start(std::uint32_t uid, std::uint32_t status) {
        mm(kStartModule, {uid, 0u, 0u, kScratch, 0u});
        CHECK(k.threads().current_thread_id() != root && rt.cpu().pc == kBase);
        tm(0xAA73C935u, {status});
        CHECK(k.threads().current_thread_id() == root && rt.cpu().pc == kStub); // retries the call
        return mm(kStartModule, {uid, 0u, 0u, kScratch, 0u});
    }
};

// uOFW _StartModule: a module that does not stay resident is unloaded.
void module_memory_is_returned() {
    for (const auto status : {1u, 0x80000001u}) {
        ModuleEnv env;
        const auto before = env.max_free();
        for (int i = 0; i < 100; ++i) {                              // 256 KiB of stack each time
            const auto uid = env.load("host0:/mod.prx");
            CHECK(ok(uid) && env.k.modules().modules.at(static_cast<std::int32_t>(uid)).base == kBase);
            CHECK(env.rt.has_function(kBase + 0x20u));
            if (!ok(uid)) break;
            CHECK(env.start(uid, status) == (status == 1u ? 0u : status));
            CHECK(env.rt.memory().load32(kScratch) == status);
            CHECK(env.max_free() == before);
            CHECK(!env.rt.has_function(kBase + 0x20u));              // no stale stub in reusable memory
            CHECK(env.mm(kStartModule, {uid, 0u, 0u, 0u, 0u}) == 0x8002012Eu);
            if (failures != 0) return;
        }
        CHECK(!env.rt.stopped());
    }
    ModuleEnv env;
    const auto uid = env.load("host0:/mod.prx");
    const auto loaded = env.max_free();
    CHECK(env.start(uid, 0u) == uid);                                // resident: stays, its stack does not
    CHECK(env.max_free() == loaded && env.rt.has_function(kBase + 0x20u));
}

void failed_module_start_can_be_repeated() {
    ModuleEnv env;
    const auto uid = env.load("host0:/mod.prx");
    const auto loaded = env.max_free();
    const auto threads = env.k.threads().thread_count();
    CHECK(env.mm(kStartModule, {uid, 4u, 0xDEADBEEFu, 0u, 0u}) == 0x800200D3u);
    CHECK(env.k.threads().thread_count() == threads && env.max_free() == loaded);
    CHECK(env.start(uid, 0u) == uid);
}

// #98: module_start ends, another thread deletes SceModmgrStart before the
// caller runs again; the caller still gets the exit status (uOFW _StartModule
// takes it from sceKernelWaitThreadEnd).
void deleted_start_thread_still_reports_status() {
    for (const auto status : {0u, 1u}) {
        ModuleEnv env;
        const auto uid = env.load("host0:/mod.prx");
        const auto loaded = env.max_free();
        env.mm(kStartModule, {uid, 0u, 0u, kScratch, 0u});
        const auto start_thread = env.k.threads().current_thread_id();
        CHECK(start_thread != env.root && env.rt.cpu().pc == kBase);
        env.tm(0xAA73C935u, {status});                               // module_start returns
        CHECK(env.k.threads().current_thread_id() == env.root && env.rt.cpu().pc == kStub);
        CHECK(env.k.threads().delete_thread(start_thread) == 0);    // as another thread would
        const auto result = env.mm(kStartModule, {uid, 0u, 0u, kScratch, 0u});
        CHECK(env.rt.memory().load32(kScratch) == status);
        if (status == 0u) {
            CHECK(result == uid);
            CHECK(env.mm(kStartModule, {uid, 0u, 0u, 0u, 0u}) == 0x80020001u); // already started
            CHECK(env.max_free() == loaded);
        } else {
            CHECK(result == 0u);                                     // NO_RESIDENT: unloaded
            CHECK(env.mm(kStartModule, {uid, 0u, 0u, 0u, 0u}) == 0x8002012Eu);
        }
        CHECK(!env.rt.stopped());
    }
}

// #98: when the start thread cannot be started (argument block larger than its
// stack), uOFW _StartModule keeps SCE_KERNEL_START_SUCCESS: the module counts as
// started, module_start never ran and the thread is gone.
void unstartable_start_thread_counts_as_started() {
    ModuleEnv env;
    const auto uid = env.load("host0:/mod.prx");
    const auto loaded = env.max_free();
    const auto threads = env.k.threads().thread_count();
    env.rt.memory().store32(kScratch, 0xDEADBEEFu);
    CHECK(env.mm(kStartModule, {uid, 0x40000u, 0x08900000u, kScratch, 0u}) == uid);
    CHECK(env.k.threads().current_thread_id() == env.root);
    CHECK(env.rt.memory().load32(kScratch) == 0u);
    CHECK(env.k.threads().thread_count() == threads && env.max_free() == loaded);
    CHECK(env.mm(kStartModule, {uid, 0u, 0u, 0u, 0u}) == 0x80020001u);
    // Bad pointers are refused before the module is looked at, as in uOFW sceKernelStartModule.
    CHECK(env.mm(kStartModule, {0x7777u, 0u, 0u, 0xDEADBEEFu, 0u}) == 0x800200D3u);
}

// #99: _PrologueModule registers a library at start. Loading another
// copy or refusing its start must leave the resident export callable.
void duplicate_library_keeps_first_export() {
    ModuleEnv env;
    constexpr auto stub = kStub + 0x40u;
    env.k.modules().set_host_imports({{"TestLib", 123, stub}});
    const auto dir = std::filesystem::path(".tmp") / "test_guest_memory";
    ModuleEnv::write(dir / "first.prx", make_prx(0, 0x200u, kBase));
    ModuleEnv::write(dir / "second.prx", make_prx(0, 0x200u, kBase + 0x200u));
    const auto first = env.load("host0:/first.prx");
    CHECK(!env.rt.has_function(stub));
    CHECK(env.start(first, 0) == first);
    const auto second = env.load("host0:/second.prx");
    CHECK(env.k.modules().modules.at(second).base == kBase + 0x200u);
    env.rt.run(stub, 1);
    CHECK(env.rt.cpu().pc == kBase + 0x10u);
    env.rt.memory().store32(kScratch, 0xABCDEFu);
    CHECK(env.mm(kStartModule, {second, 0, 0, kScratch, 0}) == 0x80020001u);
    CHECK(env.rt.memory().load32(kScratch) == 0xABCDEFu);
    CHECK(env.k.threads().current_thread_id() == env.root);
    CHECK(!env.k.modules().modules.at(second).started);
    env.rt.run(stub, 1);
    CHECK(env.rt.cpu().pc == kBase + 0x10u);
}

void module_size_does_not_wrap() {
    ModuleEnv env;
    CHECK(env.load("host0:/huge.prx") == kAllocFailed);
    CHECK(env.max_free() == kEnd - kBase);
}
} // namespace

int main() {
    const std::pair<const char *, void (*)()> tests[] = {
        {"blocks_are_placed_and_reused", blocks_are_placed_and_reused},
        {"fixed_address_blocks_do_not_overlap", fixed_address_blocks_do_not_overlap},
        {"requests_are_validated", requests_are_validated},
        {"free_sizes_follow_allocations", free_sizes_follow_allocations},
        {"heap_and_stacks_do_not_overlap", heap_and_stacks_do_not_overlap},
        {"stacks_are_reused", stacks_are_reused},
        {"stack_attributes", stack_attributes},
        {"random_allocations", random_allocations},
        {"module_memory_is_returned", module_memory_is_returned},
        {"failed_module_start_can_be_repeated", failed_module_start_can_be_repeated},
        {"deleted_start_thread_still_reports_status", deleted_start_thread_still_reports_status},
        {"unstartable_start_thread_counts_as_started", unstartable_start_thread_counts_as_started},
        {"duplicate_library_keeps_first_export", duplicate_library_keeps_first_export},
        {"module_size_does_not_wrap", module_size_does_not_wrap},
    };
    std::cout.setstate(std::ios::failbit); // the HLE logs every thread
    int total = 0;
    for (const auto &[name, test] : tests) {
        failures = 0;
        try { test(); } catch (const std::exception &e) { std::cerr << name << ": exception: " << e.what() << "\n"; ++failures; }
        if (failures != 0) std::cerr << name << ": " << failures << " failed\n";
        total += failures;
    }
    std::cout.clear();
    std::cout << "guest memory failures=" << total << "\n";
    return total == 0 ? 0 : 1;
}
