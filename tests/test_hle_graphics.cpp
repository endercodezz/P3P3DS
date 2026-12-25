#include "p3p3ds/kernel_state.hpp"
#include "p3p3ds/hle/hle_modules.hpp"
#include "p3p3ds/ge/async_renderer.hpp"
#include "p3p3ds/profile.hpp"
#include "psprecomp/runtime.hpp"
#include "psprecomp/elf32.hpp"
#include <array>
#include <bit>
#include <filesystem>
#include <iostream>
#include <memory>
#include <span>
#include <string>
#include <thread>
#include <vector>
#include <cmath>
static int failures;
#define CHECK(x) do { if(!(x)) {std::cerr << __LINE__ << ": " << #x << "\n"; ++failures;} } while(0)
using namespace p3p3ds::hle;

static void write_ge_list(psprecomp::GuestMemory &memory, std::uint32_t address,
                          std::span<const std::uint32_t> words) {
    for (const auto word : words) {
        memory.store32(address, word);
        address += 4;
    }
}

static void check_ge_matrix_registers() {
    psprecomp::Runtime runtime;
    GeManager ge;
    const auto &regs = ge.registers();
    struct Matrix {
        std::uint32_t index_op, data_op, dirty_bit;
        std::span<const float> values;
    };
    const Matrix matrices[] = {
        {0x2Au, 0x2Bu, 7u, regs.bone},
        {0x3Au, 0x3Bu, 8u, regs.world},
        {0x3Cu, 0x3Du, 9u, regs.view},
        {0x3Eu, 0x3Fu, 10u, regs.proj},
        {0x40u, 0x41u, 11u, regs.tgen},
    };
    constexpr std::uint32_t start = 0x08800000u;
    constexpr std::uint32_t negative_zero = 0x800000u, nan_payload = 0x7F8123u;
    constexpr std::uint32_t out_of_range = 0x400000u;
    for (unsigned i = 0; i < std::size(matrices); ++i) {
        const auto &matrix = matrices[i];
        const auto first = static_cast<std::uint32_t>(matrix.values.size() - 3);
        const auto data = matrix.data_op << 24;
        const std::array words{
            (matrix.index_op << 24) | first,
            data | negative_zero, data | nan_payload, data | nan_payload,
            data | out_of_range,
            0x0F001234u, 0x0C000000u,
        };
        regs.reg_dirty = {};
        regs.matrix_dirty = 0u;
        const auto version_before = regs.state_version;
        write_ge_list(runtime.memory(), start, words);
        const auto id = ge.enqueue_list(runtime, start, 0, -1, 0);
        const auto *list = ge.find(id);
        CHECK(list != nullptr);
        if (list == nullptr) return;
        CHECK(list->status == GeStatus::Completed);
        CHECK(list->commands == words.size());
        CHECK(list->completions == 1u);
        CHECK(list->finish_token == 0x1234u);
        CHECK(ge.state().matrix_index[i] == matrix.values.size() + 1);
        CHECK(ge.state().registers[matrix.data_op] == out_of_range);
        CHECK(regs.reg[matrix.data_op] == out_of_range);
        CHECK(regs.state_version == version_before + 4u); // index and three changed elements
        CHECK(regs.matrix_dirty == (1u << matrix.dirty_bit));
        CHECK((regs.reg_dirty[matrix.data_op >> 5] & (1u << (matrix.data_op & 31u))) != 0u);
        CHECK(std::bit_cast<std::uint32_t>(matrix.values[first - 1]) == 0u);
        CHECK(std::bit_cast<std::uint32_t>(matrix.values[first]) == (negative_zero << 8));
        CHECK(std::bit_cast<std::uint32_t>(matrix.values[first + 1]) == (nan_payload << 8));
        CHECK(std::bit_cast<std::uint32_t>(matrix.values[first + 2]) == (nan_payload << 8));

        const auto version_after = regs.state_version;
        regs.reg_dirty = {};
        regs.matrix_dirty = 0u;
        ge.enqueue_list(runtime, start, 0, -1, 0);
        CHECK(regs.state_version == version_after);
        CHECK(regs.matrix_dirty == 0u);
    }
    CHECK(!runtime.stopped());
}

