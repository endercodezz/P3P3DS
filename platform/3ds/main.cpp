// P3P3DS New Nintendo 3DS runner (first bring-up build).
//
// Top screen: the PSP framebuffer (480x272) scaled to 400x240 (nearest).
// Bottom screen (#156): touch tabs Settings / Debug / Credits drawn by the CPU
// (core/include/p3p3ds/ui/bottom_ui.hpp), the save and load lists, boot and
// exit messages. Settings are kept in sdmc:/p3p3ds/config.ini (`key = value`;
// a key missing there falls back to the empty flag file used before, e.g.
// play_movies.txt).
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
// GE rendering runs on the PICA200 (gpu_renderer.cpp); audio outputs via NDSP (ndsp_audio.hpp, 44.1 kHz stereo).
// Frame dumps for comparison with the PC runner: dump_every = N (or the number
// N in sdmc:/p3p3ds/dump_every.txt) saves the top screen every N vblanks to
// sdmc:/p3p3ds/frames/.
// Movies: there is no H.264 decoder yet (pictures are black), so while the
// game decodes movie frames START is pressed for it, which skips the opening
// movie (checked on the PC runner: title screen 0.6 s after START instead of
// at 133 s). Only while the screen shows a CPU-written picture: the title
// screen also decodes video, and a START there would pick a menu entry.
// play_movies turns this off.
// Short slowdowns: profile_seconds writes the time split of every second to
// sdmc:/p3p3ds/profile_seconds.csv.
// Renderer trace: gpu_trace writes the first 1,200 presents and their
// screen-space draws to sdmc:/p3p3ds/gpu_trace.log.
#include "p3p3ds/hle/hle_modules.hpp"
#include "p3p3ds/input.hpp"
#include "p3p3ds/interpreter.hpp"
#include "p3p3ds/kernel_state.hpp"
#include "p3p3ds/profile.hpp"
#include "p3p3ds/settings.hpp"
#include "p3p3ds/ui/bottom_ui.hpp"
#include "p3p3ds/ui/font.hpp"
#include "p3p3ds/vfs.hpp"
#include "bootstrap_expectations.hpp"
#include "mod_paths.hpp"
#include "gpu_renderer.hpp"
#include "ndsp_audio.hpp"
#include "p3p3ds/ge/async_renderer.hpp"
#include "psprecomp/elf32.hpp"
#include "psprecomp/runtime.hpp"

#include <3ds.h>

#include <algorithm>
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
void apply_generated_patches(GuestMemory &);
} // namespace psprecomp

