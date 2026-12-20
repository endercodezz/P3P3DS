// P3P3DS New Nintendo 3DS runner (first bring-up build).
//
// Top screen: the PSP framebuffer (480x272) scaled to 400x240 (nearest).
// Bottom screen (#156): touch tabs Settings / Debug / Credits drawn by the CPU
// (core/include/p3p3ds/ui/bottom_ui.hpp), the save and load lists, boot and
// exit messages. Settings are kept in sdmc:/p3p3ds/config.ini (`key = value`;
// a key missing there falls back to the empty flag file used before, e.g.
// report_live.txt).
// The debug report is written to sdmc:/p3p3ds/report.txt at the start, on exit
// and by Debug > Save report; report_live writes it every 5 s, for runs that
// may end without an exit (a crash, a killed emulator): the writes can hold up
// the game's reads on a slow SD card.
//
// Game data: sdmc:/p3p3ds/*.iso (the user's ULUS-10512 image) mounted as
// disc0:, sdmc:/p3p3ds/ms0 as ms0:, sdmc:/p3p3ds/mods as the profile's mod directory.
// The decrypted executable is read from romfs:/eboot.elf (embedded at build
// time from the local build; it must match the generated AOT code).
//
// GE rendering runs on the PICA200 (gpu_renderer.cpp); audio outputs via
// NDSP (ndsp_audio.hpp, 44.1 kHz stereo; config.ini audio = 0 or an empty no_audio.txt disables it).
// Frame dumps for comparison with the PC runner: dump_every = N (or the number
// N in sdmc:/p3p3ds/dump_every.txt) saves the top screen every N vblanks to
// sdmc:/p3p3ds/frames/ ("N FROM TO": only within that vblank window).
// Movies: there is no H.264 decoder yet (pictures are black), so while the
// game decodes movie frames START is pressed for it, which skips the opening
// movie (checked on the PC runner: title screen 0.6 s after START instead of
// at 133 s). Only while the screen shows a CPU-written picture: the title
// screen also decodes video, and a START there would pick a menu entry.
// Always on (#218): the movie is neither verified nor optimized on the 3DS, so
// there is no setting to play it (config.ini play_movies is ignored).
// Short slowdowns: profile_seconds writes the time split of every second to
// sdmc:/p3p3ds/profile_seconds.csv.
// Frame cadence: frame_pacing.txt (FROM TO guest vblanks) buffers top-screen
// submissions in RAM and writes frame_pacing.csv after the run.
// Renderer trace: gpu_trace writes the first 1,200 presents and their
// screen-space draws to sdmc:/p3p3ds/gpu_trace.log.
#include "p3p3ds/hle/hle_modules.hpp"
#include "p3p3ds/hle/native_overrides.hpp"
#include "p3p_native_matrix.hpp"
#include "p3p3ds/input.hpp"
#include "p3p3ds/interpreter.hpp"
#include "p3p3ds/kernel_state.hpp"
#include "p3p3ds/profile.hpp"
#include "p3p3ds/settings.hpp"
#include "p3p3ds/ui/bottom_ui.hpp"
#include "p3p3ds/ui/font.hpp"
#include "p3p3ds/vfs.hpp"
#include "bootstrap_expectations.hpp"
#include "p3p_battle_state.hpp"
#include "p3p_attack_motion.hpp"
#include "p3p_field_walk.hpp"
#include "native_overrides.hpp" // profiles/p3p/config: minimap constants
#include "mod_support.hpp"
#include "gpu_renderer.hpp"
#include "ndsp_audio.hpp"
#include "p3p3ds/ge/async_renderer.hpp"
#include "psprecomp/elf32.hpp"
#include "psprecomp/runtime.hpp"

#include <3ds.h>

#include <algorithm>
#include <cctype>
#include <atomic>
#include <cstdio>
#include <deque>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <map>
#include <malloc.h>
#include <memory>
#include <new>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace psprecomp {
void register_generated_functions(Runtime &);
} // namespace psprecomp

// libctru: main thread stack. Translated guest code chains through host calls.
// Linear (GPU-visible) heap: screen framebuffers, the citro3d command buffer,
// vertices and decoded textures (gpu_renderer.cpp budgets 6 MiB of them).
// libctru's default split caps the normal heap at 24 MiB
// (libctru/source/system/allocateHeaps.c, HEAP_SPLIT_SIZE_CAP), which cannot
// hold the 32 MiB guest RAM; a fixed linear size gives the rest to the heap.
extern "C" {
u32 __stacksize__ = 1024u * 1024u;
// 14 MiB since frame overlap (GpuRenderer::set_pipeline) keeps a second 1.25 MiB
// vertex area; the normal heap had ~21 MiB unused at 12 MiB (hardware report).
u32 __ctru_linear_heap_size = 14u * 1024u * 1024u;
}

// Heap diagnostics for the report: size of the last allocation that failed.
// The caller address resolves with arm-none-eabi-addr2line -f -C -e p3p3ds.elf.
static std::size_t g_failed_alloc_bytes = 0;
static void *g_failed_alloc_caller = nullptr;
[[gnu::noinline]] static void *checked_alloc(std::size_t size, void *caller) {
    if (void *p = std::malloc(size ? size : 1u)) return p;
    g_failed_alloc_bytes = size;
    g_failed_alloc_caller = caller;
    throw std::bad_alloc();
}
void *operator new(std::size_t size) { return checked_alloc(size, __builtin_return_address(0)); }
void *operator new[](std::size_t size) { return checked_alloc(size, __builtin_return_address(0)); }
void operator delete(void *p) noexcept { std::free(p); }
void operator delete[](void *p) noexcept { std::free(p); }
void operator delete(void *p, std::size_t) noexcept { std::free(p); }
void operator delete[](void *p, std::size_t) noexcept { std::free(p); }

#ifndef P3P3DS_BUILD_ID
#define P3P3DS_BUILD_ID "unknown"
#endif

// Settings read by the input layer and the game hooks (kSettings, set at start
// and when changed on the bottom screen; the same thread reads them).
bool g_nintendo_buttons = true; // nintendo_buttons: A = Cross, B = Circle
bool g_stick_assist = true;     // stick_assist (read at start)
bool g_fast_battle = false;     // fast_battle: p3p_attack_motion.hpp, p3p_battle_state.hpp
bool g_fast_walk = false;       // fast_walk: p3p_field_walk.hpp

extern "C" volatile std::uint32_t psp_host_phase; // runtime.cpp (diagnostic sampler)
extern "C" volatile std::uint32_t psp_host_block; // set only by block-trace builds
namespace psprecomp {
static unsigned field_stride_updates;
float field_stride_factor(Runtime &rt) {
    static u64 last_tick;
    static std::uint64_t last_map;
    const auto map = p3p3ds::hle::native_override_stats().minimap_calls;
    const auto now = svcGetSystemTick();
    const bool consecutive = last_tick && map == last_map + 1;
    last_map = map;
    const auto elapsed = now - last_tick;
    last_tick = now;
    if (!g_fast_walk || !consecutive || rt.memory().load32(p3p3ds::profile::battle::kBattleWork)) return 1.0f;
    ++field_stride_updates;
    return field_walk_scale(static_cast<double>(elapsed) / SYSCLOCK_ARM11);
}
}