static void check_ge_matrix_stall_and_window() {
    psprecomp::Runtime runtime;
    GeManager ge;
    constexpr std::uint32_t start = 0x08800000u;
    constexpr std::uint32_t stall = start + 12u;
    constexpr std::uint32_t matrix_words = 264u;
    std::array<std::uint32_t, 1 + matrix_words + 4> words{};
    words[0] = 0x3E000000u; // projection index
    for (std::uint32_t i = 0; i < matrix_words; ++i) words[i + 1] = 0x3F3F8000u + i;
    words[1 + matrix_words] = 0x40000000u; // texture generator index
    words[2 + matrix_words] = 0x41400000u;
    words[3 + matrix_words] = 0x0F005678u;
    words[4 + matrix_words] = 0x0C000000u;
    write_ge_list(runtime.memory(), start, words);

    const auto previous_commands = p3p3ds::host_profile().ge_commands;
    const auto id = ge.enqueue_list(runtime, start, stall, -1, 0);
    const auto *list = ge.find(id);
    CHECK(list != nullptr);
    if (list == nullptr) return;
    CHECK(list->status == GeStatus::Stalled);
    CHECK(list->commands == 3u);
    CHECK(list->pc == stall);
    CHECK(list->previous == 0x3Fu);
    CHECK(ge.state().matrix_index[3] == 2u);
    CHECK(std::bit_cast<std::uint32_t>(ge.registers().proj[2]) == 0u);

    // Modify the first pending matrix word while the list is stalled. The
    // resumed run crosses a 1 KiB read window before FINISH and END.
    runtime.memory().store32(stall, 0x3F404000u);
    CHECK(ge.update_stall(runtime, id, 0) == 0);
    CHECK(!runtime.stopped());
    CHECK(list->status == GeStatus::Completed);
    CHECK(list->commands == words.size());
    CHECK(p3p3ds::host_profile().ge_commands - previous_commands == words.size());
    CHECK(list->pc == start + words.size() * 4u);
    CHECK(list->previous == 0x0Fu);
    CHECK(list->finish_token == 0x5678u);
    CHECK(list->completions == 1u);
    CHECK(ge.state().matrix_index[3] == matrix_words);
    CHECK(ge.registers().reg[0x3F] == (words[matrix_words] & 0xFFFFFFu));
    CHECK(std::bit_cast<std::uint32_t>(ge.registers().proj[2]) == 0x40400000u);
    CHECK(ge.registers().tgen[0] == 2.0f);
}

static void check_ge_matrix_mirror_boundary() {
    psprecomp::Runtime runtime;
    GeManager ge;
    // An aligned command straddles no backing store, but a window that
    // starts here cannot span the EDRAM mirror boundary.
    constexpr std::uint32_t start = GeManager::kEdramBase + GeManager::kEdramSize - 8u;
    constexpr std::array words{
        0x3A000000u, 0x3B3F8000u, 0x3B400000u, 0x3B404000u,
        0x0F00ABCDu, 0x0C000000u,
    };
    write_ge_list(runtime.memory(), start, words);
    const auto id = ge.enqueue_list(runtime, start, 0, -1, 0);
    const auto *list = ge.find(id);
    CHECK(list != nullptr);
    if (list == nullptr) return;
    CHECK(!runtime.stopped());
    CHECK(list->status == GeStatus::Completed);
    CHECK(list->commands == words.size());
    CHECK(list->finish_token == 0xABCDu);
    CHECK(ge.state().matrix_index[1] == 3u);
    CHECK(ge.registers().world[0] == 1.0f);
    CHECK(ge.registers().world[1] == 2.0f);
    CHECK(ge.registers().world[2] == 3.0f);
}

static void check_ge_matrix_command_budget() {
    psprecomp::Runtime runtime;
    GeManager ge;
    constexpr std::uint32_t start = 0x08800000u;
    constexpr std::array words{
        0x10080000u, // BASE: 0x08000000
        0x3E000000u, 0x3F3F8000u, 0x3F400000u, 0x3F404000u, 0x3F408000u,
        0x08800004u, // JUMP: the projection index command
    };
    write_ge_list(runtime.memory(), start, words);
    const auto previous_commands = p3p3ds::host_profile().ge_commands;
    const auto id = ge.enqueue_list(runtime, start, 0, -1, 0);
    const auto *list = ge.find(id);
    CHECK(list != nullptr);
    if (list == nullptr) return;
    constexpr std::uint64_t budget = 4u << 20;
    CHECK(runtime.stopped());
    CHECK(runtime.stop_reason() == "GE command budget exceeded");
    CHECK(list->commands == budget);
    CHECK(p3p3ds::host_profile().ge_commands - previous_commands == budget);
    // One BASE followed by six-command loops leaves the third matrix data
    // word unprocessed when the budget expires.
    CHECK(list->pc == start + 16u);
    CHECK(list->previous == 0x3Fu);
    CHECK(list->completions == 0u);
    CHECK(ge.state().matrix_index[3] == 2u);
    CHECK(ge.registers().reg[0x3F] == 0x400000u);
}

static void check_ge_transfer_stop() {
    namespace ge = p3p3ds::ge;
    struct StopOnTransfer final : ge::GeRenderer {
        explicit StopOnTransfer(psprecomp::Runtime &runtime) : runtime(runtime) {}
        void draw(psprecomp::GuestMemory &, const ge::GeRegisters &, ge::Prim,
                  std::uint32_t, std::uint32_t, std::uint32_t) override {}
        void transfer(psprecomp::GuestMemory &, const ge::GeRegisters &) override {
            runtime.stop("transfer interrupted");
        }
        const ge::DrawStats &stats() const override { return draw_stats; }
        psprecomp::Runtime &runtime;
        ge::DrawStats draw_stats;
    };
    psprecomp::Runtime runtime;
    GeManager manager;
    manager.set_renderer(std::make_unique<StopOnTransfer>(runtime));
    constexpr std::uint32_t start = 0x08800000u;
    constexpr std::array words{0xEA000000u, 0x3F400000u, 0x0F000000u, 0x0C000000u};
    write_ge_list(runtime.memory(), start, words);
    const auto id = manager.enqueue_list(runtime, start, 0, -1, 0);
    CHECK(runtime.stop_reason() == "transfer interrupted");
    CHECK(manager.find(id)->pc == start + 4u);
    CHECK(manager.find(id)->commands == 1u);
    CHECK(manager.state().matrix_index[3] == 0u);
}