// libctru: main thread stack. Translated guest code chains through host calls.
// Linear (GPU-visible) heap: screen framebuffers, the citro3d command buffer,
// vertices and decoded textures (gpu_renderer.cpp budgets 6 MiB of them).
// libctru's default split caps the normal heap at 24 MiB
// (libctru/source/system/allocateHeaps.c, HEAP_SPLIT_SIZE_CAP), which cannot
// hold the 32 MiB guest RAM; a fixed linear size gives the rest to the heap.
extern "C" {
u32 __stacksize__ = 1024u * 1024u;
u32 __ctru_linear_heap_size = 12u * 1024u * 1024u;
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
    std::string status{"booting"};
    std::string iso;
    std::string cores; // probe_cores() at start
    // Wall-time split (ARM11 system ticks): presentation, pacing sleep (idle)
    // and the bottom-screen/SD report (ui) are timed here, HLE (includes GE
    // rendering and everything of the vblank wait) and rendering by the
    // shared profilers.
    u64 run_start_ticks{}, present_ticks{}, idle_ticks{}, ui_ticks{};
    std::uint64_t dump_every{};
    bool skip_movies{true};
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

// Cumulative time counters, sampled once per second; the report shows the
// split over the last 10 s next to the run average, so slow places show up.
struct TimeSample {
    u64 wall{}, present{}, idle{}, ui{}, hash{}, upload{}, wait{};
    u64 prep{}, vertex{}, uniform{}, submit{}; // GPU renderer steps (GpuStats)
    u64 fill{};                                // model vertices into the arena (part of vertex)
    u64 gpu_busy{}, gpu_wait{};                // GE worker busy; game's thread waiting for it
    double vc_hits{}, vc_uses{};               // vertex cache hits / model draws that asked it
    double guest_us{}, hle_ns{}, render_ns{}, io_ns{}, io_bytes{}, hle_calls{};
    std::uint64_t vblanks{}, game_frames{};
};
std::deque<TimeSample> g_samples;
// sdmc:/p3p3ds/profile_seconds.txt present: one CSV line per second with the
// split of that second, to find short slowdowns the 10 s report averages out.
FILE *g_seconds_log = nullptr;
// Longest rewrite of report.txt so far (shown as `sd max`) and rewrites so far.
std::atomic<std::uint32_t> g_report_write_max_ms{};
std::atomic<std::uint32_t> g_report_writes{};

// 3DS buttons -> PSP buttons by position (PSP: Cross bottom, Circle right,
// Square left, Triangle top).
class HidSource final : public p3p3ds::input::InputSource {
public:
    p3p3ds::input::PadState sample(std::uint64_t) override { return pad; }
    p3p3ds::input::PadState pad;
    void poll() {
        hidScanInput();
        const u32 held = hidKeysHeld();
        using namespace p3p3ds::input::button;
        static constexpr std::pair<u32, std::uint32_t> kMap[] = {
            {KEY_DUP, Up}, {KEY_DDOWN, Down}, {KEY_DLEFT, Left}, {KEY_DRIGHT, Right},
            {KEY_START, Start}, {KEY_SELECT, Select}, {KEY_L, LTrigger}, {KEY_R, RTrigger},
            {KEY_B, Cross}, {KEY_A, Circle}, {KEY_Y, Square}, {KEY_X, Triangle},
        };
        p3p3ds::input::PadState p;
        for (const auto &[from, to] : kMap)
            if (held & from) p.buttons |= to;
        circlePosition c;
        hidCircleRead(&c); // about -156..156
        auto axis = [](int v) { return static_cast<std::uint8_t>(std::clamp(128 + v * 127 / 156, 0, 255)); };
        p.analog_x = axis(c.dx);
        p.analog_y = axis(-c.dy);
        pad = p;
    }
};

p3p3ds::n3ds::GpuRenderer *g_gpu = nullptr;
// Texture pack state for the report: "<n> textures", an error, or empty (no pack).
std::string g_texture_pack;
// The GE back end on core 2 (nullptr: the renderer runs on the game's thread).
// Everything that touches citro3d goes through it: posted in order, or called
// once the worker is idle.
p3p3ds::ge::AsyncRenderer *g_async = nullptr;
p3p3ds::n3ds::NdspAudioOutput *g_audio = nullptr;
bool g_audio_disabled = false;
// Late audio buffers up to 80 ms continue the stream seamlessly with matching
// output lag so long frames do not produce silence gaps.
constexpr std::uint32_t kAudioLagMs = 80;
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
void gpu_present(psprecomp::GuestMemory &memory, const p3p3ds::hle::DisplayFramebufInfo &fb) {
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
    {{"play_movies", "0", "play_movies.txt"}, "Play the opening movie", false, false},
    {{"report_live", "0", "report_live.txt"}, "Save the report every 5 s", false, false},
    {{"audio", "1", "no_audio.txt", true}, "Audio output (NDSP)", true, false},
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
        tr("credits.by", "by") + " " + kAuthor,
        "",
        "PSPRecomp: Jessica Natalia",
        "CWCheat patches: zarroboogs/p3p-patches",
        "libctru, citro3d: devkitPro",
        "",
        "~" + tr("credits.legal", "Persona 3 Portable belongs to ATLUS. P3P3DS is not affiliated with ATLUS, SEGA, Sony or Nintendo. "
                                  "Play your own copy of the game."),
    });
    g_bottom.ui->set_build(std::string("build ") + P3P3DS_BUILD_ID);
}