namespace {
constexpr const char *kAuthor = "enderlit aka endercodezz";
constexpr const char *kBase = "sdmc:/p3p3ds";

struct Stats {
    u64 start_ms{}, last_report_ms{}, last_fps_ms{};
    bool report_live{};                  // report_live.txt: report.txt every 5 s
    std::uint32_t report_writes_shown{}; // `written` count on the bottom screen
    std::uint64_t frames{}, frames_at_last_fps{};
    // Game frames: changes of the displayed PSP framebuffer (the game swaps
    // buffers once per finished frame); vblanks run at 60/s at full speed.
    std::uint64_t game_frames{}, game_frames_at_last_fps{};
    std::uint32_t last_topaddr{};
    double fps{}, vblank_rate{};
    std::uint32_t buttons{};
    bool field_pad_tuned{};
    unsigned attack_updates{};
    double last_attack_window_s{};
    int raw_x{}, raw_y{}, psp_x{128}, psp_y{128};
    std::string status{"booting"};
    std::string iso;
    std::string cores; // probe_cores() at start
    // Wall-time split (ARM11 system ticks): presentation, pacing sleep (idle)
    // and the bottom-screen/SD report (ui) are timed here, HLE (includes GE
    // rendering and everything of the vblank wait) and rendering by the
    // shared profilers.
    u64 run_start_ticks{}, present_ticks{}, idle_ticks{}, ui_ticks{};
    // Frame dumps: every dump_every vblanks inside any of the first dump_windows
    // [from, to) windows (one unbounded window when the file names none).
    std::uint64_t dump_every{};
    std::uint64_t dump_from[4]{}, dump_to[4]{~0ull};
    unsigned dump_windows{1};
    std::uint64_t movie_vblanks{}, movie_frames_seen{};
    // Memory over the run (sample_memory, once per second): heap in use now,
    // at the start of the run and at its highest; linear memory free now and
    // at its lowest. Growth over a long session shows here.
    std::size_t heap_now{}, heap_at_start{}, heap_peak{};
    std::uint32_t linear_now{}, linear_lowest{0xFFFFFFFFu};
};

// Application memory in use and the region size. libctru's osGetMemRegionFree
// is size - used in u32 and wraps when used is larger than the size the
// kernel config reports (seen in Azahar: 126,976 KiB used of 98,304 KiB).
struct AppMemory {
    std::uint32_t used, size;
    std::uint32_t free() const { return used < size ? size - used : 0u; }
};
AppMemory app_memory() { return {osGetMemRegionUsed(MEMREGION_APPLICATION), osGetMemRegionSize(MEMREGION_APPLICATION)}; }

void sample_memory(Stats &s) {
    s.heap_now = mallinfo().uordblks;
    s.heap_peak = std::max(s.heap_peak, s.heap_now);
    s.linear_now = linearSpaceFree();
    s.linear_lowest = std::min(s.linear_lowest, s.linear_now);
}

// A second CPU core for the GE back end: can this .3dsx create a thread on
// another core, and does it really run in parallel (an emulator may run all
// cores on one host thread)? The same busy loop runs alone on the main thread,
// then on the main thread and the other core at once:
// parallel = 2 x alone / together (2.0: a real second core, 1.0: time-shared).
struct CoreProbe {
    int core{-1};
    bool created{};
    double parallel{};
};
volatile std::uint32_t g_probe_sink;
std::uint32_t busy_work(std::uint32_t n) {
    std::uint32_t x = 12345u;
    for (std::uint32_t i = 0; i < n; ++i) x = x * 1664525u + 1013904223u + (x >> 7);
    return x;
}
void probe_worker(void *arg) { g_probe_sink = busy_work(*static_cast<const std::uint32_t *>(arg)); }
CoreProbe probe_core(int core) {
    CoreProbe p;
    p.core = core;
    std::uint32_t n = 2000000u; // about 10 M cycles
    u64 t0 = svcGetSystemTick();
    g_probe_sink = busy_work(n);
    const u64 alone = svcGetSystemTick() - t0;
    s32 priority = 0x30;
    svcGetThreadPriority(&priority, CUR_THREAD_HANDLE);
    t0 = svcGetSystemTick();
    Thread t = threadCreate(probe_worker, &n, 4096, priority, core, false);
    if (t == nullptr) return p; // core not available to this process
    p.created = true;
    g_probe_sink = busy_work(n);
    threadJoin(t, U64_MAX);
    const u64 together = svcGetSystemTick() - t0;
    threadFree(t);
    p.parallel = together != 0u ? 2.0 * static_cast<double>(alone) / static_cast<double>(together) : 0.0;
    return p;
}
// Core 2 (New 3DS, exheader flag 0x2000), else core 1 with a CPU time limit.
std::string probe_cores() {
    char buf[96];
    const CoreProbe c2 = probe_core(2);
    if (c2.created) {
        std::snprintf(buf, sizeof buf, "core2 ok, parallel x%.2f", c2.parallel);
        return buf;
    }
    APT_SetAppCpuTimeLimit(30);
    const CoreProbe c1 = probe_core(1);
    if (c1.created) std::snprintf(buf, sizeof buf, "core2 no; core1(30%%) x%.2f", c1.parallel);
    else std::snprintf(buf, sizeof buf, "core2 no; core1 no");
    return buf;
}

double ticks_to_s(u64 ticks) { return static_cast<double>(ticks) / SYSCLOCK_ARM11; }
constexpr double kNsPerTick = 1e9 / SYSCLOCK_ARM11;
std::uint64_t profile_ticks() noexcept { return svcGetSystemTick(); }

struct FramePacingSample {
    std::uint64_t vblank{}, guest_us{}, underruns{}, audible_underruns{};
    u64 submitted_tick{};
    std::uint64_t display_seq{}, source_seq{};
    std::uint32_t seq{}, topaddr{};
};

void write_frame_pacing(const std::vector<FramePacingSample> &samples, u64 start) {
    if (samples.empty()) return;
    FILE *f = std::fopen("sdmc:/p3p3ds/frame_pacing.csv", "w");
    if (!f) return;
    std::fputs("seq,vblank,wall_us,guest_us,display_seq,topaddr,source_seq,underruns,audible_underruns\n", f);
    for (const auto &s : samples) {
        if (s.submitted_tick == 0u) continue;
        std::fprintf(f, "%lu,%llu,%.0f,%llu,%llu,0x%08lx,%llu,%llu,%llu\n",
                     static_cast<unsigned long>(s.seq), static_cast<unsigned long long>(s.vblank),
                     ticks_to_s(s.submitted_tick - start) * 1e6, static_cast<unsigned long long>(s.guest_us),
                     static_cast<unsigned long long>(s.display_seq), static_cast<unsigned long>(s.topaddr),
                     static_cast<unsigned long long>(s.source_seq), static_cast<unsigned long long>(s.underruns),
                     static_cast<unsigned long long>(s.audible_underruns));
    }
    std::fclose(f);
}

// Cumulative time counters, sampled once per second; the report shows the
// split over the last 10 s next to the run average, so slow places show up.
struct TimeSample {
    u64 wall{}, present{}, idle{}, ui{}, hash{}, upload{}, wait{};
    u64 prep{}, vertex{}, uniform{}, submit{}; // GPU renderer steps (GpuStats)
    u64 fill{};                                // model vertices into the arena (part of vertex)
    u64 gpu_busy{}, gpu_wait{};                // GE worker busy; game's thread waiting for it
    u64 pica{}, pica_frames{}, splits{};       // GpuStats pica_ticks, pica_frames, splits
    u64 prep_draws{}, prep_draws16{};          // GpuStats: draws, those into 16-bit framebuffers
    u64 pica_vertices{}, skin_vertices{}, uniform_sets{}, cmd_words{}, rt_binds{}, gpu_draws{};
    u64 lit_vertices{}, light_terms{};
    u64 vp_wait[3]{}, vp_frames[3]{}; // GpuStats: FrameBegin wait and frames by clip kind
    u64 arena_peak{}, index_peak{}, cmd_peak{};
    u64 lf_wait[2]{}, lf_frames[2]{}, fast_light_terms{};
    u64 gaps{}, gap_us{}, knee{}, clipped{}, max_gap_us{}, joined{}, fade_outs{};
    u64 skipped_frames{}, gpu_busy_ticks{}, gpu_frames_done{};
    double vc_hits{}, vc_uses{};               // vertex cache hits / model draws that asked it
    double guest_us{}, hle_ns{}, render_ns{}, io_ns{}, io_bytes{}, hle_calls{};
    double pump_ns{}, ge_commands{};
    std::uint64_t vblanks{}, game_frames{};
};
std::deque<TimeSample> g_samples;
// sdmc:/p3p3ds/profile_seconds.txt present: one CSV line per second with the
// split of that second, to find short slowdowns the 10 s report averages out.
FILE *g_seconds_log = nullptr;
// With profile_seconds.txt: one line per long vblank period (log_frame).
FILE *g_stall_log = nullptr;

// Virtual-clock floor, sdmc:/p3p3ds/time_floor.txt (optional slack in ms,
// default 33): while guest code runs long between vblanks, the virtual clock
// follows real time minus the pacing offset and the slack (ThreadManager::
// set_time_floor), so the game's audio thread keeps being scheduled and the
// mixer, which releases audio only up to guest time, keeps the NDSP fed.
struct TimeFloor {
    u64 run_start_ticks{};
    double wall_minus_guest_us{};
    double slack_us{33000.0};
    bool started{};
};
TimeFloor g_time_floor;

std::uint64_t guest_time_floor(void *) {
    if (!g_time_floor.started) return 0u;
    const double wall_us =
        static_cast<double>(svcGetSystemTick() - g_time_floor.run_start_ticks) * 1e6 / static_cast<double>(SYSCLOCK_ARM11);
    const double floor = wall_us - g_time_floor.wall_minus_guest_us - g_time_floor.slack_us;
    return floor > 0.0 ? static_cast<std::uint64_t>(floor) : 0u;
}
// With profile_seconds.txt: one line per texture conversion (write_upload_log).
FILE *g_tex_log = nullptr;
std::vector<p3p3ds::n3ds::UploadRecord> g_upload_records;
// The part of AsyncStats::drain_wait spent in the drain before aptMainLoop.
u64 g_pre_apt_drain_ticks = 0;
u64 g_worker_retry_wait_ticks = 0;
u64 g_apt_ticks = 0;
u64 g_upload_log_ticks = 0;
std::atomic<std::uint32_t> g_frame_seq{0}; // presented vblanks (stalls.csv "seq")
struct FrameMark {
    u64 tick{}, idle{}, present{}, ui{}, io{}, io_bytes{}, render{}, pre_apt{}, drain{}, full{}, hash{}, upload{};
    u64 pump{}, ge_callbacks{}, worker_wait{}, worker_busy{}, apt{}, upload_log{}, ge_window{}, gpu_busy{};
    u64 g_wait{}, g_prep{}, g_vertex{}, g_uniform{}, g_submit{}, g_draws{}, g_fast{};
    u64 pica{}, splits{};
    std::uint64_t ge_commands{}, worker_submitted{}, worker_completed{}, worker_retries{};
    std::uint64_t guest_us{}, und{}, aud{};
};
// Longest rewrite of report.txt so far (shown as `sd max`) and rewrites so far.
std::atomic<std::uint32_t> g_report_write_max_ms{};
std::atomic<std::uint32_t> g_report_writes{};
std::atomic<std::uint32_t> g_snapshot_writes{};

// New 3DS controls for the PSP input port.
class HidSource final : public p3p3ds::input::InputSource {
public:
    p3p3ds::input::PadState sample(std::uint64_t) override { return pad; }
    p3p3ds::input::PadState pad;
    void poll(std::uint64_t) {
        hidScanInput();
        const u32 held = hidKeysHeld();
        using namespace p3p3ds::input::button;
        static constexpr std::pair<u32, std::uint32_t> kMap[] = {
            {KEY_DUP, Up}, {KEY_DDOWN, Down}, {KEY_DLEFT, Left}, {KEY_DRIGHT, Right},
            {KEY_START, Start}, {KEY_SELECT, Select}, {KEY_L, LTrigger}, {KEY_R, RTrigger},
            {KEY_Y, Square}, {KEY_X, Triangle},
        };
        p3p3ds::input::PadState p;
        for (const auto &[from, to] : kMap)
            if (held & from) p.buttons |= to;
        // nintendo_buttons: A = Cross (confirm), B = Circle; off: by position, B = Cross.
        if (held & KEY_A) p.buttons |= g_nintendo_buttons ? Cross : Circle;
        if (held & KEY_B) p.buttons |= g_nintendo_buttons ? Circle : Cross;
        circlePosition c;
        hidCircleRead(&c); // about -156..156
        raw = c;
        auto axis = [](int v) { return static_cast<std::uint8_t>(std::clamp(128 + v * 127 / 156, 0, 255)); };
        p.analog_x = axis(c.dx);
        p.analog_y = axis(-c.dy);
        // Outside active Tartarus 3D free-roam, menus read only the D-pad: there a
        // deliberate Circle Pad tilt also holds the D-pad direction of its dominant
        // axis (the game repeats held directions itself). Hysteresis: on at 50 %
        // tilt, off below 30 %.
        cpad_dir = 0u;
        in_battle = memory && memory->load32(p3p3ds::profile::battle::kBattleWork) != 0u;
        const bool in_tartarus_walk = !in_battle && memory && psprecomp::tartarus_walk_active(*memory);
        if (!g_stick_assist) {
            // stick_assist off: the analog stick as it is, as on the PSP.
        } else if (in_tartarus_walk) {
            // Preserve heading for gentle walks. The tuned movement gate
            // opens at 13, below the original field dead zone of 48.
            const int x = int(p.analog_x) - 128;
            const int y = int(p.analog_y) - 128;
            const int peak = std::max(std::abs(x), std::abs(y));
            if (peak > 12 && peak < 64) {
                // Even a diagonal at this floor stays below the run gate (100).
                p.analog_x = static_cast<std::uint8_t>(128 + x * 64 / peak);
                p.analog_y = static_cast<std::uint8_t>(128 + y * 64 / peak);
            }
            if (held & KEY_CSTICK_LEFT) p.buttons |= LTrigger;
            if (held & KEY_CSTICK_RIGHT) p.buttons |= RTrigger;
        } else {
            const int ax = std::abs(c.dx), ay = std::abs(c.dy);
            const bool horizontal = ax > ay;
            const int mag = horizontal ? ax : ay;
            const std::uint32_t dir = horizontal ? (c.dx > 0 ? Right : Left) : (c.dy > 0 ? Up : Down);
            if (mag >= 78 || (dir == last_cpad_dir && mag >= 47)) cpad_dir = dir;
            p.buttons |= cpad_dir;
        }
        last_cpad_dir = cpad_dir;
        pad = p;
    }
    const psprecomp::GuestMemory *memory = nullptr;
    circlePosition raw{};
    std::uint32_t cpad_dir = 0u, last_cpad_dir = 0u;
    bool in_battle = false;
};

p3p3ds::n3ds::GpuRenderer *g_gpu = nullptr;
// sdmc:/p3p3ds/gpu_split.txt: "off" disables splitting GPU frames (GpuRenderer::set_split),
// "ab" switches it off and on every 10 s for a same-run comparison; default on.
int g_split_mode = 1;
// sdmc:/p3p3ds/gpu_probe.txt: GPU cost probe (GpuRenderer::set_probe), modes 0-4 for 3 s
// each in turn, splitting off so pica_ms is the whole GPU time of a frame. Wrong pictures.
bool g_probe = false;
// sdmc:/p3p3ds/gpu_native.txt: "off" draws at the PSP's 480x272 instead of 400x240
// (GpuRenderer::set_native), "ab" switches every 10 s; default on.
int g_native_mode = 1;
// gpu_trace.txt with a vblank number: the GPU trace starts at that vblank (0: not pending).
std::uint64_t g_trace_vblank = 0;
std::uint32_t g_trace_presents = 12000; // presents traced from g_trace_vblank
// sdmc:/p3p3ds/gpu_pipe.txt: "off" disables overlapping GPU frames (GpuRenderer::set_pipeline),
// "ab" switches every 10 s; default on (also needed for frame skipping).
int g_pipe_mode = 1;
bool g_probe_shader = false; // gpu_probe.txt says "shader": cycle modes 0, 6, 7 instead
p3p3ds::n3ds::NdspAudioOutput *g_audio = nullptr;
const p3p3ds::hle::AudioState *g_audio_state = nullptr; // gap counters (AudioState::gap_stats)
// Hardware audio gaps observed up to ~73 ms; 80 ms lag keeps streams continuous.
constexpr std::uint32_t kAudioLagMs = 80;
std::uint32_t g_audio_lag_ms = 0;
bool g_audio_disabled_by_file = false;
// Texture pack state for the report: "<n> textures", an error, or empty (no pack).
std::string g_texture_pack;
// The GE back end on core 2 (nullptr: the renderer runs on the game's thread).
// Everything that touches citro3d goes through it: posted in order, or called
// once the worker is idle.
p3p3ds::ge::AsyncRenderer *g_async = nullptr;
Thread g_gpu_thread = nullptr;
bool start_gpu_thread(void (*entry)(void *), void *arg) {
    s32 priority = 0x30;
    svcGetThreadPriority(&priority, CUR_THREAD_HANDLE);
    g_gpu_thread = threadCreate(entry, arg, 64u << 10, priority, 2, false);
    return g_gpu_thread != nullptr;
}
void join_gpu_thread() {
    if (g_gpu_thread == nullptr) return;
    threadJoin(g_gpu_thread, U64_MAX);
    threadFree(g_gpu_thread);
    g_gpu_thread = nullptr;
}
void gpu_pause() { svcSleepThread(20000); } // 20 us between polls of the queue
LightEvent g_gpu_wake;
void gpu_sleep() { LightEvent_WaitTimeout(&g_gpu_wake, 1000000); } // at most 1 ms (a missed wake)
void gpu_wake() { LightEvent_Signal(&g_gpu_wake); }
// Host worker (large UMD reads, native decompression; p3p3ds/host_worker.hpp)
// on core 2, one priority step below the GE worker, so a long job never holds
// up rendering; it sleeps on an event while there is nothing to do.
Thread g_host_thread = nullptr;
const p3p3ds::HostWorker *g_host_worker = nullptr; // for the report
LightEvent g_host_wake;
bool start_host_thread(void (*entry)(void *), void *arg) {
    s32 priority = 0x30;
    svcGetThreadPriority(&priority, CUR_THREAD_HANDLE);
    LightEvent_Init(&g_host_wake, RESET_ONESHOT);
    g_host_thread = threadCreate(entry, arg, 64u << 10, std::min<s32>(priority + 1, 0x3F), 2, false);
    return g_host_thread != nullptr;
}
void join_host_thread() {
    if (g_host_thread == nullptr) return;
    threadJoin(g_host_thread, U64_MAX);
    threadFree(g_host_thread);
    g_host_thread = nullptr;
}
void host_signal() { LightEvent_Signal(&g_host_wake); }
void host_idle_wait() { LightEvent_Wait(&g_host_wake); }
void host_retry_wait() {
    const u64 start = g_stall_log != nullptr ? svcGetSystemTick() : 0;
    svcSleepThread(500000);
    if (g_stall_log != nullptr) g_worker_retry_wait_ticks += svcGetSystemTick() - start;
}
void gpu_present(psprecomp::GuestMemory &memory, const p3p3ds::hle::DisplayFramebufInfo &fb, FramePacingSample *sample) {
    if (sample != nullptr) {
        const auto present_and_sample = [&memory, fb, sample](p3p3ds::ge::GeRenderer &) {
            g_gpu->present(memory, fb);
            // Timestamp the submission or no-op. GX completion and scanout are later.
            sample->submitted_tick = svcGetSystemTick();
            sample->display_seq = g_gpu->presented_content_count();
            sample->source_seq = g_gpu->presented_source_version();
        };
        if (g_async != nullptr) g_async->post(present_and_sample);
        else present_and_sample(*g_gpu);
        return;
    }
    if (g_async == nullptr) {
        g_gpu->present(memory, fb);
        return;
    }
    g_async->post([&memory, fb](p3p3ds::ge::GeRenderer &) { g_gpu->present(memory, fb); });
}
// CPU stores into EDRAM: one note per 64 KiB block between other queued work
// is enough (a note only marks the target as written by the CPU); the movie
// decoder writes 130k words per picture.
void gpu_note_cpu_write(std::uint32_t address, std::size_t bytes) {
    if (g_async == nullptr) {
        g_gpu->note_cpu_write(address, bytes);
        return;
    }
    static std::uint64_t last_records = ~0ull;
    static std::uint32_t last_block = ~0u;
    const std::uint32_t block = psprecomp::GuestMemory::canonical(address) >> 16;
    if (g_async->records() == last_records && block == last_block) return;
    g_async->post([address, bytes](p3p3ds::ge::GeRenderer &) { g_gpu->note_cpu_write(address, bytes); });
    last_records = g_async->records();
    last_block = block;
}

// ---- Settings (sdmc:/p3p3ds/config.ini, #156) ------------------------------

// Contents of a file, nullopt if it cannot be opened.
std::optional<std::string> file_contents(const std::string &path) {
    FILE *f = std::fopen(path.c_str(), "rb");
    if (f == nullptr) return std::nullopt;
    std::string text;
    char buf[4096];
    std::size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) text.append(buf, n);
    std::fclose(f);
    return text;
}

// Options shown in the Settings tab. `restart`: read once at start.
struct RunnerSetting {
    p3p3ds::settings::Option option;
    const char *label;
    bool restart, developer;
};
constexpr RunnerSetting kSettings[] = {
    {{"report_live", "0", "report_live.txt"}, "Save the report every 5 s", false, false},
    {{"audio", "1", "no_audio.txt", true}, "Sound", true, false},
    // Controls (#163), on by default: A confirms and B goes back (off: by
    // position, B = Cross); the stick option is the Circle Pad as a D-pad in
    // menus, the C-stick camera and the lighter Tartarus dead zone.
    {{"nintendo_buttons", "1", "no_nintendo_buttons.txt", true}, "A confirms, B goes back", false, false},
    {{"stick_assist", "1", "no_stick_assist.txt", true}, "Circle Pad in menus, C-stick camera", true, false},
    // Faster than the PSP (#163), off by default.
    {{"fast_battle", "0", "fast_battle.txt"}, "Faster battle animations", false, false},
    {{"fast_walk", "0", "fast_walk.txt"}, "Faster Tartarus walking", false, false},
    {{"native_code", "1", "no_native.txt", true}, "Native game routines", true, true},
    {{"native_check", "0", "native_check.txt"}, "Check native routines", true, true},
    {{"ge_async", "1", "no_ge_async.txt", true}, "GE display lists on core 2", true, true},
    {{"gpu_thread", "1", "no_gpu_thread.txt", true}, "GPU renderer on core 2", true, true},
    {{"vertex_cache", "1", "no_vertex_cache.txt", true}, "Vertex cache", true, true},
    {{"cpu_vertices", "0", "cpu_vertices.txt"}, "CPU vertex transform", true, true},
    {{"profile_seconds", "0", "profile_seconds.txt"}, "Profile CSV every second", true, true},
    {{"gpu_trace", "0", "gpu_trace.txt"}, "Renderer trace log", true, true},
};
constexpr p3p3ds::settings::Option kDumpEvery{"dump_every", "0", "dump_every.txt"};

p3p3ds::settings::IniText g_config;

std::string setting(const p3p3ds::settings::Option &option) {
    return p3p3ds::settings::resolve(option, g_config, [](std::string_view name) {
        return file_contents(std::string(kBase) + "/" + std::string(name));
    });
}
bool setting_on(std::string_view key) {
    for (const auto &s : kSettings)
        if (s.option.key == key) return p3p3ds::settings::parse_bool(setting(s.option)).value_or(false);
    return false;
}

// ---- Bottom screen (#156) ---------------------------------------------------
// CPU-drawn into the bottom framebuffer, which is single-buffered (as the
// libctru console set it up): only a changed picture is drawn and copied.
struct BottomScreen {
    std::unique_ptr<p3p3ds::ui::Font> text, title, mono;
    std::unique_ptr<p3p3ds::ui::BottomUi> ui;
    std::unique_ptr<p3p3ds::ui::Canvas> canvas;
    std::string message; // boot log
};
BottomScreen g_bottom;

void bottom_init() {
    gfxSetScreenFormat(GFX_BOTTOM, GSP_RGB565_OES);
    gfxSetDoubleBuffering(GFX_BOTTOM, false);
    gfxSwapBuffersGpu();
    gspWaitForVBlank();
    const ConsoleFont &console = consoleGetDefault()->font;
    auto bitmap = [&console] { return std::make_unique<p3p3ds::ui::BitmapFont>(console.gfx, console.asciiOffset, console.numChars); };
    g_bottom.mono = bitmap();
    // The system font (shared memory, mapped by libctru): A4 glyph sheets.
    CFNT_s *font = R_SUCCEEDED(fontEnsureMapped()) ? fontGetSystemFont() : nullptr;
    if (font != nullptr && font->finf.tglp != nullptr) {
        const TGLP_s *t = font->finf.tglp;
        p3p3ds::ui::SheetFontInfo info;
        info.sheets = t->sheetData;
        info.sheet_size = t->sheetSize;
        info.sheet_count = t->nSheets;
        info.sheet_width = t->sheetWidth;
        info.sheet_height = t->sheetHeight;
        info.format = t->sheetFmt;
        info.cell_width = t->cellWidth;
        info.cell_height = t->cellHeight;
        info.per_row = t->nRows;
        info.per_column = t->nLines;
        info.index = [font](char32_t cp) { return fontGlyphIndexFromCodePoint(font, static_cast<u32>(cp)); };
        info.width = [font](int index) {
            const charWidthInfo_s *w = fontGetCharWidthInfo(font, index);
            return p3p3ds::ui::SheetFontInfo::Width{w->left, w->glyphWidth, w->charWidth};
        };
        g_bottom.text = std::make_unique<p3p3ds::ui::SheetFont>(info, 15);
        g_bottom.title = std::make_unique<p3p3ds::ui::SheetFont>(info, 19);
    } else {
        g_bottom.text = bitmap();
        g_bottom.title = bitmap();
    }
    g_bottom.ui = std::make_unique<p3p3ds::ui::BottomUi>(*g_bottom.text, *g_bottom.title, *g_bottom.mono);
    g_bottom.canvas = std::make_unique<p3p3ds::ui::Canvas>(p3p3ds::ui::BottomUi::kWidth, p3p3ds::ui::BottomUi::kHeight);
}

// Draws the bottom screen if its picture changed; returns whether it did.
bool bottom_draw() {
    if (!g_bottom.ui || !g_bottom.ui->dirty()) return false;
    g_bottom.ui->render(*g_bottom.canvas);
    auto *fb = reinterpret_cast<std::uint16_t *>(gfxGetFramebuffer(GFX_BOTTOM, GFX_LEFT, nullptr, nullptr));
    g_bottom.canvas->copy_rotated(fb);
    GSPGPU_FlushDataCache(fb, p3p3ds::ui::BottomUi::kWidth * p3p3ds::ui::BottomUi::kHeight * 2u);
    return true;
}

// Boot log on the bottom screen, drawn at once.
void boot_log(const std::string &line) {
    g_bottom.message += line;
    if (!line.empty() && line.back() != '\n') g_bottom.message += '\n';
    g_bottom.ui->set_message(g_bottom.message);
    bottom_draw();
}

std::string tr(std::string_view key, std::string_view fallback) { return g_bottom.ui->tr(key, fallback); }

// "by <author> & contributors", the same on the boot screen and in Credits.
std::string by_line(std::string_view by_key) {
    return tr(by_key, "by") + " " + kAuthor + " " + tr("credits.contributors", "& contributors");
}