namespace {
// Records what list processing asks the renderer to do.
struct DrawLog final : p3p3ds::ge::GeRenderer {
    std::vector<std::uint32_t> log;
    p3p3ds::ge::DrawStats empty{};
    void draw(psprecomp::GuestMemory &, const p3p3ds::ge::GeRegisters &regs, p3p3ds::ge::Prim prim, std::uint32_t count,
              std::uint32_t vertex, std::uint32_t index) override {
        for (const std::uint32_t v : {static_cast<std::uint32_t>(prim), count, vertex, index, regs.reg[0x21],
                                      std::bit_cast<std::uint32_t>(regs.world[0])})
            log.push_back(v);
    }
    void transfer(psprecomp::GuestMemory &, const p3p3ds::ge::GeRegisters &) override { log.push_back(0xEAu); }
    const p3p3ds::ge::DrawStats &stats() const override { return empty; }
};
} // namespace

// P3P3DS: lists processed on the renderer's thread (enable_worker) give the
// same draws, states and statuses; the finish callback runs on the game's
// thread when it next enters the GE, not inside sceGeListEnQueue.
static void check_ge_worker() {
    constexpr std::uint32_t first = 0x08800000u, second = 0x08800200u, callback = 0x08800300u;
    const std::array words{
        0x01000000u | 0x880100u, 0x21000001u, 0x3A000000u, 0x3B3F8000u, 0x04030003u,
        0x21000000u, 0x04030006u, 0xEA000001u, 0x0F000007u, 0x0C000000u,
    };
    std::vector<std::uint32_t> expected;
    for (const bool threaded : {false, true}) {
        std::thread worker; // outlives ge, whose renderer joins it
        psprecomp::Runtime runtime;
        GeManager ge;
        auto recorder = std::make_unique<DrawLog>();
        DrawLog *log = recorder.get();
        p3p3ds::ge::WorkerHooks hooks;
        if (threaded) {
            hooks.start = [&worker](void (*entry)(void *), void *arg) { worker = std::thread(entry, arg); return true; };
            hooks.join = [&worker] { worker.join(); };
            hooks.pause = [] { std::this_thread::yield(); };
        }
        auto async = std::make_unique<p3p3ds::ge::AsyncRenderer>(std::move(recorder), 0, std::move(hooks));
        auto *renderer = async.get();
        ge.set_renderer(std::move(async));
        ge.enable_worker(*renderer);
        write_ge_list(runtime.memory(), first, words);
        write_ge_list(runtime.memory(), second, words);
        write_ge_list(runtime.memory(), callback, std::array<std::uint32_t, 4>{0, 0, 0, 0});
        const auto a = ge.enqueue_list(runtime, first, 0, -1, 0);
        const auto b = ge.enqueue_list(runtime, second, second, -1, 0); // stalled at its start
        CHECK(ge.sync(runtime, b, 1) == static_cast<std::int32_t>(GeStatus::Stalled));
        CHECK(ge.update_stall(runtime, b, 0) == 0);
        CHECK(ge.sync(runtime, a, 0) == 0);
        CHECK(ge.sync(runtime, 0, 0, true) == 0);
        CHECK(!runtime.stopped());
        CHECK(ge.find(a)->completions == 1u);
        CHECK(ge.find(b)->completions == 1u);
        CHECK(ge.find(b)->commands == words.size());
        if (!threaded) expected = log->log;
        CHECK(log->log == expected);
        CHECK(!expected.empty());
        // A callback whose code is not recompiled stops the run when delivered.
        runtime.memory().store32(callback + 8u, 0x08800400u);
        const auto cb = ge.set_callback(runtime.memory(), callback);
        ge.enqueue_list(runtime, first, 0, cb, 0);
        CHECK(runtime.stopped() == !threaded);
        if (threaded) ge.sync(runtime, 0, 0, true);
        CHECK(runtime.stop_reason().find("pc=0x08800400 entry=0x08800400 list=") != std::string::npos);
    }
}