// Save/load list dialogs of sceUtilitySavedata (the PSP draws them as system
// UI): shown on the bottom screen. D-Pad chooses, B confirms (Cross), A goes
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
    view.hint = menu.confirm ? tr("save.overwrite", "Overwrite this save?  B: yes  A: no") : tr("save.hint", "D-Pad: choose  B: confirm  A: back");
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
    if (!menu.confirm && (repeat & KEY_DUP)) { menu.cursor = (menu.cursor + n - 1) % n; menu.dirty = true; }
    if (!menu.confirm && (repeat & KEY_DDOWN)) { menu.cursor = (menu.cursor + 1) % n; menu.dirty = true; }
    if (pressed & KEY_B) {
        const bool overwrite = d->kind != p3p3ds::hle::SavedataDialog::Kind::Load && d->slots[static_cast<std::size_t>(menu.cursor)].exists;
        if (overwrite && !menu.confirm) { menu.confirm = true; menu.dirty = true; }
        else { sd.resolve(menu.cursor); menu.active = false; g_bottom.ui->hide_save_list(); return true; }
    }
    if (pressed & KEY_A) {
        if (menu.confirm) { menu.confirm = false; menu.dirty = true; }
        else { sd.resolve(-1); menu.active = false; g_bottom.ui->hide_save_list(); return true; }
    }
    if (menu.dirty) { draw_save_menu(*d, menu); menu.dirty = false; }
    return true;
}
std::uint64_t g_skip_presses = 0;