void bottom_settings() {
    std::vector<p3p3ds::ui::SettingItem> items;
    for (const auto &s : kSettings) {
        p3p3ds::ui::SettingItem item;
        item.key = std::string(s.option.key);
        item.label = s.label;
        item.value = setting_on(s.option.key);
        item.restart = s.restart;
        item.developer = s.developer;
        items.push_back(std::move(item));
    }
    g_bottom.ui->set_settings(std::move(items));
}

void bottom_credits() {
    g_bottom.ui->set_credits({
        tr("credits.subtitle", "Persona 3 Portable static recompilation"),
        by_line("credits.by"),
        "",
        "PSPRecomp: Jessica Natalia",
        "libctru, citro3d: devkitPro",
        "",
        "~" + tr("credits.legal", "Persona 3 Portable belongs to ATLUS. P3P3DS is not affiliated with ATLUS, SEGA, Sony or Nintendo. "
                                  "Play your own copy of the game."),
    });
    g_bottom.ui->set_build(std::string("build ") + P3P3DS_BUILD_ID);
}

// Save/load list dialogs of sceUtilitySavedata (the PSP draws them as system
// UI): shown on the bottom screen. D-Pad chooses, A confirms (Cross), B goes
// back (Circle); saving over an existing slot asks again. The game receives
// no buttons while the menu is open, nor until every button is released.
struct SaveMenu {
    bool active{}, confirm{}, dirty{}, suppress{};
    int cursor{};
};

// PARAM.SFO texts are UTF-8 (P3P writes the hero's name in full-width
// letters): the system font shows them as they are.
void draw_save_menu(const p3p3ds::hle::SavedataDialog &d, const SaveMenu &menu) {
    using Kind = p3p3ds::hle::SavedataDialog::Kind;
    p3p3ds::ui::SaveListView view;
    view.title = d.kind == Kind::Load ? tr("save.load", "Load game") : d.kind == Kind::Save ? tr("save.save", "Save game") : tr("save.delete", "Delete save");
    // Slots by number (P3P names them DATA00..DATA0f, DATA10..); the save's
    // detail line (date, place, level) tells the saves apart.
    for (const auto &s : d.slots)
        view.rows.push_back(s.exists ? (s.detail.empty() ? s.savedata_title : s.detail) : tr("save.empty", "- empty -"));
    view.cursor = menu.cursor;
    const auto &sel = d.slots[static_cast<std::size_t>(menu.cursor)];
    view.detail = sel.exists ? sel.detail : std::string();
    view.hint = menu.confirm ? tr("save.overwrite", "Overwrite this save?  A: yes  B: no")
                             : tr("save.hint", "Stick/D-Pad: choose  A: ok  B: back");
    g_bottom.ui->show_save_list(std::move(view));
}

// Handles one vblank of the menu. Returns true while it owns the input.
bool update_save_menu(p3p3ds::hle::SavedataUtility &sd, SaveMenu &menu) {
    const auto *d = sd.pending_dialog();
    if (d == nullptr) {
        if (menu.active) { menu.active = false; g_bottom.ui->hide_save_list(); }
        return false;
    }
    const int n = static_cast<int>(d->slots.size());
    if (!menu.active) {
        menu = SaveMenu{};
        menu.active = menu.dirty = menu.suppress = true;
        int best = -1; // start on the newest existing save
        for (int i = 0; i < n; ++i)
            if (d->slots[static_cast<std::size_t>(i)].exists &&
                (best < 0 || d->slots[static_cast<std::size_t>(i)].modified > d->slots[static_cast<std::size_t>(best)].modified)) best = i;
        menu.cursor = best < 0 ? 0 : best;
    }
    const u32 repeat = hidKeysDownRepeat(), pressed = hidKeysDown();
    if (!menu.confirm && (repeat & KEY_UP)) { menu.cursor = (menu.cursor + n - 1) % n; menu.dirty = true; }
    if (!menu.confirm && (repeat & KEY_DOWN)) { menu.cursor = (menu.cursor + 1) % n; menu.dirty = true; }
    const u32 confirm = g_nintendo_buttons ? KEY_A : KEY_B, back = g_nintendo_buttons ? KEY_B : KEY_A;
    if (pressed & confirm) {
        const bool overwrite = d->kind != p3p3ds::hle::SavedataDialog::Kind::Load && d->slots[static_cast<std::size_t>(menu.cursor)].exists;
        if (overwrite && !menu.confirm) { menu.confirm = true; menu.dirty = true; }
        else { sd.resolve(menu.cursor); menu.active = false; g_bottom.ui->hide_save_list(); return true; }
    }
    if (pressed & back) {
        if (menu.confirm) { menu.confirm = false; menu.dirty = true; }
        else { sd.resolve(-1); menu.active = false; g_bottom.ui->hide_save_list(); return true; }
    }
    if (menu.dirty) { draw_save_menu(*d, menu); menu.dirty = false; }
    return true;
}
std::uint64_t g_skip_presses = 0;

std::string g_marks; // autotest segment starts (report line "marks")

// Unattended runs (sdmc:/p3p3ds/autotest/, for measuring on hardware or in
// Azahar without anyone at the controls): input.txt is a vblank-keyed input
// script (core/include/p3p3ds/input.hpp) added to the buttons, savedata.txt a
// slot index chosen in every save/load list (no menu), stop.txt the vblank at
// which the run ends (report written, app closed), dump_every.txt as in
// sdmc:/p3p3ds/, and ms0/ the memory stick used instead of sdmc:/p3p3ds/ms0
// (so the player's own saves are not touched).
// input.txt may be split into segments by "@idle <N>" lines: a segment's
// times are relative to its own start, which waits until the host worker (large
// reads, decompression, save files) took no new job for N vblanks, i.e. the
// previous load finished. Routes then survive builds that load faster or slower.
// "@idle <N> align <D>" also waits until the game's last controller read
// (sceCtrlReadBuffer*) is D vblanks back, so taps fall on the same game frames
// at any CPU speed (the game reads every second vblank at 30 fps). The report's
// marks give each segment's start as seg<i>@<vblank>/<vblanks since that read>.
// Live mode (autotest/live/ exists; tools/live_play.py): the route comes in
// pieces. When a piece has been played the app pauses, writes the top screen to
// live/frame.bmp and its state to live/state.txt (last line "end"), and waits
// for live/cmd_<n>.txt, n = 1, 2, ...: more "@idle" segments, or "@stop". The
// pieces joined in order are an input.txt that replays the session, because
// both go through the same segments. The pause is hidden from pacing and from
// the virtual clock floor, but a load that ends during it took no guest time:
// begin a piece that follows a load with "@idle", not with a fixed wait.
struct AutotestSegment {
    std::uint64_t wait_idle{};   // vblanks without a new worker job before starting
    std::int64_t align{-1};      // required vblanks since the game's last controller read; -1: any
    std::uint64_t last_time{};   // last event time in the segment (relative)
    std::unique_ptr<p3p3ds::input::InputScript> script;
};
struct Autotest {
    bool active{};
    std::unique_ptr<p3p3ds::input::InputScript> script;
    std::vector<AutotestSegment> segments;
    std::size_t segment{};
    bool segment_started{};
    std::uint64_t segment_start{}, idle_vblanks{}, last_jobs{}, large_ticket{};
    int savedata_slot{-1};
    std::uint64_t stop_vblank{};
    std::string ms0;
    std::string live_dir;        // live mode when not empty
    unsigned live_seq{1};        // next cmd_<n>.txt
};

std::string read_text(const std::string &path) {
    std::string text;
    if (FILE *f = std::fopen(path.c_str(), "rb")) {
        char buf[4096];
        std::size_t n;
        while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) text.append(buf, n);
        std::fclose(f);
    }
    return text;
}

// "@idle N" segments (see AutotestSegment)
std::vector<AutotestSegment> parse_segments(const std::string &input) {
    std::vector<AutotestSegment> segments;
    {
        AutotestSegment current;
        std::string text;
        auto flush = [&] {
            current.script = std::make_unique<p3p3ds::input::InputScript>(p3p3ds::input::InputScript::parse(text));
            segments.push_back(std::move(current));
            current = AutotestSegment{};
            text.clear();
        };
        std::size_t pos = 0;
        while (pos < input.size()) {
            std::size_t end = input.find('\n', pos);
            if (end == std::string::npos) end = input.size();
            const std::string line = input.substr(pos, end - pos);
            pos = end + 1;
            if (line.rfind("@idle", 0) == 0) {
                flush();
                char *rest = nullptr;
                current.wait_idle = std::strtoull(line.c_str() + 5, &rest, 10);
                if (const char *al = std::strstr(rest, "align")) current.align = std::strtoll(al + 5, nullptr, 10);
                continue;
            }
            const std::uint64_t t = std::strtoull(line.c_str(), nullptr, 10);
            if (!line.empty() && std::isdigit(static_cast<unsigned char>(line[0]))) current.last_time = std::max(current.last_time, t);
            text += line;
            text += '\n';
        }
        flush();
    }
    return segments;
}

Autotest load_autotest() {
    Autotest a;
    std::error_code ec;
    const std::string dir = std::string(kBase) + "/autotest";
    if (std::filesystem::is_directory(dir + "/live", ec)) a.live_dir = dir + "/live";
    const std::string input = a.live_dir.empty() ? read_text(dir + "/input.txt") : std::string{};
    if (input.empty() && a.live_dir.empty()) return a;
    a.active = true;
    a.segments = parse_segments(input); // live: one empty segment, as a route that begins with "@idle" has
    a.savedata_slot = std::atoi(read_text(dir + "/savedata.txt").c_str());
    a.stop_vblank = std::strtoull(read_text(dir + "/stop.txt").c_str(), nullptr, 10);
    if (std::filesystem::is_directory(dir + "/ms0", ec)) a.ms0 = dir + "/ms0";
    return a;
}

void write_bmp(const char *path, const std::vector<std::uint8_t> &rgb, std::uint32_t w, std::uint32_t h) {
    FILE *f = std::fopen(path, "wb");
    if (!f) return;
    const std::uint32_t row = (w * 3u + 3u) & ~3u, size = 54u + row * h;
    std::uint8_t header[54] = {'B', 'M'};
    auto put32 = [&](int at, std::uint32_t v) { for (int i = 0; i < 4; ++i) header[at + i] = static_cast<std::uint8_t>(v >> (8 * i)); };
    put32(2, size); put32(10, 54); put32(14, 40); put32(18, w); put32(22, h);
    header[26] = 1; header[28] = 24; put32(34, row * h);
    std::fwrite(header, 1, sizeof header, f);
    std::vector<std::uint8_t> line(row, 0);
    for (std::uint32_t y = h; y-- > 0;) { // BMP rows bottom-up, BGR
        for (std::uint32_t x = 0; x < w; ++x) {
            const auto *p = &rgb[(static_cast<std::size_t>(y) * w + x) * 3u];
            line[x * 3u] = p[2]; line[x * 3u + 1u] = p[1]; line[x * 3u + 2u] = p[0];
        }
        std::fwrite(line.data(), 1, row, f);
    }
    std::fclose(f);
}

// Live mode: reports the state, waits for the next command and appends its
// segments. False when the run should end.
bool live_wait(Autotest &a, std::uint64_t vblank, bool in_battle, bool frame) {
    std::string error;
    for (;;) {
        if (FILE *f = std::fopen((a.live_dir + "/state.txt").c_str(), "wb")) {
            std::fprintf(f, "seq %u\nvblank %llu\nbattle %d\nframe %d\nmarks%s\n%s%s%send\n", a.live_seq - 1u,
                         static_cast<unsigned long long>(vblank), in_battle ? 1 : 0, frame ? 1 : 0, g_marks.c_str(),
                         error.empty() ? "" : "error ", error.c_str(), error.empty() ? "" : "\n");
            std::fclose(f);
        }
        const std::string path = a.live_dir + "/cmd_" + std::to_string(a.live_seq) + ".txt";
        std::string text;
        while ((text = read_text(path)).empty()) {
            if (!aptMainLoop()) return false;
            svcSleepThread(30'000'000);
        }
        ++a.live_seq;
        if (text.rfind("@stop", 0) == 0) return false;
        if (text.rfind("@idle", 0) != 0) { error = "a command must begin with @idle"; continue; }
        try {
            auto more = parse_segments(text);
            // more[0] is the empty text before the first "@idle".
            for (std::size_t i = 1; i < more.size(); ++i) a.segments.push_back(std::move(more[i]));
            return true;
        } catch (const std::exception &e) { error = e.what(); }
    }
}

std::string gpu_text() {
    if (g_gpu == nullptr) return {};
    const auto &g = g_gpu->gpu_stats();
    char buf[512];
    std::snprintf(buf, sizeof buf,
        "gpu    : draws %llu tris %llu skip %llu\n"
        "         tex %lu up %llu hit %llu rtt %llu\n"
        "         present gpu %llu cpu %llu same %llu\n"
        "         flush cmd %llu arena %llu w/draw %llu\n"
        "movie  : skip %llu rtt %llu merge %lluk>%lluk f%lluk\n"
        "texpack: %s up %llu %llu KiB %llu ms\n",
        static_cast<unsigned long long>(g.draws), static_cast<unsigned long long>(g.triangles),
        static_cast<unsigned long long>(g.skipped_prims), static_cast<unsigned long>(g.textures),
        static_cast<unsigned long long>(g.texture_uploads), static_cast<unsigned long long>(g.texture_hits),
        static_cast<unsigned long long>(g.target_textures), static_cast<unsigned long long>(g.gpu_presents),
        static_cast<unsigned long long>(g.cpu_presents), static_cast<unsigned long long>(g.skipped_presents),
        static_cast<unsigned long long>(g.command_flushes), static_cast<unsigned long long>(g.arena_flushes),
        static_cast<unsigned long long>(g.counted_draws != 0u ? g.command_words / g.counted_draws : 0u),
        static_cast<unsigned long long>(g_skip_presses), static_cast<unsigned long long>(g.cpu_to_target),
        static_cast<unsigned long long>(g.model_draws / 1000u), static_cast<unsigned long long>(g.model_batches / 1000u),
        static_cast<unsigned long long>(g.fast_draws / 1000u), g_texture_pack.empty() ? "off" : g_texture_pack.c_str(),
        static_cast<unsigned long long>(g.replaced_uploads), static_cast<unsigned long long>(g.replaced_bytes / 1024u),
        static_cast<unsigned long long>(ticks_to_s(g.replace_ticks) * 1000.0));
    const auto &c = g_gpu->vertex_cache_stats();
    char vc[192];
    std::snprintf(vc, sizeof vc, "vcache : %lu KiB %lu src hit %lluk\n         miss %lluk vol %lluk full %lluk\nruns   : %lluk draws in %lluk runs\n",
                  static_cast<unsigned long>(c.bytes / 1024u), static_cast<unsigned long>(c.entries),
                  static_cast<unsigned long long>(c.hits / 1000u), static_cast<unsigned long long>(c.misses / 1000u),
                  static_cast<unsigned long long>(c.volatile_skips / 1000u), static_cast<unsigned long long>(c.full / 1000u),
                  static_cast<unsigned long long>(g.run_draws / 1000u), static_cast<unsigned long long>(g.model_runs / 1000u));
    char cache[160];
    std::snprintf(cache, sizeof cache, "tex B  : active %lu deferred %lu peak deferred %lu evicted %llu visits %llu\n",
                  static_cast<unsigned long>(g.cache.active), static_cast<unsigned long>(g.cache.deferred),
                  static_cast<unsigned long>(g.cache.peak_deferred), static_cast<unsigned long long>(g.cache.evictions),
                  static_cast<unsigned long long>(g.cache.visits));
    return std::string(buf) + vc + cache;
}