static void check_ge_primitive_advances() {
    psprecomp::Runtime runtime;
    GeManager ge;
    ge.skip_rasterization = true;
    constexpr std::uint32_t list = 0x08800000u;
    constexpr std::array words{
        0x01001000u, 0x02002000u,
        0x12000080u, 0x04030002u, 0x04030003u, // 8-bit XYZ, repeated VTYPE
        0x12000180u, 0x04030002u,              // float XYZ
        0x12000800u, 0x04030003u,              // 8-bit indices
        0x12001000u, 0x04030003u,              // 16-bit indices
        0x12001800u, 0x04030002u,              // existing index-format 3 behavior
        0x12000080u, 0x04030001u,
        0x0F000000u, 0x0C000000u,
    };
    write_ge_list(runtime.memory(), list, words);
    CHECK(ge.enqueue_list(runtime, list, 0, -1, 0) > 0);
    CHECK(ge.state().vertex == 0x102Au);
    CHECK(ge.state().index == 0x200Du);

    constexpr auto next = list + 0x100u;
    constexpr std::array continued{0x04030004u, 0x04030002u, 0x0F000000u, 0x0C000000u};
    write_ge_list(runtime.memory(), next, continued);
    const auto id = ge.enqueue_list(runtime, next, next + 4u, -1, 0);
    CHECK(id > 0);
    CHECK(ge.state().vertex == 0x1036u);
    CHECK(ge.update_stall(runtime, id, 0) == 0);
    CHECK(ge.state().vertex == 0x103Cu);
    CHECK(ge.state().index == 0x200Du);
    CHECK(!runtime.stopped());
}