// Unattended runs (sdmc:/p3p3ds/autotest/, for measuring on hardware or in
// Azahar without anyone at the controls): input.txt is a vblank-keyed input
// script (core/include/p3p3ds/input.hpp) added to the buttons, savedata.txt a
// slot index chosen in every save/load list (no menu), stop.txt the vblank at
// which the run ends (report written, app closed), dump_every.txt as in
// sdmc:/p3p3ds/, and ms0/ the memory stick used instead of sdmc:/p3p3ds/ms0
// (so the player's own saves are not touched).
struct Autotest {
    bool active{};
    std::unique_ptr<p3p3ds::input::InputScript> script;
    int savedata_slot{-1};
    std::uint64_t stop_vblank{};
    std::string ms0;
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

Autotest load_autotest() {
    Autotest a;
    const std::string dir = std::string(kBase) + "/autotest";
    const std::string input = read_text(dir + "/input.txt");
    if (input.empty()) return a;
    a.active = true;
    a.script = std::make_unique<p3p3ds::input::InputScript>(p3p3ds::input::InputScript::parse(input));
    a.savedata_slot = std::atoi(read_text(dir + "/savedata.txt").c_str());
    a.stop_vblank = std::strtoull(read_text(dir + "/stop.txt").c_str(), nullptr, 10);
    std::error_code ec;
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
    return std::string(buf) + vc;
}

TimeSample time_sample(const Stats &s, std::uint64_t guest_us) {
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
    t.io_ns = static_cast<double>(p3p3ds::host_profile().io_ns) * kNsPerTick;
    t.io_bytes = static_cast<double>(p3p3ds::host_profile().io_bytes);
    t.vblanks = s.frames;
    t.game_frames = s.game_frames;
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
    const double hle = (b.hle_ns - a.hle_ns) / 1e9;
    s.ge = (b.render_ns - a.render_ns) / 1e9;
    s.io = (b.io_ns - a.io_ns) / 1e9;
    s.present = ticks_to_s(b.present - a.present);
    s.idle = ticks_to_s(b.idle - a.idle);
    s.ui = ticks_to_s(b.ui - a.ui);
    s.aot = s.wall - hle;
    s.hle = hle - s.ge - s.io - s.present - s.idle - s.ui;
    return s;
}

// One line per split, then what GE time went to; with draws, the GPU
// renderer's steps per draw (the rest of GE is display-list execution).
std::string split_text(const char *label, const TimeSample &a, const TimeSample &b, bool draws = false) {
    const Split s = split_of(a, b);
    if (s.wall <= 0) return {};
    auto pct = [&s](double v) { return 100.0 * v / s.wall; };
    char buf[320];
    std::snprintf(buf, sizeof buf,
        "%s: speed %3.0f%%  (%% of time)\n"
        " aot %2.0f hle %2.0f ge %2.0f io %2.0f pres %2.0f idle %2.0f\n"
        " ge: hash %.1f tex %.1f wait %.1f ui %.1f\n",
        label, 100.0 * (b.guest_us - a.guest_us) / 1e6 / s.wall, pct(s.aot), pct(s.hle), pct(s.ge), pct(s.io), pct(s.present), pct(s.idle),
        pct(ticks_to_s(b.hash - a.hash)), pct(ticks_to_s(b.upload - a.upload)), pct(ticks_to_s(b.wait - a.wait)), pct(s.ui));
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
    std::fprintf(g_seconds_log, "%.1f,%.2f,%.2f,%llu,%llu,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%s\n", ticks_to_s(b.wall), b.guest_us / 1e6,
                 s.wall, static_cast<unsigned long long>(b.vblanks - a.vblanks), static_cast<unsigned long long>(b.game_frames - a.game_frames),
                 pct(s.aot), pct(s.hle), pct(s.ge), pct(s.io), pct(s.present), pct(s.idle), pct(s.ui), (b.io_bytes - a.io_bytes) / 1024.0,
                 b.hle_calls - a.hle_calls, 100.0 * (b.guest_us - a.guest_us) / 1e6 / s.wall, top_imports(rt).c_str());
    std::fflush(g_seconds_log);
}

std::string profile_text(const Stats &s) {
    if (s.run_start_ticks == 0 || g_samples.empty()) return {};
    const TimeSample start{}; // the run started with every counter at zero
    std::string text = split_text("last 10s", g_samples.front(), g_samples.back(), true);
    text += split_text("run avg ", start, g_samples.back());
    char buf[96];
    std::snprintf(buf, sizeof buf, "hle    : %llu calls  interp %.1f%%\n", static_cast<unsigned long long>(psprecomp::runtime_profile().hle_calls),
                  100.0 * ticks_to_s(p3p3ds::host_profile().interpreter_ns) / ticks_to_s(g_samples.back().wall));
    return text + buf + gpu_text();
}

std::string audio_summary_line() {
    if (g_audio_disabled) return "audio  : off (disabled)\n";
    if (g_audio == nullptr) return "audio  : off\n";
    const auto a = g_audio->stats();
    char buf[160];
    if (!a.enabled) {
        std::snprintf(buf, sizeof buf, "audio  : off (0x%08lx)\n", static_cast<unsigned long>(a.init_result));
        return buf;
    }
    std::snprintf(buf, sizeof buf, "audio  : on c%d buf %llu nz %llu und %llu aud %llu drop %llu\n", a.core,
                  static_cast<unsigned long long>(a.submitted_buffers),
                  static_cast<unsigned long long>(a.nonzero_buffers),
                  static_cast<unsigned long long>(a.underruns),
                  static_cast<unsigned long long>(a.audible_underruns),
                  static_cast<unsigned long long>(a.dropped_frames));
    return buf;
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
        "report : %lu written\n"
        "status : %s\n"
        "fps    : %.1f game frames/s (%.0f vblank/s)\n"
        "speed  : %.0f%% of real time\n"
        "guest  : %.1f s   wall: %.1f s\n"
        "frames : %llu   vblank: %llu\n"
        "input  : %08lx\n"
        "app mem: %lu KiB used / %lu KiB\n"
        "heap   : %lu KiB in use (run start %lu, peak %lu)\n"
        "linear : %lu KiB free (lowest %lu)  sd max %lu ms\n"
        "cores  : %s\n"
        "iso    : %s\n"
        "stop   : %s\n"
        "%s"
        "%s"
        "\nSTART+SELECT: quit\n",
        kAuthor, P3P3DS_BUILD_ID, static_cast<unsigned long>(g_report_writes.load(std::memory_order_relaxed)), s.status.c_str(), s.fps, s.vblank_rate, wall > 0 ? 100.0 * guest / wall : 0.0, guest, wall,
        static_cast<unsigned long long>(s.frames), static_cast<unsigned long long>(k.threads().vblank_count()),
        static_cast<unsigned long>(s.buttons),
        static_cast<unsigned long>(app_memory().used / 1024u), static_cast<unsigned long>(app_memory().size / 1024u),
        static_cast<unsigned long>(s.heap_now / 1024u), static_cast<unsigned long>(s.heap_at_start / 1024u),
        static_cast<unsigned long>(s.heap_peak / 1024u),
        static_cast<unsigned long>(s.linear_now / 1024u),
        static_cast<unsigned long>((s.linear_lowest == 0xFFFFFFFFu ? s.linear_now : s.linear_lowest) / 1024u),
        static_cast<unsigned long>(g_report_write_max_ms.load(std::memory_order_relaxed)), s.cores.c_str(), s.iso.c_str(),
        rt.stopped() ? rt.stop_reason().c_str() : "-", audio_summary_line().c_str(), profile_text(s).c_str());
    return buf;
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
        const bool has_config = w.has_config;
        if (has_config) { config.swap(w.config); w.has_config = false; }
        LightLock_Unlock(&w.lock);
        if (!text.empty()) write_report(text);
        if (has_config) write_config(config);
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
        if (e.is_regular_file(ec) && ext == ".iso") return e.path().string();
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

int main() {
    osSetSpeedupEnable(true); // New 3DS: 804 MHz + L2 cache
    gfxInitDefault();
    bottom_init();
    romfsInit();
    std::cout.rdbuf(nullptr); // runtime diagnostics on std::cout are discarded on 3DS
    g_config = p3p3ds::settings::IniText::parse(file_contents(std::string(kBase) + "/config.ini").value_or(""));
    bottom_settings();
    bottom_credits();

    Stats stats;
    Autotest autotest;
    stats.start_ms = stats.last_report_ms = stats.last_fps_ms = osGetTime();
    boot_log(tr("boot.by", "by") + " " + kAuthor + "\nbuild " + P3P3DS_BUILD_ID + "\n\n" + tr("boot.loading", "Loading..."));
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
    std::unique_ptr<p3p3ds::n3ds::NdspAudioOutput> audio_out;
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
    std::string fatal;
    std::string stage = "load eboot";
    try {
        const auto elf = psprecomp::Elf32Image::from_file("romfs:/eboot.elf");
        const auto entry = elf.runtime_entry();
        (void)elf.load_and_relocate(rt.memory());
        psprecomp::apply_generated_patches(rt.memory());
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
        std::error_code ec;
        autotest = load_autotest();
        const std::string ms0 = autotest.ms0.empty() ? std::string(kBase) + "/ms0" : autotest.ms0;
        std::filesystem::create_directories(ms0, ec);
        std::filesystem::create_directories(std::string(kBase) + "/mods", ec);
        kernel.io().mount("ms0:", std::make_shared<p3p3ds::vfs::HostFileSystem>(ms0), true);
        kernel.savedata().root = ms0 + "/PSP/SAVEDATA";
        // Read-only and unchanged while the game runs: lookups cached (vfs.hpp).
        kernel.io().alias(p3p3ds::profile::kModPrefix, std::make_shared<p3p3ds::vfs::HostFileSystem>(std::string(kBase) + "/mods", true));
        kernel.threads().init_root_thread("root", entry, sp, module->gp);
        std::set<std::uint32_t> stubs;
        std::vector<std::tuple<std::string, std::uint32_t, std::uint32_t>> imports;
        for (const auto &import : elf.scan_imports(rt.memory(), *module)) {
            stubs.insert(import.stub_address);
            imports.emplace_back(import.library, import.nid, import.stub_address);
        }
        kernel.modules().set_host_imports(std::move(imports));
        kernel.threads().set_import_stubs(std::move(stubs));
        stage = "register HLE";
        p3p3ds::hle::register_all_hle_modules(rt, kernel);
        static p3p3ds::Interpreter interpreter;
        p3p3ds::install_interpreter_fallback(&interpreter);
        kernel.input().source = hid;
        stage = "init gpu";
        auto gpu = std::make_unique<p3p3ds::n3ds::GpuRenderer>();
        g_gpu = gpu.get();
        gpu->set_vertex_options(setting_on("cpu_vertices"), setting_on("vertex_cache"));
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
        if (setting_on("gpu_trace")) {
            gpu->set_trace(std::fopen("sdmc:/p3p3ds/gpu_trace.log", "w"), 1200u);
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
        stats.cores += g_async == nullptr ? ", GE on core0" : kernel.ge().lists_on_worker() ? ", GE+lists on core2" : ", GE on core2";
        rt.memory().vram_write_observer = [](std::uint32_t address, std::size_t bytes) { gpu_note_cpu_write(address, bytes); };
        stage = "init audio";
        audio_out = std::make_unique<p3p3ds::n3ds::NdspAudioOutput>();
        g_audio = audio_out.get();
        g_audio_disabled = false;
        if (!setting_on("audio")) {
            g_audio_disabled = true;
        } else if (audio_out->init(stats.cores.rfind("core2 ok", 0) == 0)) {
            kernel.audio().set_catch_up(static_cast<std::uint64_t>(kAudioLagMs) * 1000u);
            audio_out->set_lag_frames(static_cast<std::uint64_t>(kAudioLagMs) * p3p3ds::RealTimeAudioMixer::kSampleRate / 1000u);
            kernel.audio().set_sink([&audio_out, &kernel](unsigned, std::uint64_t start_us, const std::vector<std::int16_t> &stereo) {
                audio_out->push(start_us, stereo, kernel.threads().now());
            });
        }
        stats.skip_movies = !setting_on("play_movies");
        // Unattended runs keep their own dump_every.txt (autotest folder).
        stats.dump_every = std::strtoull(
            (autotest.active ? file_contents(std::string(kBase) + "/autotest/dump_every.txt").value_or("0") : setting(kDumpEvery)).c_str(), nullptr, 10);
        if (stats.dump_every) std::filesystem::create_directories(std::string(kBase) + "/frames", ec);
        stats.report_live = setting_on("report_live");
        if (setting_on("profile_seconds")) {
            g_seconds_log = std::fopen("sdmc:/p3p3ds/profile_seconds.csv", "w");
            if (g_seconds_log)
                std::fputs("wall_s,guest_s,span_s,vblanks,game_frames,aot_pct,hle_pct,ge_pct,io_pct,present_pct,idle_pct,ui_pct,io_kib,hle_calls,speed_pct,"
                           "top_imports_ms_calls\n",
                           g_seconds_log);
            psprecomp::runtime_profile().per_import = g_seconds_log != nullptr;
        }

        stats.status = "running";
        // Profiling clock: raw system ticks (one SVC, no 64-bit division as in
        // steady_clock), converted to seconds only when the report is built.
        psprecomp::runtime_profile().clock = profile_ticks;
        psprecomp::runtime_profile().ns_per_unit = kNsPerTick;
        p3p3ds::host_profile().clock = profile_ticks;
        p3p3ds::host_profile().ns_per_unit = kNsPerTick;
        psprecomp::runtime_profile().enabled = true;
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
        hidSetRepeatParameters(20, 6);
        kernel.display().on_vblank = [&](const p3p3ds::hle::DisplayFramebufInfo &fb) {
            const auto vblank = kernel.threads().vblank_count();
            if (vblank == last_presented_vblank) return;
            last_presented_vblank = vblank;
            // citro3d must be idle on the GE worker before APT may suspend the
            // application (HOME menu); the game already waited for its lists.
            if (g_async != nullptr) g_async->drain();
            if (!aptMainLoop()) { rt.stop("Closed by the system (HOME)"); throw psprecomp::FrontierHalt{}; }
            hid->poll();
            if (autotest.active) {
                hid->pad.buttons |= autotest.script->sample(vblank).buttons;
                if (const auto *d = kernel.savedata().pending_dialog(); d != nullptr && autotest.savedata_slot >= 0)
                    kernel.savedata().resolve(std::min(autotest.savedata_slot, static_cast<int>(d->slots.size()) - 1));
                if (autotest.stop_vblank != 0u && vblank >= autotest.stop_vblank) {
                    rt.stop("Autotest end at vblank " + std::to_string(vblank));
                    throw psprecomp::FrontierHalt{};
                }
            }
            if (stats.skip_movies) {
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
                    post_report(report_text(stats, rt, kernel));
                    g_bottom.ui->set_debug_note(tr("debug.saved", "saved to report.txt"));
                }
                if (result.changed >= 0) {
                    const auto &item = g_bottom.ui->settings()[static_cast<std::size_t>(result.changed)];
                    const std::string value = item.choices.empty() ? (item.value ? "1" : "0") : item.value_text;
                    g_config.set(item.key, value);
                    post_config(g_config.text());
                    // Applied now; the others at the next start.
                    if (item.key == "play_movies") stats.skip_movies = !item.value;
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
                if (!pacing_started || save_menu.active) { wall_minus_guest_us = wall_us - guest_us; pacing_started = true; }
                const double ahead_us = guest_us + wall_minus_guest_us - wall_us;
                if (ahead_us > 1000.0) {
                    const u64 sleep_start = svcGetSystemTick();
                    svcSleepThread(static_cast<s64>(ahead_us * 1000.0));
                    stats.idle_ticks += svcGetSystemTick() - sleep_start;
                }
                else if (ahead_us < -50000.0) wall_minus_guest_us = wall_us - guest_us; // behind: do not race later
            }
            const u64 present_start = svcGetSystemTick();
            gpu_present(rt.memory(), fb);
            stats.present_ticks += svcGetSystemTick() - present_start;
            if (stats.dump_every && vblank % stats.dump_every == 0u) {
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
        start_report_writer();
        boot_log(tr("boot.start", "Starting game..."));
        g_bottom.ui->set_message(""); // the tabs from here on
        try { rt.run(entry, ~0ull); }
        catch (const psprecomp::FrontierHalt &) {}
    } catch (const std::exception &e) {
        fatal = e.what();
        if (!rt.stopped()) rt.stop(std::string("Exception: ") + fatal);
    }
    if (!rt.stopped()) rt.stop("Runtime returned");
    kernel.audio().set_sink(nullptr);
    if (audio_out) audio_out->stop();
    if (g_async != nullptr) g_async->drain(); // the exit screen runs aptMainLoop: citro3d idle
    stats.status = "stopped";
    if (g_seconds_log) { std::fclose(g_seconds_log); g_seconds_log = nullptr; }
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
    audio_out.reset();
    kernel_owner.reset(); // the GE worker stops, then the GPU renderer (citro3d) shuts down before gfx
    romfsExit();
    gfxExit();
    return 0;
}