TimeSample time_sample(const Stats &s, std::uint64_t guest_us) {
    TimeSample gap_part;
    if (g_audio_state != nullptr) {
        const auto &g = g_audio_state->gap_stats();
        gap_part.gaps = g.gaps; gap_part.gap_us = g.gap_us; gap_part.max_gap_us = g.max_gap_us; gap_part.joined = g.joined;
    }
    if (g_audio != nullptr) {
        const auto a = g_audio->stats();
        gap_part.knee = a.knee; gap_part.clipped = a.clipped; gap_part.fade_outs = a.fade_outs;
    }
    TimeSample t;
    t.wall = svcGetSystemTick() - s.run_start_ticks;
    t.present = s.present_ticks;
    t.idle = s.idle_ticks;
    t.ui = s.ui_ticks;
    if (g_gpu != nullptr) {
        const auto &g = g_gpu->gpu_stats();
        t.hash = g.hash_ticks;
        t.upload = g.upload_ticks;
        t.wait = g.wait_ticks;
        t.prep = g.prep_ticks;
        t.vertex = g.vertex_ticks;
        t.uniform = g.uniform_ticks;
        t.submit = g.submit_ticks;
        t.fill = g.fill_ticks;
        t.pica = g.pica_ticks;
        t.pica_frames = g.pica_frames;
        t.splits = g.splits;
        t.prep_draws = g.prep_draws;
        t.prep_draws16 = g.prep_draws16;
        t.pica_vertices = g.pica_vertices; t.skin_vertices = g.skin_vertices; t.uniform_sets = g.uniform_sets;
        t.cmd_words = g.cmd_words; t.rt_binds = g.rt_binds; t.gpu_draws = g.draws;
        t.lit_vertices = g.lit_vertices; t.light_terms = g.light_terms;
        for (int i = 0; i < 3; ++i) { t.vp_wait[i] = g.vp_wait[i]; t.vp_frames[i] = g.vp_frames[i]; }
        t.arena_peak = g.arena_peak; t.index_peak = g.index_peak; t.cmd_peak = g.cmd_peak_words;
        for (int i = 0; i < 2; ++i) { t.lf_wait[i] = g.lf_wait[i]; t.lf_frames[i] = g.lf_frames[i]; }
        t.fast_light_terms = g.fast_light_terms;
        t.skipped_frames = g.skipped_frames; t.gpu_busy_ticks = g.gpu_busy_ticks; t.gpu_frames_done = g.gpu_frames_done;
        if (g_async != nullptr) {
            const auto &a = g_async->async_stats();
            t.gpu_busy = a.busy.load(std::memory_order_relaxed);
            t.gpu_wait = a.drain_wait + a.full_wait;
        }
        const auto &c = g_gpu->vertex_cache_stats();
        t.vc_hits = static_cast<double>(c.hits);
        t.vc_uses = static_cast<double>(c.hits + c.misses + c.volatile_skips + c.full);
    }
    t.guest_us = static_cast<double>(guest_us);
    // Profile counters are in system ticks (see profile_ticks).
    t.hle_ns = static_cast<double>(psprecomp::runtime_profile().hle_ns) * kNsPerTick;
    t.hle_calls = static_cast<double>(psprecomp::runtime_profile().hle_calls);
    t.render_ns = static_cast<double>(p3p3ds::host_profile().render_ns) * kNsPerTick;
    t.pump_ns = static_cast<double>(p3p3ds::host_profile().ge_pump_ns) * kNsPerTick;
    t.ge_commands = static_cast<double>(p3p3ds::host_profile().ge_commands);
    t.io_ns = static_cast<double>(p3p3ds::host_profile().io_ns) * kNsPerTick;
    t.io_bytes = static_cast<double>(p3p3ds::host_profile().io_bytes);
    t.vblanks = s.frames;
    t.game_frames = s.game_frames;
    t.gaps = gap_part.gaps; t.gap_us = gap_part.gap_us; t.max_gap_us = gap_part.max_gap_us;
    t.knee = gap_part.knee; t.clipped = gap_part.clipped; t.joined = gap_part.joined; t.fade_outs = gap_part.fade_outs;
    return t;
}

// Shares of wall time between two samples, in seconds. AOT is everything
// outside HLE calls (translated game code and dispatch); GE (display lists
// and the PICA200 backend), file reads (io), present, idle (pacing sleep: the
// game was ahead of real time) and ui (report) all run inside HLE calls and
// are subtracted from it.
struct Split { double wall, aot, hle, ge, io, present, idle, ui; };
Split split_of(const TimeSample &a, const TimeSample &b) {
    Split s{};
    s.wall = ticks_to_s(b.wall - a.wall);
    s.ge = (b.render_ns - a.render_ns) / 1e9;
    s.io = (b.io_ns - a.io_ns) / 1e9;
    s.present = ticks_to_s(b.present - a.present);
    s.idle = ticks_to_s(b.idle - a.idle);
    s.ui = ticks_to_s(b.ui - a.ui);
    if (psprecomp::runtime_profile().enabled) {
        const double hle = (b.hle_ns - a.hle_ns) / 1e9;
        s.aot = s.wall - hle;
        s.hle = hle - s.ge - s.io - s.present - s.idle - s.ui;
    } else {
        s.aot = std::max(0.0, s.wall - s.ge - s.io - s.present - s.idle - s.ui);
        s.hle = 0.0;
    }
    return s;
}

// One line per split, then what GE time went to; with draws, the GPU
// renderer's steps per draw (the rest of GE is display-list execution).
std::string split_text(const char *label, const TimeSample &a, const TimeSample &b, bool draws = false) {
    const Split s = split_of(a, b);
    if (s.wall <= 0) return {};
    auto pct = [&s](double v) { return 100.0 * v / s.wall; };
    char buf[320];
    if (psprecomp::runtime_profile().enabled) {
        std::snprintf(buf, sizeof buf,
            "%s: speed %3.0f%%  (%% of time)\n"
            " aot %2.0f hle %2.0f ge %2.0f io %2.0f pres %2.0f idle %2.0f\n"
            " ge: hash %.1f tex %.1f wait %.1f ui %.1f\n",
            label, 100.0 * (b.guest_us - a.guest_us) / 1e6 / s.wall, pct(s.aot), pct(s.hle), pct(s.ge), pct(s.io), pct(s.present), pct(s.idle),
            pct(ticks_to_s(b.hash - a.hash)), pct(ticks_to_s(b.upload - a.upload)), pct(ticks_to_s(b.wait - a.wait)), pct(s.ui));
    } else {
        std::snprintf(buf, sizeof buf,
            "%s: speed %3.0f%%  (%% of time)\n"
            " cpu %2.0f ge %2.0f io %2.0f pres %2.0f idle %2.0f\n"
            " ge: hash %.1f tex %.1f wait %.1f ui %.1f\n",
            label, 100.0 * (b.guest_us - a.guest_us) / 1e6 / s.wall, pct(s.aot), pct(s.ge), pct(s.io), pct(s.present), pct(s.idle),
            pct(ticks_to_s(b.hash - a.hash)), pct(ticks_to_s(b.upload - a.upload)), pct(ticks_to_s(b.wait - a.wait)), pct(s.ui));
    }
    std::string text = buf;
    if (draws) {
        std::snprintf(buf, sizeof buf, " draw: prep %.1f vtx %.1f unif %.1f sub %.1f\n", pct(ticks_to_s(b.prep - a.prep)),
                      pct(ticks_to_s(b.vertex - a.vertex)), pct(ticks_to_s(b.uniform - a.uniform)), pct(ticks_to_s(b.submit - a.submit)));
        text += buf;
        // fill: model vertices into the arena (cache copy or unpack), part of vtx.
        const double uses = b.vc_uses - a.vc_uses;
        if (g_gpu != nullptr && !g_gpu->vertex_cache_enabled())
            std::snprintf(buf, sizeof buf, " vtx: fill %.1f cache off\n", pct(ticks_to_s(b.fill - a.fill)));
        else
            std::snprintf(buf, sizeof buf, " vtx: fill %.1f cache hit %.0f%%\n", pct(ticks_to_s(b.fill - a.fill)),
                          uses > 0 ? 100.0 * (b.vc_hits - a.vc_hits) / uses : 0.0);
        text += buf;
        // GE worker on core 2: its busy share, and how long the game's thread
        // waited for it (sceGeDrawSync; counted in hle above). draw: and vtx:
        // are the worker's steps when it is on.
        if (g_async != nullptr)
            std::snprintf(buf, sizeof buf, " gpu thd: busy %.0f wait %.1f\n", pct(ticks_to_s(b.gpu_busy - a.gpu_busy)),
                          pct(ticks_to_s(b.gpu_wait - a.gpu_wait)));
        else
            std::snprintf(buf, sizeof buf, " gpu thd: off\n");
        text += buf;
    }
    return text;
}

// The three HLE imports with the most time since the previous call, as
// "name:ms/calls" separated by spaces (inclusive time: a wait that sleeps or
// presents counts that too).
std::string top_imports(const psprecomp::Runtime &rt) {
    static std::unordered_map<std::uint64_t, std::pair<std::uint64_t, std::uint64_t>> previous;
    struct Delta { const psprecomp::RuntimeProfile::Import *import; std::uint64_t ns, calls; };
    std::vector<Delta> deltas;
    for (const auto &[key, import] : psprecomp::runtime_profile().imports) {
        auto &prev = previous[key];
        if (import.ns > prev.first) deltas.push_back({&import, import.ns - prev.first, import.calls - prev.second});
        prev = {import.ns, import.calls};
    }
    const std::size_t n = std::min<std::size_t>(3u, deltas.size());
    std::partial_sort(deltas.begin(), deltas.begin() + static_cast<std::ptrdiff_t>(n), deltas.end(),
                      [](const Delta &x, const Delta &y) { return x.ns > y.ns; });
    std::string out;
    for (std::size_t i = 0; i < n; ++i) {
        const auto &d = deltas[i];
        char nid[16];
        std::snprintf(nid, sizeof nid, "%08lX", static_cast<unsigned long>(d.import->nid));
        const std::string name = rt.nids().resolve(d.import->library, d.import->nid).value_or(d.import->library + "_" + nid);
        char buf[160];
        std::snprintf(buf, sizeof buf, "%s%s:%.0f/%llu", out.empty() ? "" : " ", name.c_str(), static_cast<double>(d.ns) * kNsPerTick / 1e6,
                      static_cast<unsigned long long>(d.calls));
        out += buf;
    }
    return out;
}

void log_second(const TimeSample &a, const TimeSample &b, const psprecomp::Runtime &rt) {
    if (!g_seconds_log) return;
    const Split s = split_of(a, b);
    if (s.wall <= 0) return;
    auto pct = [&s](double v) { return 100.0 * v / s.wall; };
    const double gpu_busy_pct = pct(ticks_to_s(b.gpu_busy - a.gpu_busy));
    const double gpu_wait_pct = pct(ticks_to_s(b.gpu_wait - a.gpu_wait));
    const auto astats = g_audio != nullptr ? g_audio->stats() : p3p3ds::n3ds::NdspAudioStats{};
    const std::string imports = psprecomp::runtime_profile().per_import ? top_imports(rt) : std::string{};
    std::fprintf(g_seconds_log, "%.1f,%.2f,%.2f,%llu,%llu,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.1f,%.1f,%.0f,%llu,%.1f,%.1f,%d,%.1f,%llu,%llu,%d,%.0f,%llu,%.1f,%.1f,%.1f,%.1f,%llu,%.1f,%.1f,%d,%d,%.2f,%llu,%.2f,%llu,%.2f,%llu,%.0f,%.0f,%.1f,%d,%d,%.2f,%llu,%.2f,%llu,%.1f,%llu,%.1f,%.1f,%llu,%llu,%llu,%llu,%llu,%llu,%.1f,%.1f,%s\n",
                 ticks_to_s(b.wall), b.guest_us / 1e6,
                 s.wall, static_cast<unsigned long long>(b.vblanks - a.vblanks), static_cast<unsigned long long>(b.game_frames - a.game_frames),
                 pct(s.aot), pct(s.hle), pct(s.ge), pct(s.io), pct(s.present), pct(s.idle), pct(s.ui), (b.io_bytes - a.io_bytes) / 1024.0,
                 b.hle_calls - a.hle_calls, 100.0 * (b.guest_us - a.guest_us) / 1e6 / s.wall,
                 gpu_busy_pct, gpu_wait_pct, static_cast<double>(astats.current_rate_hz),
                 static_cast<unsigned long long>(astats.underruns), pct((b.pump_ns - a.pump_ns) / 1e9),
                 (b.ge_commands - a.ge_commands) / 1000.0 / s.wall, g_gpu != nullptr && g_gpu->split_on() ? 1 : 0,
                 b.pica_frames > a.pica_frames ? ticks_to_s(b.pica - a.pica) * 1000.0 / static_cast<double>(b.pica_frames - a.pica_frames) : 0.0,
                 static_cast<unsigned long long>(b.pica_frames - a.pica_frames), static_cast<unsigned long long>(b.splits - a.splits),
                 g_gpu != nullptr ? g_gpu->probe() : 0,
                 b.prep_draws > a.prep_draws ? 100.0 * static_cast<double>(b.prep_draws16 - a.prep_draws16) / static_cast<double>(b.prep_draws - a.prep_draws) : 0.0,
                 static_cast<unsigned long long>(b.gpu_draws - a.gpu_draws), (b.pica_vertices - a.pica_vertices) / 1000.0,
                 (b.skin_vertices - a.skin_vertices) / 1000.0, (b.uniform_sets - a.uniform_sets) / 1000.0,
                 (b.cmd_words - a.cmd_words) / 1000.0, static_cast<unsigned long long>(b.rt_binds - a.rt_binds),
                 (b.lit_vertices - a.lit_vertices) / 1000.0, (b.light_terms - a.light_terms) / 1000.0,
                 g_gpu != nullptr && g_gpu->native_requested() ? 1 : 0, g_gpu != nullptr ? g_gpu->viewport_clip_mode() : 0,
                 b.vp_frames[0] > a.vp_frames[0] ? ticks_to_s(b.vp_wait[0] - a.vp_wait[0]) * 1000.0 / static_cast<double>(b.vp_frames[0] - a.vp_frames[0]) : 0.0,
                 static_cast<unsigned long long>(b.vp_frames[0] - a.vp_frames[0]),
                 b.vp_frames[1] > a.vp_frames[1] ? ticks_to_s(b.vp_wait[1] - a.vp_wait[1]) * 1000.0 / static_cast<double>(b.vp_frames[1] - a.vp_frames[1]) : 0.0,
                 static_cast<unsigned long long>(b.vp_frames[1] - a.vp_frames[1]),
                 b.vp_frames[2] > a.vp_frames[2] ? ticks_to_s(b.vp_wait[2] - a.vp_wait[2]) * 1000.0 / static_cast<double>(b.vp_frames[2] - a.vp_frames[2]) : 0.0,
                 static_cast<unsigned long long>(b.vp_frames[2] - a.vp_frames[2]),
                 b.arena_peak / 1024.0, b.index_peak / 1024.0, b.cmd_peak / 1000.0,
                 g_gpu != nullptr && g_gpu->pipeline_requested() ? 1 : 0, g_gpu != nullptr ? g_gpu->fast_lights_mode() : 0,
                 b.lf_frames[0] > a.lf_frames[0] ? ticks_to_s(b.lf_wait[0] - a.lf_wait[0]) * 1000.0 / static_cast<double>(b.lf_frames[0] - a.lf_frames[0]) : 0.0,
                 static_cast<unsigned long long>(b.lf_frames[0] - a.lf_frames[0]),
                 b.lf_frames[1] > a.lf_frames[1] ? ticks_to_s(b.lf_wait[1] - a.lf_wait[1]) * 1000.0 / static_cast<double>(b.lf_frames[1] - a.lf_frames[1]) : 0.0,
                 static_cast<unsigned long long>(b.lf_frames[1] - a.lf_frames[1]),
                 (b.fast_light_terms - a.fast_light_terms) / 1000.0,
                 static_cast<unsigned long long>(b.gaps - a.gaps), (b.gap_us - a.gap_us) / 1000.0, b.max_gap_us / 1000.0,
                 static_cast<unsigned long long>(b.knee - a.knee), static_cast<unsigned long long>(b.clipped - a.clipped),
                 static_cast<unsigned long long>(b.joined - a.joined), static_cast<unsigned long long>(b.fade_outs - a.fade_outs),
                 static_cast<unsigned long long>(b.skipped_frames - a.skipped_frames),
                 static_cast<unsigned long long>(b.gpu_frames_done - a.gpu_frames_done),
                 b.gpu_frames_done > a.gpu_frames_done ? ticks_to_s(b.gpu_busy_ticks - a.gpu_busy_ticks) * 1000.0 / static_cast<double>(b.gpu_frames_done - a.gpu_frames_done) : 0.0,
                 g_gpu != nullptr ? static_cast<double>(g_gpu->gpu_cost_ms()) : 0.0,
                 imports.c_str());
    static int flush_div = 0;
    if (++flush_div >= 5) {
        flush_div = 0;
        std::fflush(g_seconds_log);
        if (g_stall_log) std::fflush(g_stall_log);
        if (g_tex_log) std::fflush(g_tex_log);
    }
}

// Cumulative counters at the drained point of each presented vblank (after the
// pre-APT drain, before the next present is posted: the GE worker is idle, so
// its counters are stable). Two consecutive marks bound one vblank period.
FrameMark frame_mark(const Stats &s, std::uint64_t guest_us) {
    FrameMark m;
    m.tick = svcGetSystemTick();
    m.idle = s.idle_ticks;
    m.present = s.present_ticks;
    m.ui = s.ui_ticks;
    const auto &profile = p3p3ds::host_profile();
    m.io = profile.io_ns;
    m.io_bytes = profile.io_bytes;
    m.render = profile.render_ns;
    m.pump = profile.ge_pump_ns;
    m.ge_commands = profile.ge_commands;
    m.ge_callbacks = profile.ge_callback_ns;
    m.ge_window = profile.ge_window_ns;
    m.pre_apt = g_pre_apt_drain_ticks;
    m.worker_wait = g_worker_retry_wait_ticks;
    m.apt = g_apt_ticks;
    m.upload_log = g_upload_log_ticks;
    if (g_host_worker != nullptr) {
        const auto &worker = g_host_worker->stats();
        m.worker_submitted = worker.jobs;
        m.worker_completed = g_host_worker->completed_jobs();
        m.worker_retries = worker.retries;
        m.worker_busy = worker.busy.load(std::memory_order_relaxed);
    }
    if (g_async != nullptr) {
        const auto &a = g_async->async_stats();
        m.drain = a.drain_wait;
        m.full = a.full_wait;
        m.gpu_busy = a.busy.load(std::memory_order_relaxed);
    }
    if (g_gpu != nullptr) {
        const auto &g = g_gpu->gpu_stats();
        m.hash = g.hash_ticks;
        m.upload = g.upload_ticks;
        m.g_wait = g.wait_ticks; m.g_prep = g.prep_ticks; m.g_vertex = g.vertex_ticks; m.g_uniform = g.uniform_ticks;
        m.g_submit = g.submit_ticks; m.g_draws = g.draws; m.g_fast = g.fast_draws;
        m.pica = g.pica_ticks; m.splits = g.splits;
    }
    m.guest_us = guest_us;
    if (g_audio != nullptr) {
        m.und = g_audio->underrun_count();
        m.aud = g_audio->audible_underrun_count();
    }
    return m;
}