// #150: display lists on the GE worker. The same lists, run in the GE call or
// on a worker thread, give the same draws (with the registers, matrices and
// CLUT each one saw), the same finish callbacks in the same order, the same
// list states and the same stop; on the worker the callbacks and the stop
// arrive at the next GE call, here sceGeDrawSync.
namespace {
struct GeRecorder final : p3p3ds::ge::GeRenderer {
    std::vector<std::uint64_t> log;
    p3p3ds::ge::DrawStats s;
    void note(const p3p3ds::ge::GeRegisters &r, std::uint64_t what) {
        std::uint64_t h=0xCBF29CE484222325ull^what;
        auto mix=[&h](const void *p,std::size_t n){ const auto *b=static_cast<const std::uint8_t *>(p); for(std::size_t i=0;i<n;++i) h=(h^b[i])*0x100000001B3ull; };
        mix(r.reg.data(),sizeof r.reg); mix(r.bone.data(),sizeof r.bone); mix(r.world.data(),sizeof r.world);
        mix(r.view.data(),sizeof r.view); mix(r.proj.data(),sizeof r.proj); mix(r.clut.data(),sizeof r.clut);
        log.push_back(h);
    }
    void draw(psprecomp::GuestMemory &,const p3p3ds::ge::GeRegisters &r,p3p3ds::ge::Prim p,std::uint32_t c,std::uint32_t v,std::uint32_t i) override {
        note(r,(static_cast<std::uint64_t>(p)<<56)^(static_cast<std::uint64_t>(c)<<32)^v^(static_cast<std::uint64_t>(i)<<8));
    }
    void transfer(psprecomp::GuestMemory &,const p3p3ds::ge::GeRegisters &r) override { note(r,0x7777u); }
    void sync() override { log.push_back(0x5555u); }
    const p3p3ds::ge::DrawStats &stats() const override { return s; }
};
// state_version of each draw (#158).
struct VersionRecorder final : p3p3ds::ge::GeRenderer {
    std::vector<std::uint64_t> versions;
    p3p3ds::ge::DrawStats s;
    void draw(psprecomp::GuestMemory &,const p3p3ds::ge::GeRegisters &r,p3p3ds::ge::Prim,std::uint32_t,std::uint32_t,std::uint32_t) override { versions.push_back(r.state_version); }
    void transfer(psprecomp::GuestMemory &,const p3p3ds::ge::GeRegisters &) override {}
    void sync() override {}
    const p3p3ds::ge::DrawStats &stats() const override { return s; }
};
std::vector<std::uint32_t> g_finish_log; // (token, end pc) of each finish callback
void finish_handler(psprecomp::Runtime &, psprecomp::AllegrexContext &c) {
    g_finish_log.push_back(c.gpr[4]); g_finish_log.push_back(c.gpr[6]); c.pc=c.gpr[31];
}
void signal_handler(psprecomp::Runtime &, psprecomp::AllegrexContext &c) {
    CHECK(c.gpr[5]==0x4321u);
    g_finish_log.push_back(0x51600000u|c.gpr[4]); g_finish_log.push_back(c.gpr[6]); c.pc=c.gpr[31];
}
// #283: a handler that writes its stack and enqueues a second list, whose handler runs inside it.
GeManager *g_nested_ge; int g_nested_depth, g_nested_runs;
void nesting_handler(psprecomp::Runtime &r, psprecomp::AllegrexContext &c) {
    ++g_nested_runs;
    const std::uint32_t value=0xB0000000u+static_cast<std::uint32_t>(g_nested_depth);
    r.memory().store32(0x09FFEF00u,value);
    if(g_nested_depth==0) {
        ++g_nested_depth;
        g_nested_ge->enqueue_list(r,0x08811000u,0,0,0);
        CHECK(g_nested_ge->sync(r,0,0,true)==0);
        CHECK(r.memory().load32(0x09FFEF00u)==value); // the inner handler gave the outer one its stack back
    }
    c.pc=c.gpr[31];
}
void ge_callback_lifetime(bool on_worker) {
    std::thread worker;
    psprecomp::Runtime r; GeManager g; auto &m=r.memory();
    if(on_worker) {
        p3p3ds::ge::WorkerHooks hooks;
        hooks.start=[&worker](void (*entry)(void *),void *arg){ worker=std::thread(entry,arg); return true; };
        hooks.join=[&worker]{ if(worker.joinable()) worker.join(); };
        hooks.pause=[]{ std::this_thread::yield(); };
        auto async=std::make_unique<p3p3ds::ge::AsyncRenderer>(std::make_unique<VersionRecorder>(),0,std::move(hooks));
        CHECK(async->threaded());
        g.run_lists_on(async.get());
        g.set_renderer(std::move(async));
    }
    g_nested_ge=&g; g_nested_depth=0; g_nested_runs=0;
    r.register_function(0x08900000u,&nesting_handler,"nesting_handler");
    m.store32(0x08880008u,0x08900000u);
    const int cb=g.set_callback(m,0x08880000u); CHECK(cb==0);
    for(const auto at:{0x08810000u,0x08811000u}) { m.store32(at,0x0F000001u); m.store32(at+4,0x0C000000u); }
    m.store32(0x09FFEF00u,0xAAAAAAAAu); // guest data under the handlers' stack
    g.enqueue_list(r,0x08810000u,0,cb,0);
    CHECK(g.sync(r,0,0,true)==0);
    CHECK(g_nested_runs==2); CHECK(!r.stopped());
    CHECK(m.load32(0x09FFEF00u)==0xAAAAAAAAu);
    // The callback goes away while its list is stalled: the list still completes, without a call.
    const int id=g.enqueue_list(r,0x08810000u,0x08810000u,cb,0);
    CHECK(g.unset_callback(cb)==0);
    CHECK(g.update_stall(r,id,0)==0);
    CHECK(g.sync(r,0,0,true)==0);
    CHECK(g.find(id)->status==GeStatus::Completed); CHECK(g_nested_runs==2); CHECK(!r.stopped());
}
struct ListRun { std::vector<std::uint64_t> draws; std::vector<std::uint32_t> finishes, outcome; std::string stop; };
ListRun run_lists(bool on_worker) {
    std::thread worker; // outlives g, whose AsyncRenderer joins it
    psprecomp::Runtime r; GeManager g; auto &m=r.memory();
    g_finish_log.clear();
    auto recorder=std::make_unique<GeRecorder>(); GeRecorder *rec=recorder.get();
    if(on_worker) {
        p3p3ds::ge::WorkerHooks hooks;
        hooks.start=[&worker](void (*entry)(void *),void *arg){ worker=std::thread(entry,arg); return true; };
        hooks.join=[&worker]{ if(worker.joinable()) worker.join(); };
        hooks.pause=[]{ std::this_thread::yield(); };
        auto async=std::make_unique<p3p3ds::ge::AsyncRenderer>(std::move(recorder),0,std::move(hooks));
        CHECK(async->threaded());
        g.run_lists_on(async.get());
        g.set_renderer(std::move(async));
    } else {
        g.set_renderer(std::move(recorder));
    }
    r.register_function(0x08900000u,&finish_handler,"finish_handler");
    // libgu-style callback block: signal, signal arg, finish, finish arg.
    r.register_function(0x08900100u,&signal_handler,"signal_handler");
    m.store32(0x08880000u,0x08900100u); m.store32(0x08880004u,0x4321u); m.store32(0x08880008u,0x08900000u); m.store32(0x0888000Cu,0x1234u);
    const int cb=g.set_callback(m,0x08880000u); CHECK(cb==0);
    auto put=[&m](std::uint32_t at,std::initializer_list<std::uint32_t> words){ for(auto w:words){ m.store32(at,w); at+=4; } };
    // A: base, vertex type and address, world and bone matrices, CLUT, a call into B's subroutine, FINISH.
    put(0x08810000u,{0x10080000u,0x1200019Cu,0x01820000u,0x3A000000u,0x3B3F8000u,0x3B000000u,0x3B000000u,0x3B000000u,
                     0x3B3F8000u,0x3B000000u,0x3B000000u,0x3B000000u,0x3B3F8000u,0x3B400000u,0x3B410000u,0x3B420000u,
                     0x2A000000u,0x2B3F0000u,0x2B3E8000u,0xB0870000u,0xB1080000u,0xC4000002u,0x04030006u,
                     0x0A811000u,0x04040003u,0x0F000007u,0x0C000000u});
    put(0x08870000u,{0x11223344u,0x55667788u,0x99AABBCCu,0xDDEEFF00u,0x01020304u,0x05060708u,0x090A0B0Cu,0x0D0E0F10u,
                     0x11121314u,0x15161718u,0x191A1B1Cu,0x1D1E1F20u,0x21222324u,0x25262728u,0x292A2B2Cu,0x2D2E2F30u});
    put(0x08811000u,{0x21000001u,0x22000001u,0x04060004u,0x0B000000u});
    // C: built in two steps behind a stall address.
    put(0x08813000u,{0x1200011Cu,0x01830000u,0x04030003u,0x3C000000u,0x3D3F8000u,0x04040006u,0x0F000009u,0x0C000000u});
    // S: SIGNAL suspend, a draw, SIGNAL continue, FINISH.
    put(0x08815000u,{0x10080000u,0x1200019Cu,0x01820000u,0x0E010011u,0x0C000000u,0x04030003u,0x0E020022u,0x0C000000u,
                     0x0F000044u,0x0C000000u});
    // D: RET with an empty call stack stops the run.
    put(0x08814000u,{0x0B000000u});
    ListRun out;
    auto status=[&](int id){ const auto *l=g.find(id); out.outcome.push_back(l?static_cast<std::uint32_t>(l->status):99u);
                             out.outcome.push_back(l?static_cast<std::uint32_t>(l->commands):0u); };
    const int a=g.enqueue_list(r,0x08810000u,0,cb,0);
    m.store32(0x08860000u,0xABCDu); // the game goes on meanwhile (away from the list)
    CHECK(g.sync(r,0,0,true)==0);
    out.outcome.push_back(static_cast<std::uint32_t>(g_finish_log.size())); // the callback ran before DrawSync returned
    status(a);
    const int b=g.enqueue_list(r,0x08810000u,0,cb,0);
    const int c=g.enqueue_list(r,0x08813000u,0x08813014u,cb,0); // stalls at its 6th word
    CHECK(g.sync(r,c,1)==3);
    status(b); status(c);
    CHECK(g.update_stall(r,c,0x08813040u)==0);
    CHECK(g.sync(r,0,0,true)==0);
    status(c);
    g.settle(r); out.outcome.push_back(g.registers().reg[0x22]); // sceGeGetCmd reads after the lists ran
    const auto before=g_finish_log.size();
    const int s=g.enqueue_list(r,0x08815000u,0,cb,0);
    CHECK(g.sync(r,0,0,true)==0);
    status(s);
    CHECK(std::vector<std::uint32_t>(g_finish_log.begin()+static_cast<std::ptrdiff_t>(before),g_finish_log.end())==
          (std::vector<std::uint32_t>{0x51600011u,0x08815014u,0x51600022u,0x08815020u,0x44u,0x08815028u}));
    g_finish_log.resize(before);
    const int d=g.enqueue_list(r,0x08814000u,0,cb,0);
    g.sync(r,0,1,true);
    status(d);
    out.draws=rec->log; out.finishes=g_finish_log; out.stop=r.stopped()?r.stop_reason():"";
    return out;
}
} // namespace
int main() {
    check_ge_primitive_advances();
    check_ge_worker();
    check_ge_matrix_registers();
    check_ge_matrix_stall_and_window();
    check_ge_matrix_mirror_boundary();
    check_ge_matrix_command_budget();
    check_ge_transfer_stop();
    {
        psprecomp::Runtime r; p3p3ds::KernelState k; register_all_hle_modules(r,k); auto &c=r.cpu(); auto &m=r.memory();
        m.store32(0x08800000,0x12345678); c.gpr[4]=0x08800010; c.gpr[5]=0x08800000; c.gpr[6]=4;
        r.invoke_import("Kernel_Library",0x1839852A,c);
        CHECK(m.load32(0x08800010)==0x12345678); CHECK(c.gpr[2]==0x08800010);
        c.gpr[4]=0;c.gpr[5]=480;c.gpr[6]=272;r.invoke_import("sceDisplay",0x0E20F177,c);
        c.gpr[4]=0x04088000;c.gpr[5]=512;c.gpr[6]=3;c.gpr[7]=1;r.invoke_import("sceDisplay",0x289D82FE,c);
        c.gpr[4]=0x08800020;c.gpr[5]=0x08800024;c.gpr[6]=0x08800028;c.gpr[7]=1;
        r.invoke_import("sceDisplay",0xEEDA2E54,c);
        CHECK(m.load32(0x08800020)==0x04088000); CHECK(m.load32(0x08800024)==512); CHECK(m.load32(0x08800028)==3);
        // Wait APIs take no pointers; poisoned argument registers must not be dereferenced.
        // They block the current thread until the next virtual vblank; with a
        // single thread the clock advances to that deadline immediately.
        k.threads().init_root_thread("root",0x08804000u,0x09FFFF00u,0u);
        c.gpr[31]=0x08804100u;
        c.gpr[4]=c.gpr[5]=c.gpr[6]=0xDEADBEEF;
        for(auto nid:{0x36CDFADEu,0x8EB9EC49u,0x984C27E7u,0x46F186C3u}) r.invoke_import("sceDisplay",nid,c);
        CHECK(!r.stopped()); CHECK(m.load32(0x08800020)==0x04088000);
        r.invoke_import("sceDisplay",0x9C6EAAD7,c); CHECK(c.gpr[2]==4);
        r.invoke_import("sceDisplay",0x9C6EAAD7,c); CHECK(c.gpr[2]==4);
        c.gpr[4]=3;r.invoke_import("sceDisplay",0x77ED8B3A,c);CHECK(c.gpr[2]==0);
        r.invoke_import("sceDisplay",0x9C6EAAD7,c);CHECK(c.gpr[2]==7);
        CHECK(k.threads().vblank_count()==7u); CHECK(c.pc==0x08804100u); // plus 1us per syscall
        k.display().double_wait_count = [](std::uint32_t) { return 0u; };
        c.gpr[4]=2; r.invoke_import("sceDisplay",0x77ED8B3A,c);
        CHECK(c.gpr[2]==0 && k.threads().vblank_count()==7u);
        k.display().double_wait_count = [](std::uint32_t) { return 1u; };
        c.gpr[4]=2; r.invoke_import("sceDisplay",0x77ED8B3A,c);
        CHECK(c.gpr[2]==0 && k.threads().vblank_count()==8u);
        r.invoke_import("sceDisplay",0xDBA6C4C4,c); CHECK(std::abs(c.fpr[0]-59.94006f)<0.001f);
        r.invoke_import("sceDisplay",0x7ED59BC4,c); CHECK(c.gpr[2]==0);
    }
    {
        // What the game never does stops the run instead of going on wrongly (#11).
        for(const auto nid:{0xB448EC0Du,0x4C06E472u,0x1C0D95A6u}) {
            psprecomp::Runtime r; p3p3ds::KernelState k; register_all_hle_modules(r,k);
            r.invoke_import("sceGe_user",nid,r.cpu());
            CHECK(r.stopped() && r.stop_reason().find("requires implementation")!=std::string::npos);
        }
        for(const auto signal:{0x0E000001u,0x0E030033u,0x0E100001u}) {
            psprecomp::Runtime r; GeManager g; auto &m=r.memory(); const unsigned a=0x08802000;
            unsigned at=a; for(const auto w:{signal,0x0C000000u,0x0F000000u,0x0C000000u}) { m.store32(at,w); at+=4; }
            g.enqueue_list(r,a,0,-1,0);
            CHECK(r.stopped() && r.stop_reason().find("GE SIGNAL behaviour unsupported")!=std::string::npos);
        }
    }
    {
        // state_version moves only when the render state really changes (#158):
        // re-sent equal values (registers, matrix elements) keep it, new ones move it.
        psprecomp::Runtime r; GeManager g; auto &m=r.memory(); const unsigned a=0x08802000;
        auto rec=std::make_unique<VersionRecorder>(); VersionRecorder *v=rec.get(); g.set_renderer(std::move(rec));
        const unsigned words[]={0x1200011Cu,0xC9000001u,0x3A000000u,0x3B3F8000u,0x04030003u,              // state, world[0] = 1, draw 0
                                0x1200011Cu,0xC9000001u,0x3A000000u,0x3B3F8000u,0x04030003u,              // the same again: draw 1
                                0xC9000002u,0x04030003u,                                                  // new TFUNC: draw 2
                                0x3A000000u,0x3B400000u,0x04030003u,                                      // new world[0]: draw 3
                                0xC4000000u,0x04030003u,                                                  // LOADCLUT always: draw 4
                                0x0F000000u,0x0C000000u};
        for(unsigned i=0;i<sizeof words/4;++i) m.store32(a+4*i,words[i]);
        g.enqueue_list(r,a,0,-1,0); CHECK(g.sync(r,0,0,true)==0);
        CHECK(v->versions.size()==5u);
        if(v->versions.size()==5u) {
            CHECK(v->versions[1]==v->versions[0]);
            CHECK(v->versions[2]>v->versions[1]);
            CHECK(v->versions[3]>v->versions[2]);
            CHECK(v->versions[4]>v->versions[3]);
        }
    }
    {
        psprecomp::Runtime r; GeManager g; auto &m=r.memory(); const unsigned a=0x08800000;
        const unsigned words[]={0xD2000003,0x9D000200,0x9C000000,0x9F000200,0x9E110000,0x0F000000,0x0C000000};
        for(unsigned i=0;i<7;++i)m.store32(a+4*i,words[i]);
        const auto id=g.enqueue_list(r,a,a,-1,0); CHECK(g.find(id)->commands==0); CHECK(g.sync(r,id,1)==3);
        CHECK(g.update_stall(r,id,a+8)==0); CHECK(g.find(id)->commands==2); CHECK(g.find(id)->pc==a+8);
        CHECK(g.update_stall(r,id,a+8)==0); CHECK(g.find(id)->commands==2);
        CHECK(g.update_stall(r,id,a+28)==0); CHECK(g.find(id)->commands==7); CHECK(g.sync(r,id,1)==0);
        CHECK(g.find(id)->completions==1); g.pump(r); CHECK(g.find(id)->completions==1);
        CHECK(g.state().color_address()==0x04000000); CHECK(g.state().color_stride()==512); CHECK(g.state().format()==3);
        CHECK(g.state().depth_address()==0x04110000); CHECK(g.state().depth_stride()==512);
        CHECK(m.vram_writes().operations==0);
        const auto second=g.enqueue_list(r,a,a,-1,0); CHECK(second!=id);
        CHECK(g.update_stall(r,999,a)<0); CHECK(g.sync(r,999,1)<0); CHECK(g.sync(r,id,2)<0);
        CHECK(g.sync(r,0,1,true)==3);
        g.sync(r,second,0); CHECK(r.stopped()); CHECK(g.find(second)->completions==0);
    }
    {
        psprecomp::Runtime r; GeManager g; auto &m=r.memory();
        m.store32(0x08800000,0x0F000000); m.store32(0x08800004,0x0C000000);
        m.store32(0x08800100,16); m.store32(0x08800104,0); m.store32(0x08800108,32); m.store32(0x0880010C,0x08800200);
        const auto id=g.enqueue_list(r,0x08800000,0,-1,0x08800100);
        CHECK(id>0); CHECK(g.find(id)->stack_count==32); CHECK(g.find(id)->stack_address==0x08800200);
        CHECK(g.find(id)->status==GeStatus::Completed);
    }
    {
        psprecomp::Runtime r; GeManager g; r.memory().store32(0x08800000,0x0B000000);
        int id=g.enqueue_list(r,0x08800000,0,-1,0); CHECK(r.stopped()); CHECK(g.find(id)->completions==0);
        CHECK(r.stop_reason().find("RET")!=std::string::npos);
    }
    {
        psprecomp::Runtime r; auto &m=r.memory(); m.store32(0x04000000,0); m.aot_store16(0x44000004,0);
        m.aot_fast_view().aot_store8(0x04000006,1);
        CHECK(m.vram_writes().operations==3); CHECK(m.vram_writes().bytes==7); CHECK(m.vram_writes().changed==1);
        CHECK(m.vram_writes().minimum==0x04000000); CHECK(m.vram_writes().maximum==0x04000006);
    }
    {
        ge_callback_lifetime(false);
        ge_callback_lifetime(true);
        const auto direct=run_lists(false), worker=run_lists(true);
        CHECK(direct.draws.size()>=8); CHECK(direct.finishes.size()==6); CHECK(direct.stop.find("RET")!=std::string::npos);
        // Renderer syncs ("done with guest memory for now") also come from GE
        // calls with nothing to run, which the worker skips: compare the draws,
        // and require a sync after the last one.
        auto draws_only=[](std::vector<std::uint64_t> v){ std::erase(v,0x5555u); return v; };
        CHECK(draws_only(worker.draws)==draws_only(direct.draws)); CHECK(worker.draws.back()==0x5555u);
        CHECK(worker.finishes==direct.finishes);
        CHECK(worker.outcome==direct.outcome); CHECK(worker.stop==direct.stop);
    }
    if (!std::filesystem::exists("profiles/p3p/game/eboot.elf")) {
        std::cout << "SKIP: local ELF absent (tools/prepare_game.py)\n";
        return failures ? 1 : 77;
    } else {
        // Real local ELF reset list, followed by the 29-word captured setup fixture.
        psprecomp::Runtime r; GeManager g;
        auto elf=psprecomp::Elf32Image::from_file("profiles/p3p/game/eboot.elf");
        (void)elf.load_and_relocate(r.memory());
        int reset=g.enqueue_list(r,0x08BB40D4,0,-1,0);
        CHECK(!r.stopped()); CHECK(g.find(reset)->commands==212); CHECK(g.find(reset)->completions==1);
        const unsigned words[]={0xE2001D0C,0xE300F3E2,0xE4000C1D,0xE500E2F3,0x36001010,0x53000007,0x5B3F8000,0x483F8000,0x493F8000,
            0xD2000001,0x9D0001E0,0x9C000000,0xD2000003,0x9D000200,0x9C000000,0x9F000200,0x9E110000,
            0x4C007100,0x4D007780,0x42437000,0x43C30800,0x45450000,0x46450000,0x44C69C40,0x4746EA60,
            0xD6002710,0xD700C350,0x0F000000,0x0C000000};
        for(unsigned i=0;i<29;++i)r.memory().store32(0x08D14600+i*4,words[i]);
        int id=g.enqueue_list(r,0x48D14600,0x48D14600,-1,0); CHECK(g.find(id)->commands==0);
        CHECK(g.update_stall(r,id,0x48D14674)==0); CHECK(g.find(id)->commands==29);
        CHECK(g.state().color_address()==0x04000000); CHECK(g.state().depth_address()==0x04110000);
        CHECK(g.state().color_stride()==512); CHECK(g.state().depth_stride()==512); CHECK(g.state().format()==3);
        CHECK(r.memory().vram_writes().operations==0); CHECK(!r.stopped());
    }
    std::cout << "graphics checks failures=" << failures << "\n"; return failures?1:0;
}
