#pragma once
#include <array>
#include <cstdio>
#include <cstdint>
#include <map>
#include <deque>
#include <string>
#include <memory>
#include <vector>
#include "p3p3ds/ge/renderer.hpp"
namespace psprecomp { class Runtime; class GuestMemory; struct AllegrexContext; }
namespace p3p3ds::ge { class AsyncRenderer; }
namespace p3p3ds { class KernelState; }
namespace p3p3ds::hle {
enum class GeStatus : std::uint32_t { Completed=0, Queued=1, Running=2, Stalled=3, Paused=4 };
struct GeListInfo {
    std::uint32_t id{}, list_address{}, pc{}, stall_address{}, opt_param{};
    std::uint32_t context_address{}, stack_count{}, stack_address{};
    std::int32_t callback_id{-1};
    GeStatus status{GeStatus::Queued};
    std::uint64_t commands{}, completions{};
    std::uint32_t previous{}, finish_token{}, signal{}; // signal: argument of the last SIGNAL
    std::vector<std::pair<std::uint32_t,std::uint32_t>> call_stack; // (return pc, offset)
    bool bbox_failed{};
};
struct GeState {
    std::array<std::uint32_t,256> registers{};
    std::array<std::array<std::uint32_t,128>,5> matrices{};
    std::array<unsigned,5> matrix_index{};
    std::uint32_t vertex{}, index{}, offset{};
    std::uint32_t relative(std::uint32_t arg) const { return ((((registers[0x10]&0xF0000)<<8)|arg)+offset)&0x0FFFFFFF; }
    std::uint32_t color_address() const { return 0x04000000u | (registers[0x9C]&0x1FFFF0); }
    std::uint32_t depth_address() const { return 0x04000000u | (registers[0x9E]&0x1FFFF0); }
    unsigned color_stride() const { return registers[0x9D]&0x7FC; }
    unsigned depth_stride() const { return registers[0x9F]&0x7FC; }
    unsigned format() const { return registers[0xD2]&3; }
};
struct GeCallback { std::uint32_t signal{}, signal_arg{}, finish{}, finish_arg{}; };
class GeManager {
public:
    static constexpr std::uint32_t kEdramBase=0x04000000u, kEdramSize=0x00200000u;
    std::uint32_t edram_base() const { return kEdramBase; }
    std::uint32_t edram_size() const { return kEdramSize; }
    std::int32_t enqueue_list(psprecomp::Runtime &, std::uint32_t, std::uint32_t, int, std::uint32_t);
    std::int32_t update_stall(psprecomp::Runtime &, int, std::uint32_t);
    std::int32_t sync(psprecomp::Runtime &, int id, int mode, bool all=false);
    void pump(psprecomp::Runtime &);
    std::int32_t set_callback(psprecomp::GuestMemory &, std::uint32_t);
    std::int32_t unset_callback(int);
    const GeListInfo *find(int id) const;
    const GeListInfo &last_list() const { return lists_.rbegin()->second; }
    std::uint64_t enqueue_count() const { return enqueued_; }
    // Completed lists kept for sceGeListSync/status queries; older ones are
    // dropped (the PSP recycles its display-list IDs). [INFERRED] 64 slots.
    static constexpr std::size_t kKeptLists = 64;
    const GeState &state() const { return state_; }
    const std::map<int,GeListInfo> &lists() const { return lists_; }
    bool writer_observed() const { return writer_observed_; }
    std::uint32_t writer_pc() const { return writer_pc_; }
    void report() const;
    void set_renderer(std::unique_ptr<ge::GeRenderer> renderer);
    // Display lists on the GE worker (#150): sceGeListEnQueue only registers
    // the list and posts its execution to `worker` (the threaded AsyncRenderer
    // set as renderer), which decodes the commands and drives its inner
    // renderer directly, as the PSP GE runs lists while the CPU goes on. Every
    // other GE call first settles: it waits for the worker, reports a worker
    // error with rt.stop and delivers the finish callbacks on the game's
    // thread in list order. The worker touches neither the callbacks nor the
    // scheduler nor runtime events. nullptr (default): lists run in the GE
    // call itself, deterministically (PC replay).
    void run_lists_on(ge::AsyncRenderer *worker) { list_worker_ = worker; }
    [[nodiscard]] bool lists_on_worker() const noexcept { return list_worker_ != nullptr; }
    void enable_worker(ge::AsyncRenderer &async);
    void settle(psprecomp::Runtime &);
    ~GeManager();
    // Debug fast-forward (PC runner --render-from): display lists still run
    // (state, vertex pointers, callbacks), but no pixels are produced.
    bool skip_rasterization{};
    // Debug (PC runner --draw-log): one line per PRIM with its state and
    // screen bounds while set; null in normal runs.
    std::FILE *draw_log{};
    // Per-PRIM census of the GE state the game uses (feature -> draw count),
    // to prioritise renderer work by observed workload. A dozen string-keyed
    // map updates per draw: off in the production runtime (3DS).
#if defined(PSPRECOMP_NO_FRONTIER_DIAGNOSTICS)
    bool census{false};
#else
    bool census{true};
#endif
    const std::map<std::string, std::uint64_t> &feature_counts() const { return features_; }
    ge::GeRenderer &renderer() { return *renderer_; }
    const ge::GeRegisters &registers() const { return regs_; }
private:
    ge::GeRegisters regs_{};
    std::uint32_t prim_vertex_type_{~0u};
    std::uint32_t prim_vertex_stride_{};
    std::unique_ptr<ge::GeRenderer> renderer_{std::make_unique<ge::SoftwareRenderer>()};
    void execute(psprecomp::Runtime &, GeListInfo &, std::uint32_t word);
    // Apply one matrix word and as many matching words as the caller permits.
    std::uint32_t matrix_data_run(std::uint32_t word, const std::uint8_t *next, std::uint32_t limit);
    // Lists on the worker (run_lists_on): what the worker leaves for settle().
    ge::AsyncRenderer *list_worker_{};
    ge::GeRenderer *worker_inner_{};       // the worker's renderer while on_worker_
    bool on_worker_{};                     // pump() runs on the worker thread
    std::string worker_error_;             // first stop reason of a worker run
    struct PendingCallback { int list; std::uint32_t end_pc, token; bool signal; };
    std::vector<PendingCallback> pending_callbacks_; // due on the game's thread, in list order
    std::uint64_t worker_commands_{};
    void post_lists(psprecomp::Runtime &);
    void fail(psprecomp::Runtime &, std::string reason);
    [[nodiscard]] bool halted(const psprecomp::Runtime &) const;
    [[nodiscard]] ge::GeRenderer &active_renderer() { return on_worker_ ? *worker_inner_ : *renderer_; }
    GeState state_;
    std::map<int,GeListInfo> lists_;
    std::map<std::string, std::uint64_t> features_;
    void count_features(std::uint32_t prim_type);
    void log_draw(psprecomp::GuestMemory &mem, std::uint32_t prim_type, std::uint32_t count);
    std::map<int,GeCallback> callbacks_;
    std::deque<int> queue_;
    int next_id_{1}, next_callback_{0};
    std::uint64_t enqueued_{};
    bool writer_observed_{};
    std::uint64_t enqueue_end_{}; // profile clock when the last enqueue returned (0: none pending)
    std::uint32_t writer_pc_{};
    std::vector<std::uint8_t> callback_stack_buf_; // spare buffer; deliver_callback() takes it while a handler runs
    // SIGNAL (signal) or FINISH of a list: now, or in settle() when the worker ran it.
    void raise_callback(psprecomp::Runtime &, const GeListInfo &, bool signal);
    void deliver_callback(psprecomp::Runtime &, const GeListInfo &, const PendingCallback &);
};
void register_ge_module(psprecomp::Runtime &, KernelState &);
} // namespace p3p3ds::hle