// sdmc:/p3p3ds/sample_ra.txt "<from vblank> <to vblank>" (diagnostics): a
// core-2 thread samples the guest's $ra and pc about every 0.5 ms inside that
// window. In a leaf loop $ra is its caller's return address, so the hot callee
// is the jal before it. Counts go to sdmc:/p3p3ds/ra_samples.csv at the end.
struct RaSampler {
    struct Sample { std::uint32_t seq, phase, ra, block, gpu; };
    static constexpr std::size_t kMaxSamples = 200000u;
    std::atomic<bool> quit{false};
    const volatile std::uint32_t *ra{};
    const p3p3ds::hle::ThreadManager *threads{};
    std::vector<std::pair<std::uint64_t, std::uint64_t>> windows; // vblank [from, to)
    std::vector<Sample> samples;
};
RaSampler *g_ra_sampler = nullptr;
Thread g_ra_thread = nullptr;
void ra_sampler_main(void *) {
    auto &s = *g_ra_sampler;
    bool in = false;
    while (!s.quit.load(std::memory_order_relaxed)) {
        // Outside the windows it hardly runs: 2000 wakeups a second slowed
        // core 2's background jobs enough to change a scripted run.
        svcSleepThread(in ? 500000 : 10000000);
        const std::uint64_t v = s.threads->vblank_count(); // racy read: window edges are approximate
        in = false;
        for (const auto &[from, to] : s.windows) in = in || (v >= from && v < to);
        if (in && s.samples.size() < RaSampler::kMaxSamples)
            s.samples.push_back({g_frame_seq.load(std::memory_order_relaxed), psp_host_phase, *s.ra, psp_host_block, p3p_gpu_phase});
    }
}
// Slow-frame sampler (sdmc:/p3p3ds/sample_slow.txt): a core-1 thread records the guest's
// $ra and HLE phase every ~1 ms into a small ring; log_frame keeps the samples of vblank
// periods in which the game's own work (busy minus GE sync wait) exceeded 30 ms. Written to
// sdmc:/p3p3ds/ra_slow.csv at exit: which game code runs when the game itself is slow.
struct SlowSampler {
    struct Sample { std::uint32_t vblank, ra, phase; };
    static constexpr std::size_t kRing = 1024u, kMaxKept = 400000u;
    std::array<Sample, kRing> ring{};
    std::atomic<std::uint32_t> head{0};
    std::atomic<bool> quit{false};
    const volatile std::uint32_t *ra{};
    const p3p3ds::hle::ThreadManager *threads{};
    std::vector<Sample> kept;
    std::uint64_t slow_periods{};
    std::uint32_t last_kept_vblank{};
};
SlowSampler *g_slow = nullptr;
Thread g_slow_thread = nullptr;
void slow_sampler_main(void *) {
    auto &s = *g_slow;
    while (!s.quit.load(std::memory_order_relaxed)) {
        svcSleepThread(1000000);
        const std::uint32_t i = s.head.load(std::memory_order_relaxed);
        s.ring[i % SlowSampler::kRing] = {static_cast<std::uint32_t>(s.threads->vblank_count()), *s.ra, psp_host_phase};
        s.head.store(i + 1u, std::memory_order_release);
    }
}
// Main thread: keep the ring's samples for vblanks (first, last].
void keep_slow_samples(std::uint64_t first, std::uint64_t last) {
    auto &s = *g_slow;
    ++s.slow_periods;
    const std::uint32_t head = s.head.load(std::memory_order_acquire);
    const std::uint32_t n = std::min<std::uint32_t>(head, SlowSampler::kRing - 16u);
    const std::uint64_t lo = std::max<std::uint64_t>(first, s.last_kept_vblank); // not twice
    for (std::uint32_t k = head - n; k != head && s.kept.size() < SlowSampler::kMaxKept; ++k) {
        const auto &x = s.ring[k % SlowSampler::kRing];
        if (x.vblank > lo && x.vblank <= last) s.kept.push_back(x);
    }
    s.last_kept_vblank = static_cast<std::uint32_t>(last);
}
void stop_slow_sampler() {
    if (g_slow == nullptr) return;
    g_slow->quit.store(true, std::memory_order_relaxed);
    if (g_slow_thread != nullptr) { threadJoin(g_slow_thread, U64_MAX); threadFree(g_slow_thread); g_slow_thread = nullptr; }
    if (FILE *f = std::fopen("sdmc:/p3p3ds/ra_slow.csv", "w")) {
        std::fprintf(f, "vblank,ra,phase\n");
        for (const auto &x : g_slow->kept)
            std::fprintf(f, "%lu,%lx,%lx\n", static_cast<unsigned long>(x.vblank), static_cast<unsigned long>(x.ra),
                         static_cast<unsigned long>(x.phase));
        std::fclose(f);
    }
    delete g_slow;
    g_slow = nullptr;
}

void stop_ra_sampler() {
    if (g_ra_sampler == nullptr) return;
    g_ra_sampler->quit.store(true, std::memory_order_relaxed);
    if (g_ra_thread != nullptr) { threadJoin(g_ra_thread, U64_MAX); threadFree(g_ra_thread); g_ra_thread = nullptr; }
    if (FILE *f = std::fopen("sdmc:/p3p3ds/ra_samples.csv", "w")) {
        std::fprintf(f, "seq,phase,ra,block,gpu\n");
        for (const auto &x : g_ra_sampler->samples)
            std::fprintf(f, "%lu,%lx,%lx,%lx,%lu\n", static_cast<unsigned long>(x.seq), static_cast<unsigned long>(x.phase),
                         static_cast<unsigned long>(x.ra), static_cast<unsigned long>(x.block), static_cast<unsigned long>(x.gpu));
        std::fclose(f);
    }
    delete g_ra_sampler;
    g_ra_sampler = nullptr;
}

// Texture conversions since the last call; the GE worker must be idle.
void write_upload_log(u64 run_start, std::uint64_t vblank) {
    if (g_tex_log == nullptr || g_gpu == nullptr) return;
    g_gpu->take_upload_log(g_upload_records);
    const double wall = ticks_to_s(svcGetSystemTick() - run_start);
    const auto ms = [](std::uint32_t ticks) { return ticks_to_s(ticks) * 1000.0; };
    for (const auto &r : g_upload_records)
        std::fprintf(g_tex_log, "%.2f,%llu,%llu,%08lx,%lu,%lu,%lu,%lu,%u,%u,%u,%lu,%016llx,%.2f,%.2f,%.2f,%lu,%lu,%llu\n", wall,
                     static_cast<unsigned long long>(vblank), static_cast<unsigned long long>(r.frame),
                     static_cast<unsigned long>(r.address), static_cast<unsigned long>(r.width), static_cast<unsigned long>(r.height),
                     static_cast<unsigned long>(r.format), static_cast<unsigned long>(r.clut_format), static_cast<unsigned>(r.swizzled),
                     static_cast<unsigned>(r.path), static_cast<unsigned>(r.changed), static_cast<unsigned long>(r.bytes),
                     static_cast<unsigned long long>(r.hash), ms(r.hash_ticks), ms(r.decode_ticks), ms(r.tile_ticks),
                     static_cast<unsigned long>(r.cached_textures), static_cast<unsigned long>(r.cached_bytes / 1024u),
                     static_cast<unsigned long long>(g_gpu->gpu_stats().cache.evictions));
}

// One stalls.csv line for a vblank period whose non-sleep time reached 34 ms
// (a 30 fps frame has 33.3 ms; the audio queue holds ~70 ms) or during which an underrun was counted.
// guest_sync = drain_wait outside the pre-APT drain (sceGeListSync/DrawSync);
// pump includes renderer submission, queue waits, and finish callbacks. Keep
// it separate from the legacy rest estimate since those timings can overlap.
// Worker busy time is published on completion and can cover earlier periods.
void log_frame(const FrameMark &a, const FrameMark &b, std::uint64_t vblank, u64 run_start, double ahead_us) {
    const auto ms = [](u64 ticks) { return ticks_to_s(ticks) * 1000.0; };
    const double period = ms(b.tick - a.tick);
    const double busy = period - ms(b.idle - a.idle);
    if (busy < 34.0 && b.und == a.und && b.aud == a.aud) return; // over the 30 fps budget
    const double io = ms(b.io - a.io), ge = ms(b.render - a.render), pre_apt = ms(b.pre_apt - a.pre_apt);
    const double guest_sync = ms((b.drain - a.drain) - (b.pre_apt - a.pre_apt)), full = ms(b.full - a.full);
    const double present = ms(b.present - a.present), ui = ms(b.ui - a.ui);
    if (g_slow != nullptr && busy - guest_sync > 30.0) // the game's own work, not GE waits
        keep_slow_samples(vblank - static_cast<std::uint64_t>(period / (1000.0 / 60.0) + 1.5), vblank);
    std::fprintf(g_stall_log, "%.2f,%.3f,%llu,%.1f,%.1f,%.1f,%.1f,%.0f,%.1f,%.1f,%.1f,%.1f,%.1f,%.1f,%.1f,%.1f,%.1f,%.1f,%llu,%llu"
                 ",%.2f,%llu,%.2f,%.2f,%llu,%llu,%llu,%llu,%.2f,%.2f,%.2f,%lu,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%llu,%llu,%d,%.2f,%llu\n",
                 ticks_to_s(b.tick - run_start), static_cast<double>(b.guest_us) / 1e6,
                 static_cast<unsigned long long>(vblank), period, busy,
                 static_cast<double>(b.guest_us - a.guest_us) / 1000.0, io,
                 static_cast<double>(b.io_bytes - a.io_bytes) / 1024.0, ge, pre_apt, guest_sync, full, present, ui,
                 ms(b.hash - a.hash), ms(b.upload - a.upload),
                 busy - io - ge - pre_apt - guest_sync - full - present - ui, ahead_us / 1000.0,
                 static_cast<unsigned long long>(b.und), static_cast<unsigned long long>(b.aud),
                 ms(b.pump - a.pump), static_cast<unsigned long long>(b.ge_commands - a.ge_commands),
                 ms(b.ge_callbacks - a.ge_callbacks), ms(b.worker_wait - a.worker_wait),
                 static_cast<unsigned long long>(b.worker_submitted - a.worker_submitted),
                 static_cast<unsigned long long>(b.worker_completed - a.worker_completed),
                 static_cast<unsigned long long>(b.worker_submitted - b.worker_completed),
                 static_cast<unsigned long long>(b.worker_retries - a.worker_retries),
                 ms(b.worker_busy - a.worker_busy), ms(b.apt - a.apt), ms(b.upload_log - a.upload_log),
                 static_cast<unsigned long>(g_frame_seq.load(std::memory_order_relaxed)), ms(b.ge_window - a.ge_window),
                 ms(b.gpu_busy - a.gpu_busy), ms(b.g_wait - a.g_wait), ms(b.g_prep - a.g_prep), ms(b.g_vertex - a.g_vertex),
                 ms(b.g_uniform - a.g_uniform), ms(b.g_submit - a.g_submit), static_cast<unsigned long long>(b.g_draws - a.g_draws),
                 static_cast<unsigned long long>(b.g_fast - a.g_fast), g_gpu != nullptr && g_gpu->split_on() ? 1 : 0,
                 ms(b.pica - a.pica), static_cast<unsigned long long>(b.splits - a.splits));
}

std::string audio_summary_line() {
    if (g_audio_disabled_by_file) return "audio  : off (disabled)\n";
    if (g_audio == nullptr) return "audio  : off\n";
    const auto a = g_audio->stats();
    char buf[160];
    if (!a.enabled) {
        std::snprintf(buf, sizeof buf, "audio  : off (0x%08lx)\n", static_cast<unsigned long>(a.init_result));
        return buf;
    }
    std::snprintf(buf, sizeof buf, "audio  : on c%d buf %llu nz %llu drop %llu\n", a.core,
                  static_cast<unsigned long long>(a.submitted_buffers),
                  static_cast<unsigned long long>(a.nonzero_buffers),
                  static_cast<unsigned long long>(a.dropped_frames));
    return buf;
}

std::string audio_detail_text() {
    if (g_audio == nullptr || g_audio_disabled_by_file) return {};
    const auto a = g_audio->stats();
    if (!a.enabled) return {};
    char buf[160];
    std::snprintf(buf, sizeof buf, "audio  : late %llu lim %llu und %llu ndsp %lu peak %lu rate %.0f aud %llu\n",
                  static_cast<unsigned long long>(a.late_frames),
                  static_cast<unsigned long long>(a.clipped),
                  static_cast<unsigned long long>(a.underruns),
                  static_cast<unsigned long>(a.ndsp_dropped_frames),
                  static_cast<unsigned long>(a.peak),
                  static_cast<double>(a.current_rate_hz),
                  static_cast<unsigned long long>(a.audible_underruns));
    return buf;
}

std::string profile_text(const Stats &s) {
    if (s.run_start_ticks == 0 || g_samples.empty()) return {};
    const TimeSample start{}; // the run started with every counter at zero
    std::string text = split_text("last 10s", g_samples.front(), g_samples.back(), true);
    text += split_text("run avg ", start, g_samples.back());
    char buf[96];
    const double interp_pct = 100.0 * ticks_to_s(p3p3ds::host_profile().interpreter_ns) / ticks_to_s(g_samples.back().wall);
    if (psprecomp::runtime_profile().enabled) {
        std::snprintf(buf, sizeof buf, "hle    : %llu calls  interp %.1f%%\n",
                      static_cast<unsigned long long>(psprecomp::runtime_profile().hle_calls), interp_pct);
    } else {
        std::snprintf(buf, sizeof buf, "hle    : off (profile.txt)  interp %.1f%%\n", interp_pct);
    }
    const auto &n = p3p3ds::hle::native_override_stats();
    char native[256];
    std::snprintf(native, sizeof native, "native : layla %s %08lx calls %llu %llu KiB hand %llu chk %llu bad %llu"
                  " wk %llu p%lx held %lu matrix chk %llu bad %llu map %s %llu/%llu/%llu\n",
                  n.layla_enabled ? "on" : "off", static_cast<unsigned long>(n.layla_code_hash),
                  static_cast<unsigned long long>(n.layla_calls), static_cast<unsigned long long>(n.layla_bytes / 1024u),
                  static_cast<unsigned long long>(n.layla_handovers), static_cast<unsigned long long>(n.layla_checked),
                  static_cast<unsigned long long>(n.layla_mismatches), static_cast<unsigned long long>(n.layla_on_worker),
                  static_cast<unsigned long>(n.layla_thread_priority), static_cast<unsigned long>(n.layla_held_threads),
                  static_cast<unsigned long long>(psprecomp::matrix_checked),
                  static_cast<unsigned long long>(psprecomp::matrix_mismatches),
                  n.minimap_enabled ? "on" : "off", static_cast<unsigned long long>(n.minimap_calls),
                  static_cast<unsigned long long>(n.minimap_rewrites), static_cast<unsigned long long>(n.minimap_skipped));
    char worker[128] = "";
    if (g_host_worker != nullptr) {
        const auto &w = g_host_worker->stats();
        std::snprintf(worker, sizeof worker, "worker : %s jobs %llu inline %llu retries %llu busy %.1f s\n",
                      g_host_worker->threaded() ? "core2" : "off", static_cast<unsigned long long>(w.jobs),
                      static_cast<unsigned long long>(w.inline_jobs), static_cast<unsigned long long>(w.retries),
                      ticks_to_s(w.busy.load(std::memory_order_relaxed)));
    }
    std::string marks = "marks  :";
    for (const auto v : p3p3ds::hle::power_clock_vblanks()) marks += " clock@" + std::to_string(v);
    marks += g_marks + "\n";
    return text + buf + native + "walk   : paced steps " + std::to_string(psprecomp::field_stride_updates) + "\n"
           + worker + marks + audio_detail_text() + gpu_text();
}

std::string report_text(const Stats &s, const psprecomp::Runtime &rt, p3p3ds::KernelState &k) {
    const u64 now = osGetTime();
    const double wall = static_cast<double>(now - s.start_ms) / 1000.0;
    const double guest = static_cast<double>(k.threads().now()) / 1e6;
    char buf[2048];
    std::snprintf(buf, sizeof buf,
        "P3P3DS - Persona 3 Portable (ULUS-10512)\n"
        "static recompilation port\n"
        "by %s\n"
        "build %s\n"
        "report : %lu written (%lu snap)\n"
        "status : %s\n"
        "fps    : %.1f game frames/s (%.0f vblank/s)\n"
        "speed  : %.0f%% of real time\n"
        "guest  : %.1f s   wall: %.1f s   clock floor: %llu\n"
        "frames : %llu   vblank: %llu\n"
        "input  : %08lx\npad    : %d,%d -> %d,%d field %s\n"
        "attack : %u accelerated updates, %u faster model steps, last window %.2f s\n"
        "app mem: %lu KiB used / %lu KiB\n"
        "heap   : %lu KiB in use (run start %lu, peak %lu)\n"
        "linear : %lu KiB free (lowest %lu)  sd max %lu ms\n"
        "cores  : %s\n"
        "%s"
        "iso    : %s\n"
        "stop   : %s\n",
        kAuthor, P3P3DS_BUILD_ID, static_cast<unsigned long>(g_report_writes.load(std::memory_order_relaxed)),
        static_cast<unsigned long>(g_snapshot_writes.load(std::memory_order_relaxed)),
        s.status.c_str(), s.fps, s.vblank_rate, wall > 0 ? 100.0 * guest / wall : 0.0, guest, wall,
        static_cast<unsigned long long>(k.threads().time_floor_advances()),
        static_cast<unsigned long long>(s.frames), static_cast<unsigned long long>(k.threads().vblank_count()),
        static_cast<unsigned long>(s.buttons), s.raw_x, s.raw_y, s.psp_x, s.psp_y,
        s.field_pad_tuned ? "tuned" : "original",
        s.attack_updates, psprecomp::attack_motion_steps, s.last_attack_window_s,
        static_cast<unsigned long>(app_memory().used / 1024u), static_cast<unsigned long>(app_memory().size / 1024u),
        static_cast<unsigned long>(s.heap_now / 1024u), static_cast<unsigned long>(s.heap_at_start / 1024u),
        static_cast<unsigned long>(s.heap_peak / 1024u),
        static_cast<unsigned long>(s.linear_now / 1024u),
        static_cast<unsigned long>((s.linear_lowest == 0xFFFFFFFFu ? s.linear_now : s.linear_lowest) / 1024u),
        static_cast<unsigned long>(g_report_write_max_ms.load(std::memory_order_relaxed)), s.cores.c_str(),
        audio_summary_line().c_str(), s.iso.c_str(),
        rt.stopped() ? rt.stop_reason().c_str() : "-");
    return std::string(buf) + profile_text(s);
}

// Settings changed in the Settings tab (a small file, written by the report
// writer like the report so the game does not wait for the card).
void write_config(const std::string &text) {
    if (FILE *f = std::fopen("sdmc:/p3p3ds/config.ini", "w")) {
        std::fputs(text.c_str(), f);
        std::fclose(f);
    }
}

void write_report(const std::string &text) {
    const u64 start = osGetTime();
    if (FILE *f = std::fopen("sdmc:/p3p3ds/report.txt", "w")) {
        std::fputs(text.c_str(), f);
        std::fclose(f);
    }
    const auto ms = static_cast<std::uint32_t>(osGetTime() - start);
    if (ms > g_report_write_max_ms.load(std::memory_order_relaxed)) g_report_write_max_ms.store(ms, std::memory_order_relaxed);
    g_report_writes.fetch_add(1u, std::memory_order_relaxed);
}

void append_snapshot(const std::string &text) {
    const u64 start = osGetTime();
    if (FILE *f = std::fopen("sdmc:/p3p3ds/snapshots.txt", "a")) {
        std::fputs(text.c_str(), f);
        std::fclose(f);
    }
    const auto ms = static_cast<std::uint32_t>(osGetTime() - start);
    if (ms > g_report_write_max_ms.load(std::memory_order_relaxed)) g_report_write_max_ms.store(ms, std::memory_order_relaxed);
    g_snapshot_writes.fetch_add(1u, std::memory_order_relaxed);
}

// During play report.txt is written by a thread of its own on core 0 below
// the game's priority: on a slow SD card one rewrite took about 3 s (user
// report, 0.3.0: `ui` 60 % of the time, 36 % speed) and the game stood still
// for it every 5 s. The writer's file-system request blocks only the writer,
// but the game's ISO reads still share the card with it (issue #71: freezes
// every 5 s with `sd max 2656 ms`, none with 78 ms on the same card), so it
// writes only on request unless report_live.txt asks for every 5 s.
struct ReportWriter {
    LightLock lock;
    LightEvent wake;
    std::string pending, config; // report.txt, config.ini
    std::deque<std::string> pending_snapshots;
    bool has_pending{}, has_config{}, quit{};
    Thread thread{};
};
ReportWriter g_report_writer;

void report_writer_main(void *) {
    auto &w = g_report_writer;
    for (;;) {
        LightEvent_Wait(&w.wake);
        LightLock_Lock(&w.lock);
        const bool quit = w.quit;
        std::string text, config;
        if (w.has_pending) { text.swap(w.pending); w.has_pending = false; }
        std::deque<std::string> snaps;
        if (!w.pending_snapshots.empty()) snaps.swap(w.pending_snapshots);
        const bool has_config = w.has_config;
        if (has_config) { config.swap(w.config); w.has_config = false; }
        LightLock_Unlock(&w.lock);
        if (!text.empty()) write_report(text);
        if (has_config) write_config(config);
        for (const auto &snap : snaps) append_snapshot(snap);
        if (quit) return;
    }
}

void start_report_writer() {
    auto &w = g_report_writer;
    LightLock_Init(&w.lock);
    LightEvent_Init(&w.wake, RESET_ONESHOT);
    s32 priority = 0x30;
    svcGetThreadPriority(&priority, CUR_THREAD_HANDLE);
    w.thread = threadCreate(report_writer_main, nullptr, 16u << 10, std::min<s32>(priority + 1, 0x3F), 0, false);
}

// Without the thread (creation failed) the report is written here, as before.
void post_report(const std::string &text) {
    auto &w = g_report_writer;
    if (w.thread == nullptr) { write_report(text); return; }
    LightLock_Lock(&w.lock);
    w.pending = text; // a newer report replaces one not yet written
    w.has_pending = true;
    LightLock_Unlock(&w.lock);
    LightEvent_Signal(&w.wake);
}

void post_snapshot(const std::string &report, const std::string &snapshot) {
    auto &w = g_report_writer;
    if (w.thread == nullptr) {
        write_report(report);
        append_snapshot(snapshot);
        return;
    }
    LightLock_Lock(&w.lock);
    w.pending = report;
    w.has_pending = true;
    if (w.pending_snapshots.size() < 64u) w.pending_snapshots.push_back(snapshot);
    LightLock_Unlock(&w.lock);
    LightEvent_Signal(&w.wake);
}

void post_config(const std::string &text) {
    auto &w = g_report_writer;
    if (w.thread == nullptr) { write_config(text); return; }
    LightLock_Lock(&w.lock);
    w.config = text;
    w.has_config = true;
    LightLock_Unlock(&w.lock);
    LightEvent_Signal(&w.wake);
}

void stop_report_writer() {
    auto &w = g_report_writer;
    if (w.thread == nullptr) return;
    LightLock_Lock(&w.lock);
    w.quit = true;
    LightLock_Unlock(&w.lock);
    LightEvent_Signal(&w.wake);
    threadJoin(w.thread, U64_MAX);
    threadFree(w.thread);
    w.thread = nullptr;
}

std::string find_iso() {
    std::error_code ec;
    for (const auto &e : std::filesystem::directory_iterator(kBase, ec)) {
        auto ext = e.path().extension().string();
        std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        // macOS leaves a "._name.iso" metadata file next to a copied image on FAT cards.
        if (e.is_regular_file(ec) && ext == ".iso" && !e.path().filename().string().starts_with("._")) return e.path().string();
    }
    return {};
}

void wait_exit(const std::string &message) {
    g_bottom.ui->set_message(message + "\n\n" + tr("exit.start", "Press START to exit."));
    bottom_draw();
    while (aptMainLoop()) {
        hidScanInput();
        if (hidKeysDown() & KEY_START) break;
        gspWaitForVBlank();
    }
}
} // namespace

int main(int argc, char **argv) {
    osSetSpeedupEnable(true); // New 3DS: 804 MHz + L2 cache
    // Arguments from the Homebrew Launcher network loader (3dslink app.3dsx log):
    // "log" creates the empty sdmc:/p3p3ds/profile_seconds.txt switch, which stays
    // for later launches; "nolog" removes it.
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "log") == 0) {
            if (FILE *f = std::fopen("sdmc:/p3p3ds/profile_seconds.txt", "a")) std::fclose(f);
        } else if (std::strcmp(argv[i], "nolog") == 0) {
            std::remove("sdmc:/p3p3ds/profile_seconds.txt");
        }
    }
    gfxInitDefault();
    bottom_init();
    romfsInit();
    std::cout.rdbuf(nullptr); // runtime diagnostics on std::cout are discarded on 3DS
    g_config = p3p3ds::settings::IniText::parse(file_contents(std::string(kBase) + "/config.ini").value_or(""));
    g_nintendo_buttons = setting_on("nintendo_buttons");
    g_stick_assist = setting_on("stick_assist");
    g_fast_battle = setting_on("fast_battle");
    g_fast_walk = setting_on("fast_walk");
    bottom_settings();
    bottom_credits();

    Stats stats;
    Autotest autotest;
    stats.start_ms = stats.last_report_ms = stats.last_fps_ms = osGetTime();
    boot_log(by_line("boot.by") + "\nbuild " + P3P3DS_BUILD_ID + "\n\n" + tr("boot.loading", "Loading..."));
    stats.cores = probe_cores();
    boot_log("cores: " + stats.cores);

    stats.iso = find_iso();
    if (stats.iso.empty()) {
        wait_exit(tr("boot.no_iso", "No .iso found in sdmc:/p3p3ds/.\nCopy your Persona 3 Portable (ULUS-10512) image there."));
        romfsExit(); gfxExit(); return 0;
    }

    const auto mem_line = [] {
        char buf[256];
        const struct mallinfo mi = mallinfo();
        std::snprintf(buf, sizeof buf,
                      "app mem: %lu KiB / %lu KiB\nheap: %lu KiB  in use: %lu KiB\nlinear free: %lu KiB\n"
                      "failed alloc: %lu bytes from %p\n",
                      static_cast<unsigned long>(app_memory().used / 1024u), static_cast<unsigned long>(app_memory().size / 1024u),
                      static_cast<unsigned long>(envGetHeapSize() / 1024u),
                      static_cast<unsigned long>(mi.uordblks / 1024u),
                      static_cast<unsigned long>(linearSpaceFree() / 1024u),
                      static_cast<unsigned long>(g_failed_alloc_bytes), g_failed_alloc_caller);
        return std::string(buf);
    };
    boot_log(mem_line());
    write_report("booting\n" + mem_line());

    // Guest RAM (32 MiB) and kernel state are the largest heap allocations.
    std::unique_ptr<psprecomp::Runtime> rt_owner;
    std::unique_ptr<p3p3ds::KernelState> kernel_owner;
    try {
        rt_owner = std::make_unique<psprecomp::Runtime>();
        kernel_owner = std::make_unique<p3p3ds::KernelState>();
    } catch (const std::exception &e) {
        const auto text = std::string("Out of memory creating the runtime\n(") + e.what() + ")\n" + mem_line();
        write_report(text);
        wait_exit(text);
        romfsExit(); gfxExit(); return 0;
    }
    auto &rt = *rt_owner;
    auto &kernel = *kernel_owner;
    auto hid = std::make_shared<HidSource>();
    std::unique_ptr<p3p3ds::n3ds::NdspAudioOutput> audio_out;
    std::vector<FramePacingSample> frame_pacing;
    std::uint64_t pacing_from{}, pacing_to{};
    std::string fatal;
    std::string stage = "load eboot";
    try {
        std::uint32_t entry{};
        std::error_code ec;
        {
            // Release the ROMFS file after copying its segments and metadata into the runtime.
            const auto elf = psprecomp::Elf32Image::from_file("romfs:/eboot.elf");
            entry = elf.runtime_entry();
            (void)elf.load_and_relocate(rt.memory());
            stats.field_pad_tuned = g_stick_assist && psprecomp::tune_field_pad(rt.memory());
            const auto module = elf.find_module_info(rt.memory());
            if (!module) throw std::runtime_error("missing module info");
            const auto sp = p3p3ds::profile::stack_top - 0x100;
            rt.memory().zero(p3p3ds::profile::stack_top - p3p3ds::profile::stack_size, p3p3ds::profile::stack_size);
            rt.cpu().gpr[28] = module->gp; rt.cpu().gpr[29] = sp; rt.cpu().gpr[26] = sp;
            rt.cpu().gpr[31] = p3p3ds::hle::ThreadManager::kThreadReturnSentinel;
            stage = "register AOT";
            boot_log(tr("boot.aot", "Registering AOT code..."));
            psprecomp::register_generated_functions(rt);

            stage = "mount iso";
            kernel.umd().set_medium_present(true);
            kernel.io().mount("disc0:", std::make_shared<p3p3ds::vfs::IsoFileSystem>(stats.iso));
            autotest = load_autotest();
            const std::string ms0 = autotest.ms0.empty() ? std::string(kBase) + "/ms0" : autotest.ms0;
            std::filesystem::create_directories(ms0, ec);
            std::filesystem::create_directories(std::string(kBase) + "/mods", ec);
            kernel.io().mount("ms0:", std::make_shared<p3p3ds::vfs::HostFileSystem>(ms0), true);
            kernel.savedata().root = ms0 + "/PSP/SAVEDATA";
            // Read-only and unchanged while the game runs: lookups cached (vfs.hpp).
            kernel.io().alias(p3p3ds::profile::kModPrefix, std::make_shared<p3p3ds::vfs::HostFileSystem>(std::string(kBase) + "/mods", true));
            p3p3ds::profile::mods::install(rt, kernel);
            kernel.threads().init_root_thread("root", entry, sp, module->gp);
            std::set<std::uint32_t> stubs;
            std::vector<std::tuple<std::string, std::uint32_t, std::uint32_t>> imports;
            for (const auto &import : elf.scan_imports(rt.memory(), *module)) {
                stubs.insert(import.stub_address);
                imports.emplace_back(import.library, import.nid, import.stub_address);
            }
            kernel.modules().set_host_imports(std::move(imports));
            kernel.threads().set_import_stubs(std::move(stubs));
        }
        stage = "register HLE";
        p3p3ds::hle::register_all_hle_modules(rt, kernel);
        kernel.display().double_wait_count = [&rt, &stats, phase = 0u, attack_phase = 0u, attack_start = u64{},
            playback = p3p3ds::profile::battle::AttackPlayback{}](std::uint32_t caller) mutable {
            using namespace p3p3ds::profile::battle;
            // fast_battle off: every wait as the game asks (two vblanks).
            if (caller != kFrameWaitReturn || !g_fast_battle) {
                psprecomp::attack_motion_work = 0;
                attack_phase = phase = 0;
                return 2u;
            }
            const auto work = rt.memory().load32(kBattleWork);
            psprecomp::attack_motion_work = playback.active(rt.memory(), work) ? work : 0;
            if (psprecomp::attack_motion_work) {
                // Nine waits per twenty updates, half the previous attack budget.
                ++stats.attack_updates;
                if (!attack_start) attack_start = svcGetSystemTick();
                attack_phase += 9;
                if (attack_phase < 20) return 0u;
                attack_phase -= 20;
                return 1u;
            }
            attack_phase = 0;
            if (attack_start) {
                stats.last_attack_window_s = ticks_to_s(svcGetSystemTick() - attack_start);
                attack_start = 0;
            }
            return shorten_frame_wait(phase, caller, work != 0) ? 1u : 2u;
        };
        // Native versions of hot game routines (profiles/p3p/config/native_overrides.hpp);
        // native_code = 0 (or no_native.txt): off, for A/B; native_check: compare with the AOT code on every call.
        if (setting_on("native_code")) {
            const bool check = setting_on("native_check");
            psprecomp::matrix_check_enabled = check;
            p3p3ds::hle::register_native_overrides(rt, check, &kernel);
        }
        static p3p3ds::Interpreter interpreter;
        p3p3ds::install_interpreter_fallback(&interpreter);
        kernel.input().source = hid;
        hid->memory = &rt.memory();
        stage = "init gpu";
        bool hle_profile = false;
        if (FILE *f = std::fopen("sdmc:/p3p3ds/profile.txt", "r")) { hle_profile = true; std::fclose(f); }
        bool time_draws = hle_profile;
        if (FILE *f = std::fopen("sdmc:/p3p3ds/profile_draws.txt", "r")) { time_draws = true; std::fclose(f); }
        p3p3ds::host_profile().time_draws = time_draws;
        auto gpu = std::make_unique<p3p3ds::n3ds::GpuRenderer>();
        gpu->set_draw_timing(time_draws);
        g_gpu = gpu.get();
        gpu->set_vertex_options(setting_on("cpu_vertices"), setting_on("vertex_cache"));
        // Tartarus minimap one texel per pixel at 400x240 (whole-pixel offset that
        // keeps its bottom-left corner where the 400/480 x 240/272 scaling puts it).
        if (p3p3ds::hle::native_override_stats().minimap_enabled) {
            namespace nat = p3p3ds::profile::native;
            const float ax = nat::kMinimapAnchor[0], ay = nat::kMinimapAnchor[1];
            gpu->set_pixel_exact({nat::kMinimapTfltMarker, nat::kMinimapRect[0], nat::kMinimapRect[1], nat::kMinimapRect[2],
                                  nat::kMinimapRect[3], std::round(ax * 400.0f / 480.0f) - ax, std::round(ay * 240.0f / 272.0f) - ay});
        }
        if (FILE *f = std::fopen("sdmc:/p3p3ds/gpu_split.txt", "r")) {
            char word[8] = {};
            if (std::fgets(word, sizeof word, f) != nullptr)
                g_split_mode = std::strncmp(word, "off", 3) == 0 ? 0 : std::strncmp(word, "ab", 2) == 0 ? 2 : 1;
            std::fclose(f);
        }
        if (FILE *f = std::fopen("sdmc:/p3p3ds/gpu_probe.txt", "r")) {
            char word[8] = {};
            g_probe_shader = std::fgets(word, sizeof word, f) != nullptr && std::strncmp(word, "shader", 6) == 0;
            g_probe = true;
            g_split_mode = 0;
            std::fclose(f);
        }
        g_gpu->set_split(g_split_mode == 1);
        // sdmc:/p3p3ds/draw_cost.txt: time every draw of 40 heavy frames (GpuRenderer::set_capture);
        // "all" captures without waiting for a heavy frame (Azahar does not model GPU time).
        if (FILE *f = std::fopen("sdmc:/p3p3ds/draw_cost.txt", "r")) {
            char word[8] = {};
            const bool all = std::fgets(word, sizeof word, f) != nullptr && std::strncmp(word, "all", 3) == 0;
            std::fclose(f);
            if (FILE *out = std::fopen("sdmc:/p3p3ds/draw_cost.csv", "w")) {
                std::fputs("frame,idx,ms,prim,n,through,weights,tex,tw,th,tfmt,blend,ztest,zwrite,light,fb\n", out);
                g_gpu->set_capture(out, 40u, all ? 0u : SYSCLOCK_ARM11 / 100u);
            }
        }
        if (FILE *f = std::fopen("sdmc:/p3p3ds/gpu_native.txt", "r")) {
            char word[8] = {};
            if (std::fgets(word, sizeof word, f) != nullptr)
                g_native_mode = std::strncmp(word, "off", 3) == 0 ? 0 : std::strncmp(word, "ab", 2) == 0 ? 2 : 1;
            std::fclose(f);
        }
        g_gpu->set_native(g_native_mode == 1);
        if (FILE *f = std::fopen("sdmc:/p3p3ds/gpu_pipe.txt", "r")) {
            char word[8] = {};
            if (std::fgets(word, sizeof word, f) != nullptr)
                g_pipe_mode = std::strncmp(word, "off", 3) == 0 ? 0 : std::strncmp(word, "ab", 2) == 0 ? 2 : 1;
            std::fclose(f);
        }
        g_gpu->set_pipeline(g_pipe_mode == 1);
        // sdmc:/p3p3ds/gpu_skip.txt: "off" disables adaptive frame skipping (GpuRenderer::
        // set_frame_skip, frame overlap only); default on.
        int skip = 1; // "force": every other frame (tests)
        if (FILE *f = std::fopen("sdmc:/p3p3ds/gpu_skip.txt", "r")) {
            char word[8] = {};
            if (std::fgets(word, sizeof word, f) != nullptr)
                skip = std::strncmp(word, "off", 3) == 0 ? 0 : std::strncmp(word, "force", 5) == 0 ? 2 : 1;
            std::fclose(f);
        }
        g_gpu->set_frame_skip(skip);
        // sdmc:/p3p3ds/gpu_light.txt: "on" uses the shorter directional-light path
        // (GpuRenderer::set_fast_lights), "ab" every other frame; else off.
        if (FILE *f = std::fopen("sdmc:/p3p3ds/gpu_light.txt", "r")) {
            char word[8] = {};
            if (std::fgets(word, sizeof word, f) != nullptr)
                g_gpu->set_fast_lights(std::strncmp(word, "on", 2) == 0 ? 1 : std::strncmp(word, "ab", 2) == 0 ? 2 : 0);
            std::fclose(f);
        }
        // sdmc:/p3p3ds/gpu_viewport.txt: viewport clipped to the scissor rectangle
        // (GpuRenderer::set_viewport_clip) by default (about 18.1 -> 9.4 ms
        // GPU wait per frame on hardware). "off", "fb" (no saving), "abc" (tests).
        g_gpu->set_viewport_clip(1);
        if (FILE *f = std::fopen("sdmc:/p3p3ds/gpu_viewport.txt", "r")) {
            char word[8] = {};
            if (std::fgets(word, sizeof word, f) != nullptr)
                g_gpu->set_viewport_clip(std::strncmp(word, "off", 3) == 0   ? 0
                                         : std::strncmp(word, "fb", 2) == 0  ? 2
                                         : std::strncmp(word, "abc", 3) == 0 ? 3
                                                                             : 1);
            std::fclose(f);
        }
        // Texture pack (#23): sdmc:/p3p3ds/textures/{index.bin,textures.bin}, made
        // from a PPSSPP pack by `p3p-texpack build` (tools/texpack).
        {
            std::string error;
            if (std::shared_ptr<const p3p3ds::ge::TexturePack> pack = p3p3ds::ge::TexturePack::open("sdmc:/p3p3ds/textures", error)) {
                g_texture_pack = std::to_string(pack->size()) + " textures";
                gpu->set_texture_pack(std::move(pack));
            } else if (error.find("cannot open sdmc:/p3p3ds/textures/index.bin") == std::string::npos) {
                g_texture_pack = error; // a pack is there but unusable
            }
        }
        // gpu_trace: presents and screen-space draws of the first 1,200
        // presents (about 20 s) to sdmc:/p3p3ds/gpu_trace.log.
        // A number V in sdmc:/p3p3ds/gpu_trace.txt starts the trace at vblank V instead.
        if (setting_on("gpu_trace")) {
            unsigned from = 0, count = 0;
            if (FILE *f = std::fopen("sdmc:/p3p3ds/gpu_trace.txt", "r")) {
                if (std::fscanf(f, "%u %u", &from, &count) < 1) from = 0;
                if (count != 0u) g_trace_presents = count; // optional "V N": N presents
                std::fclose(f);
            }
            if (from == 0u) gpu->set_trace(std::fopen("sdmc:/p3p3ds/gpu_trace.log", "w"), 1200u);
            else g_trace_vblank = from;
        }
        // GE back end on core 2 when the probe found a parallel core 2;
        // gpu_thread = 0 keeps it on the game's thread (A/B runs).
        const bool gpu_thread = stats.cores.rfind("core2 ok", 0) == 0 && setting_on("gpu_thread");
        if (gpu_thread) {
            p3p3ds::ge::WorkerHooks hooks;
            hooks.start = start_gpu_thread;
            hooks.join = join_gpu_thread;
            hooks.pause = gpu_pause;
            hooks.clock = profile_ticks;
            LightEvent_Init(&g_gpu_wake, RESET_ONESHOT);
            hooks.sleep = gpu_sleep;
            hooks.wake = gpu_wake;
            auto async = std::make_unique<p3p3ds::ge::AsyncRenderer>(std::move(gpu), 1536u << 10, std::move(hooks));
            if (async->threaded()) {
                g_async = async.get();
                // ge_async (default on, #160): display lists run on core 2 as well
                // (#150). Azahar first battle: 77 % speed with #158 against 68 %
                // with only the renderer there.
                if (setting_on("ge_async")) kernel.ge().run_lists_on(g_async);
            }
            kernel.ge().set_renderer(std::move(async));
        } else {
            kernel.ge().set_renderer(std::move(gpu));
        }
        // Legacy sdmc:/p3p3ds/no_ge_thread.txt also keeps lists on the game's thread (A/B runs).
        if (g_async != nullptr) {
            if (FILE *f = std::fopen("sdmc:/p3p3ds/no_ge_thread.txt", "r")) {
                std::fclose(f);
                kernel.ge().run_lists_on(nullptr);
            }
        }
        stats.cores += g_async == nullptr ? ", GE on core0" : kernel.ge().lists_on_worker() ? ", GE+lists on core2" : ", GE on core2";
        // sdmc:/p3p3ds/no_host_worker.txt keeps large reads synchronous (A/B runs).
        bool host_worker = stats.cores.rfind("core2 ok", 0) == 0;
        if (FILE *f = std::fopen("sdmc:/p3p3ds/no_host_worker.txt", "r")) { host_worker = false; std::fclose(f); }
        if (host_worker) {
            p3p3ds::HostWorkerHooks hooks;
            hooks.start = start_host_thread;
            hooks.join = join_host_thread;
            hooks.signal = host_signal;
            hooks.idle_wait = host_idle_wait;
            hooks.retry_wait = host_retry_wait;
            kernel.io().worker().start(std::move(hooks), profile_ticks);
        }
        g_host_worker = &kernel.io().worker();
        stats.cores += kernel.io().worker().threaded() ? ", io on core2" : ", io sync";
        rt.memory().vram_write_observer = [](std::uint32_t address, std::size_t bytes) { gpu_note_cpu_write(address, bytes); };

        stage = "init audio";
        audio_out = std::make_unique<p3p3ds::n3ds::NdspAudioOutput>();
        g_audio = audio_out.get();
        g_audio_state = &kernel.audio();
        g_audio_disabled_by_file = false;
        if (!setting_on("audio")) { // audio = 0 (or no_audio.txt)
            g_audio_disabled_by_file = true;
        } else if (audio_out->init(stats.cores.rfind("core2 ok", 0) == 0)) {
            // Late sound buffers continue their stream (no silence holes when the game thread
            // runs long); the output lags the game clock by the same amount so they still arrive
            // in time. sdmc:/p3p3ds/audio_lag_ms.txt overrides kAudioLagMs (0 restores the old
            // behaviour).
            std::uint32_t lag_ms = kAudioLagMs;
            if (FILE *f = std::fopen("sdmc:/p3p3ds/audio_lag_ms.txt", "r")) {
                unsigned v = 0;
                if (std::fscanf(f, "%u", &v) == 1 && v <= 200u) lag_ms = v;
                std::fclose(f);
            }
            kernel.audio().set_catch_up(static_cast<std::uint64_t>(lag_ms) * 1000u);
            audio_out->set_lag_frames(static_cast<std::uint64_t>(lag_ms) * 44100u / 1000u);
            g_audio_lag_ms = lag_ms;
            kernel.audio().set_sink([&audio_out, &kernel](unsigned, std::uint64_t start_us, const std::vector<std::int16_t> &stereo) {
                audio_out->push(start_us, stereo, kernel.threads().now());
            });
        }

        // Unattended runs keep their own dump_every.txt (autotest folder).
        {
            const std::string dump_spec = autotest.active
                ? file_contents(std::string(kBase) + "/autotest/dump_every.txt").value_or("0")
                : setting(kDumpEvery);
            unsigned long long every = 0, from = 0, to = 0;
            int pos = 0;
            if (std::sscanf(dump_spec.c_str(), "%llu%n", &every, &pos) == 1 && every > 0) {
                stats.dump_every = every;
                const char *rest = dump_spec.c_str() + pos;
                unsigned n = 0;
                int adv = 0;
                while (n < 4u && std::sscanf(rest, "%llu %llu%n", &from, &to, &adv) == 2) {
                    stats.dump_from[n] = from;
                    stats.dump_to[n] = to;
                    ++n;
                    rest += adv;
                }
                if (n != 0u) stats.dump_windows = n;
                std::filesystem::create_directories(std::string(kBase) + "/frames", ec);
            }
        }
        stats.report_live = setting_on("report_live");
        if (FILE *f = std::fopen("sdmc:/p3p3ds/time_floor.txt", "r")) {
            double slack_ms = 33.0;
            if (std::fscanf(f, "%lf", &slack_ms) == 1 && slack_ms >= 0.0) g_time_floor.slack_us = slack_ms * 1000.0;
            std::fclose(f);
        }
        kernel.threads().set_time_floor(&guest_time_floor, nullptr);
        boot_log("Virtual clock floor: real time - " + std::to_string(static_cast<long long>(g_time_floor.slack_us / 1000.0)) + " ms");
        if (FILE *f = std::fopen("sdmc:/p3p3ds/frame_pacing.txt", "r")) {
            unsigned long long from{}, to{};
            const bool valid = std::fscanf(f, "%llu %llu", &from, &to) == 2 && to > from && to - from <= 65536u;
            std::fclose(f);
            if (valid) {
                frame_pacing.reserve(static_cast<std::size_t>(to - from));
                pacing_from = from;
                pacing_to = to;
            }
        }
        if (setting_on("profile_seconds")) {
            g_seconds_log = std::fopen("sdmc:/p3p3ds/profile_seconds.csv", "w");
            if (g_seconds_log)
                std::fputs("wall_s,guest_s,span_s,vblanks,game_frames,aot_pct,hle_pct,ge_pct,io_pct,present_pct,idle_pct,ui_pct,io_kib,hle_calls,speed_pct,"
                           "gpu_busy_pct,gpu_wait_pct,audio_rate_hz,audio_underruns,pump_pct,ge_kcmd,split,pica_ms,pica_frames,splits,probe,fb16_pct,pica_draws,vert_k,skin_vert_k,unif_k,cmd_kw,rt_binds,lit_vert_k,light_term_k,native,vp_mode,vp0_wait_ms,vp0_frames,vp1_wait_ms,vp1_frames,vp2_wait_ms,vp2_frames,arena_peak_kib,index_peak_kib,cmd_peak_kw,pipe,lf_mode,lf0_wait_ms,lf0_frames,lf1_wait_ms,lf1_frames,fast_term_k,audio_gaps,audio_gap_ms,audio_max_gap_ms,limited_samples,clipped_samples,audio_joined,audio_fade_outs,skipped_frames,gpu_frames,gpu_busy_ms_per_frame,gpu_cost_ms,top_imports_ms_calls\n",
                           g_seconds_log);
            psprecomp::runtime_profile().per_import = hle_profile && (g_seconds_log != nullptr);
            if (g_seconds_log) g_stall_log = std::fopen("sdmc:/p3p3ds/stalls.csv", "w");
            if (g_stall_log)
                std::fputs("wall_s,guest_s,vblank,period_ms,busy_ms,guest_ms,io_ms,io_kib,ge_ms,pre_apt_drain_ms,guest_sync_ms,"
                           "queue_full_ms,present_ms,ui_ms,tex_hash_ms,tex_upload_ms,rest_ms,ahead_ms,underruns,audible_underruns,"
                           "pump_ms,ge_commands,ge_callback_ms,worker_retry_sleep_ms,worker_submitted,worker_completed,"
                           "worker_pending,worker_retries,worker_completed_job_ms,apt_ms,texture_log_ms,seq,ge_window_ms,gpu_busy_ms,g_wait_ms,g_prep_ms,g_vertex_ms,g_uniform_ms,g_submit_ms,g_draws,g_fast,split,pica_ms,splits\n",
                           g_stall_log);
            if (g_seconds_log) g_tex_log = std::fopen("sdmc:/p3p3ds/textures.csv", "w");
            if (g_tex_log) {
                std::fputs("wall_s,vblank,frame,address,width,height,format,clut_format,swizzled,path,changed,bytes,hash,"
                           "hash_ms,decode_ms,tile_ms,cached_textures,cached_kib,evicted_total\n",
                           g_tex_log);
                if (g_gpu != nullptr) g_gpu->set_upload_log(true);
            }
        }
        bool fast_io = true;
        if (FILE *f = std::fopen("sdmc:/p3p3ds/umd_latency.txt", "r")) { fast_io = false; std::fclose(f); }
        kernel.io().set_fast_io(fast_io);

        stats.status = "running";
        // Profiling clock: raw system ticks (one SVC, no 64-bit division as in
        // steady_clock), converted to seconds only when the report is built.
        // Per-HLE-call timing is opt-in (profile.txt / profile_seconds.txt) so
        // battle scenes skip ~50k svcGetSystemTick() calls per game second.
        psprecomp::runtime_profile().clock = profile_ticks;
        psprecomp::runtime_profile().ns_per_unit = kNsPerTick;
        p3p3ds::host_profile().clock = profile_ticks;
        p3p3ds::host_profile().ns_per_unit = kNsPerTick;
        { // the cost one clock read adds to a timed scope (median of 9 batches)
            u64 costs[9];
            for (auto &c : costs) {
                const u64 t0 = svcGetSystemTick();
                for (int i = 0; i < 16; ++i) (void)svcGetSystemTick();
                c = (svcGetSystemTick() - t0) / 17u;
            }
            std::sort(std::begin(costs), std::end(costs));
            p3p3ds::host_profile().clock_cost = costs[4];
        }
        psprecomp::runtime_profile().enabled = hle_profile;
        p3p3ds::host_profile().enabled = true;
        stats.run_start_ticks = svcGetSystemTick();
        sample_memory(stats);
        stats.heap_at_start = stats.heap_now;
        // on_vblank fires once per guest vblank wait, several times per virtual
        // vblank (5,808 calls for 1,854 vblanks in Azahar): present once per vblank.
        std::uint64_t last_presented_vblank = ~0ull;
        SaveMenu save_menu;
        // Real-time pacing: the guest clock may not run ahead of the wall clock
        // (in Azahar the title screen reached 95 vblanks/s). When the guest
        // falls behind, the reference moves instead of catching up in a burst.
        const double ticks_per_us = static_cast<double>(SYSCLOCK_ARM11) / 1e6;
        double wall_minus_guest_us = 0.0;
        bool pacing_started = false;
        double last_ahead_us = 0.0; // pacing lead at the last vblank (negative: behind real time)
        FrameMark last_mark{};
        bool have_frame_mark = false;
        hidSetRepeatParameters(20, 6);
        kernel.display().on_vblank = [&](const p3p3ds::hle::DisplayFramebufInfo &fb) {
            const auto vblank = kernel.threads().vblank_count();
            if (vblank == last_presented_vblank) return;
            last_presented_vblank = vblank;
            g_frame_seq.fetch_add(1u, std::memory_order_relaxed);
            struct Phase { std::uint32_t outer{psp_host_phase}; Phase() { psp_host_phase = 3u; } ~Phase() { psp_host_phase = outer; } } phase;
            hid->poll(vblank);
            // Report "marks": battle start/end as seen by the input layer (btl@ / btlend@).
            if (static bool was_battle = false; hid->in_battle != was_battle && g_marks.size() < 2000u) {
                was_battle = hid->in_battle;
                g_marks += (was_battle ? " btl@" : " btlend@") + std::to_string(vblank);
            }
            if (autotest.active) {
                if (autotest.segments.size() <= 1u && autotest.live_dir.empty()) {
                    if (!autotest.segments.empty()) hid->pad.buttons |= autotest.segments[0].script->sample(vblank).buttons;
                } else if (autotest.segment < autotest.segments.size()) {
                    auto &seg = autotest.segments[autotest.segment];
                    if (!autotest.segment_started) {
                        // Streaming reads go on while a scene waits for input; a
                        // large job still running means the scene is still loading.
                        const auto &worker = kernel.io().worker();
                        const std::uint64_t submitted = worker.stats().jobs;
                        const std::uint64_t jobs = submitted - kernel.io().small_host_reads;
                        if (jobs != autotest.last_jobs) autotest.large_ticket = submitted;
                        const bool idle = jobs == autotest.last_jobs && worker.completed_jobs() >= autotest.large_ticket;
                        autotest.idle_vblanks = idle ? autotest.idle_vblanks + 1u : 0u;
                        autotest.last_jobs = jobs;
                        const auto since_read = static_cast<std::int64_t>(vblank - kernel.input().last_read_vcount);
                        if (autotest.idle_vblanks >= seg.wait_idle && (seg.align < 0 || since_read == seg.align)) {
                            autotest.segment_started = true;
                            autotest.segment_start = vblank;
                            g_marks += " seg" + std::to_string(autotest.segment) + "@" + std::to_string(vblank) + "/" + std::to_string(since_read);
                        }
                    } else {
                        const std::uint64_t t = vblank - autotest.segment_start;
                        hid->pad.buttons |= seg.script->sample(t).buttons;
                        if (t > seg.last_time + 30u && (autotest.segment + 1u < autotest.segments.size() || !autotest.live_dir.empty())) {
                            ++autotest.segment;
                            autotest.segment_started = false;
                            autotest.idle_vblanks = 0;
                            autotest.last_jobs = kernel.io().worker().stats().jobs;
                        }
                    }
                }
                if (const auto *d = kernel.savedata().pending_dialog(); d != nullptr && autotest.savedata_slot >= 0)
                    kernel.savedata().resolve(std::min(autotest.savedata_slot, static_cast<int>(d->slots.size()) - 1));
                if (autotest.stop_vblank != 0u && vblank >= autotest.stop_vblank) {
                    rt.stop("Autotest end at vblank " + std::to_string(vblank));
                    throw psprecomp::FrontierHalt{};
                }
            }
            { // skip the opening movie (header comment)
                std::uint64_t decoded = 0;
                for (const auto &[handle, inst] : kernel.mpeg().instances) decoded += inst.video_decoded;
                if (decoded != stats.movie_frames_seen && g_gpu->last_present_from_cpu()) {
                    stats.movie_frames_seen = decoded;
                    // Hold START for 6 vblanks out of every 40 while movie frames are decoded.
                    if (stats.movie_vblanks++ % 40u < 6u) {
                        hid->pad.buttons |= p3p3ds::input::button::Start;
                        ++g_skip_presses;
                    }
                } else {
                    stats.movie_vblanks = 0;
                }
            }
            if (update_save_menu(kernel.savedata(), save_menu)) {
                hid->pad = {};
                save_menu.suppress = true;
            } else if (save_menu.suppress) {
                if (hidKeysHeld() == 0) save_menu.suppress = false;
                else hid->pad = {};
            }
            stats.buttons = hid->pad.buttons;
            stats.raw_x = hid->raw.dx;
            stats.raw_y = hid->raw.dy;
            stats.psp_x = hid->pad.analog_x;
            stats.psp_y = hid->pad.analog_y;
            if ((hidKeysHeld() & (KEY_START | KEY_SELECT)) == (KEY_START | KEY_SELECT)) {
                rt.stop("Quit by user (START+SELECT)");
                throw psprecomp::FrontierHalt{};
            }
            if (hidKeysDown() & KEY_TOUCH) { // the PSP has no touch screen: free for the runner
                const u64 ui_start = svcGetSystemTick();
                touchPosition touch{};
                hidTouchRead(&touch);
                const auto result = g_bottom.ui->touch(touch.px, touch.py);
                if (result.save_report) {
                    const std::string text = report_text(stats, rt, kernel);
                    const double snap_wall = static_cast<double>(osGetTime() - stats.start_ms) / 1000.0;
                    const double snap_guest = static_cast<double>(kernel.threads().now()) / 1e6;
                    char hdr[160];
                    std::snprintf(hdr, sizeof hdr,
                                  "\n=== SNAPSHOT #%lu guest %.1fs wall %.1fs vblank %llu ===\n",
                                  static_cast<unsigned long>(g_snapshot_writes.load(std::memory_order_relaxed) + 1u),
                                  snap_guest, snap_wall,
                                  static_cast<unsigned long long>(vblank));
                    post_snapshot(text, std::string(hdr) + text + "\n");
                    g_bottom.ui->set_debug_note(tr("debug.saved", "saved to report.txt"));
                }
                if (result.changed >= 0) {
                    const auto &item = g_bottom.ui->settings()[static_cast<std::size_t>(result.changed)];
                    const std::string value = item.choices.empty() ? (item.value ? "1" : "0") : item.value_text;
                    g_config.set(item.key, value);
                    post_config(g_config.text());
                    // Applied now; the others at the next start.
                    if (item.key == "nintendo_buttons") g_nintendo_buttons = item.value;
                    else if (item.key == "fast_battle") g_fast_battle = item.value;
                    else if (item.key == "fast_walk") g_fast_walk = item.value;
                    else if (item.key == "report_live") stats.report_live = item.value;
                }
                stats.ui_ticks += svcGetSystemTick() - ui_start;
            }
            if (g_bottom.ui->dirty()) {
                const u64 ui_start = svcGetSystemTick();
                bottom_draw();
                stats.ui_ticks += svcGetSystemTick() - ui_start;
            }
            if (audio_out) audio_out->advance(kernel.threads().now());
            {
                const double guest_us = static_cast<double>(kernel.threads().now());
                const double wall_us = static_cast<double>(svcGetSystemTick() - stats.run_start_ticks) / ticks_per_us;
                if (!pacing_started) {
                    wall_minus_guest_us = wall_us - guest_us;
                    pacing_started = true;
                }
                const double ahead_us = guest_us + wall_minus_guest_us - wall_us;
                last_ahead_us = ahead_us;
                if (ahead_us > 1000.0) {
                    const u64 sleep_start = svcGetSystemTick();
                    svcSleepThread(static_cast<s64>(ahead_us * 1000.0));
                    stats.idle_ticks += svcGetSystemTick() - sleep_start;
                }
                else if (ahead_us < -50000.0) wall_minus_guest_us = wall_us - guest_us - 50000.0;
                g_time_floor.run_start_ticks = stats.run_start_ticks;
                g_time_floor.wall_minus_guest_us = wall_minus_guest_us;
                g_time_floor.started = true;
            }
            // Citro3D must be idle on the GE worker before APT may suspend the
            // application (HOME menu); draining after sleep lets core 2 finish
            // the previous present() while core 0 sleeps.
            if (g_async != nullptr) {
                const u64 drain_before = g_async->async_stats().drain_wait;
                g_async->drain();
                g_pre_apt_drain_ticks += g_async->async_stats().drain_wait - drain_before;
            }
            if (g_stall_log != nullptr) {
                const FrameMark mark = frame_mark(stats, kernel.threads().now());
                if (have_frame_mark) log_frame(last_mark, mark, vblank, stats.run_start_ticks, last_ahead_us);
                last_mark = mark;
                have_frame_mark = true;
            }
            const u64 trace_start = g_stall_log != nullptr ? svcGetSystemTick() : 0;
            write_upload_log(stats.run_start_ticks, vblank);
            const u64 apt_start = g_stall_log != nullptr ? svcGetSystemTick() : 0;
            const bool app_running = aptMainLoop();
            if (g_stall_log != nullptr) {
                g_upload_log_ticks += apt_start - trace_start;
                g_apt_ticks += svcGetSystemTick() - apt_start;
            }
            if (!app_running) { rt.stop("Closed by the system (HOME)"); throw psprecomp::FrontierHalt{}; }
            FramePacingSample *pacing_sample = nullptr;
            if (vblank >= pacing_from && vblank < pacing_to) {
                auto &sample = frame_pacing.emplace_back();
                sample.seq = g_frame_seq.load(std::memory_order_relaxed);
                sample.vblank = vblank;
                sample.guest_us = kernel.threads().now();
                sample.topaddr = fb.topaddr;
                if (audio_out) {
                    sample.underruns = audio_out->underrun_count();
                    sample.audible_underruns = audio_out->audible_underrun_count();
                }
                pacing_sample = &sample;
            }
            const u64 present_start = svcGetSystemTick();
            gpu_present(rt.memory(), fb, pacing_sample);
            stats.present_ticks += svcGetSystemTick() - present_start;
            bool in_dump_window = false;
            for (unsigned w = 0; w < stats.dump_windows; ++w)
                in_dump_window = in_dump_window || (vblank >= stats.dump_from[w] && vblank < stats.dump_to[w]);
            if (g_trace_vblank != 0u && vblank >= g_trace_vblank && g_gpu != nullptr) {
                g_gpu->set_trace(std::fopen("sdmc:/p3p3ds/gpu_trace.log", "w"), g_trace_presents, false);
                g_trace_vblank = 0;
            }
            if (stats.dump_every && vblank % stats.dump_every == 0u && in_dump_window) {
                std::vector<std::uint8_t> rgb;
                const bool have_screen = g_async != nullptr
                    ? g_async->call_idle([&rgb](p3p3ds::ge::GeRenderer &) { return g_gpu->read_top_screen(rgb); })
                    : g_gpu->read_top_screen(rgb);
                if (have_screen) {
                    char path[96];
                    std::snprintf(path, sizeof path, "%s/frames/vblank_%06llu.bmp", kBase, static_cast<unsigned long long>(vblank));
                    write_bmp(path, rgb, 400u, 240u);
                }
            }
            if (!autotest.live_dir.empty() && autotest.segment >= autotest.segments.size()) {
                const u64 pause_start = svcGetSystemTick();
                std::vector<std::uint8_t> rgb;
                const bool have_screen = g_async != nullptr
                    ? g_async->call_idle([&rgb](p3p3ds::ge::GeRenderer &) { return g_gpu->read_top_screen(rgb); })
                    : g_gpu->read_top_screen(rgb);
                if (have_screen) write_bmp((autotest.live_dir + "/frame.bmp").c_str(), rgb, 400u, 240u);
                if (g_async != nullptr) g_async->drain(); // citro3d idle for aptMainLoop, as above
                if (!live_wait(autotest, vblank, hid->in_battle, have_screen)) {
                    rt.stop("Live session end at vblank " + std::to_string(vblank));
                    throw psprecomp::FrontierHalt{};
                }
                const double pause_us = static_cast<double>(svcGetSystemTick() - pause_start) / ticks_per_us;
                wall_minus_guest_us += pause_us;
                g_time_floor.wall_minus_guest_us += pause_us;
            }
            ++stats.frames;
            if (fb.active && fb.topaddr != stats.last_topaddr) { ++stats.game_frames; stats.last_topaddr = fb.topaddr; }
            const u64 now = osGetTime();
            if (now - stats.last_fps_ms >= 1000u) {
                const double seconds = static_cast<double>(now - stats.last_fps_ms) / 1000.0;
                stats.fps = static_cast<double>(stats.game_frames - stats.game_frames_at_last_fps) / seconds;
                stats.vblank_rate = static_cast<double>(stats.frames - stats.frames_at_last_fps) / seconds;
                stats.game_frames_at_last_fps = stats.game_frames;
                stats.frames_at_last_fps = stats.frames;
                stats.last_fps_ms = now;
                g_samples.push_back(time_sample(stats, kernel.threads().now()));
                sample_memory(stats);
                if (g_samples.size() > 11u) g_samples.pop_front();
                if (g_seconds_log && g_samples.size() >= 2u) {
                    const u64 log_start = svcGetSystemTick();
                    log_second(g_samples[g_samples.size() - 2], g_samples.back(), rt);
                    stats.ui_ticks += svcGetSystemTick() - log_start;
                }
                if (g_split_mode == 2 && g_gpu != nullptr) g_gpu->set_split((now - stats.start_ms) / 10000u % 2u == 1u);
                if (g_native_mode == 2 && g_gpu != nullptr) g_gpu->set_native((now - stats.start_ms) / 10000u % 2u == 1u);
                if (g_pipe_mode == 2 && g_gpu != nullptr) g_gpu->set_pipeline((now - stats.start_ms) / 10000u % 2u == 1u);
                if (g_probe && g_gpu != nullptr) {
                    const auto step = (now - stats.start_ms) / 3000u;
                    g_gpu->set_probe(g_probe_shader ? static_cast<int>(step % 3u == 0u ? 0u : step % 3u + 5u) : static_cast<int>(step % 5u));
                }
                // Debug report every 5 s: redrawing the libctru console each
                // second cost 8 % of the time in battle on hardware. Sooner after
                // a save, to show the new count; drawn only while it is visible.
                const std::uint32_t writes = g_report_writes.load(std::memory_order_relaxed);
                if (now - stats.last_report_ms >= 5000u || writes != stats.report_writes_shown) {
                    const u64 ui_start = svcGetSystemTick();
                    const std::string text = report_text(stats, rt, kernel);
                    g_bottom.ui->set_debug_text(text); // redrawn above while the Debug tab shows
                    if (stats.report_live && now - stats.last_report_ms >= 5000u) post_report(text);
                    stats.report_writes_shown = writes;
                    stats.last_report_ms = now;
                    stats.ui_ticks += svcGetSystemTick() - ui_start;
                }
            }
        };
        stage = "run";
        write_report(report_text(stats, rt, kernel)); // a run that crashes still leaves its build and `status : running`
        if (FILE *sf = std::fopen("sdmc:/p3p3ds/snapshots.txt", "w")) {
            std::fprintf(sf, "=== NEW SESSION build %s ===\n", P3P3DS_BUILD_ID);
            std::fclose(sf);
        }
        start_report_writer();
        if (FILE *f = std::fopen("sdmc:/p3p3ds/sample_slow.txt", "r")) { // SlowSampler
            std::fclose(f);
            g_slow = new SlowSampler;
            g_slow->kept.reserve(SlowSampler::kMaxKept);
            g_slow->ra = &rt.cpu().gpr[31];
            g_slow->threads = &kernel.threads();
            // Core 1 first (outside the game's and the GE thread's cores); core 2 if the
            // system refuses core 1. The report's cores line says which ran.
            g_slow_thread = threadCreate(slow_sampler_main, nullptr, 4096, 0x18, 1, false);
            stats.cores += g_slow_thread != nullptr ? ", sampler core1" : "";
            if (g_slow_thread == nullptr) {
                g_slow_thread = threadCreate(slow_sampler_main, nullptr, 4096, 0x18, 2, false);
                stats.cores += g_slow_thread != nullptr ? ", sampler core2" : ", sampler failed";
            }
            if (g_slow_thread == nullptr) { delete g_slow; g_slow = nullptr; }
        }
        // sample_ra.txt: "<from vblank> <to vblank>" pairs (core-2 sampler, see RaSampler).
        if (FILE *f = std::fopen("sdmc:/p3p3ds/sample_ra.txt", "r")) {
            auto *s = new RaSampler;
            unsigned long long from = 0, to = 0;
            while (std::fscanf(f, "%llu %llu", &from, &to) == 2) if (to > from) s->windows.emplace_back(from, to);
            std::fclose(f);
            if (!s->windows.empty()) {
                s->samples.reserve(RaSampler::kMaxSamples);
                s->ra = &rt.cpu().gpr[31];
                s->threads = &kernel.threads();
                g_ra_sampler = s;
                g_ra_thread = threadCreate(ra_sampler_main, nullptr, 4096, 0x18, 2, false);
            } else delete s;
        }
        boot_log(tr("boot.start", "Starting game..."));
        g_bottom.ui->set_message(""); // the tabs from here on
        try { rt.run(entry, ~0ull); }
        catch (const psprecomp::FrontierHalt &) {}
        stop_ra_sampler();
        stop_slow_sampler();
    } catch (const std::exception &e) {
        fatal = e.what();
        if (!rt.stopped()) rt.stop(std::string("Exception: ") + fatal);
    }
    if (!rt.stopped()) rt.stop("Runtime returned");
    kernel.audio().set_sink(nullptr);
    if (audio_out) audio_out->stop();
    if (g_async != nullptr) g_async->drain(); // the exit screen runs aptMainLoop: citro3d idle
    write_frame_pacing(frame_pacing, stats.run_start_ticks);
    stats.status = "stopped";
    if (g_seconds_log) { std::fclose(g_seconds_log); g_seconds_log = nullptr; }
    if (g_stall_log) { std::fclose(g_stall_log); g_stall_log = nullptr; }
    stop_ra_sampler(); // also when the run ended by an exception
    stop_slow_sampler();
    if (g_tex_log) {
        write_upload_log(stats.run_start_ticks, kernel.threads().vblank_count()); // the worker was drained above
        std::fclose(g_tex_log);
        g_tex_log = nullptr;
    }
    stop_report_writer(); // the final report below is written here, after any pending one
    const auto text = report_text(stats, rt, kernel) + "stage  : " + stage + "\n" + mem_line();
    write_report(text);
    g_bottom.ui->set_debug_text(text);
    const std::string stopped = rt.stop_reason() + "\n" + tr("exit.saved", "Report saved to sdmc:/p3p3ds/report.txt");
    if (!autotest.active) wait_exit(stopped);
    else { g_bottom.ui->set_message(stopped); bottom_draw(); }
    g_gpu = nullptr;
    g_async = nullptr;
    g_audio = nullptr;
    g_host_worker = nullptr;
    audio_out.reset();
    kernel_owner.reset(); // the GE worker stops, then the GPU renderer (citro3d) shuts down before gfx
    romfsExit();
    gfxExit();
    return 0;
}
