#pragma once
// PICA200 (citro3d) backend for the PSP GE: GE draws become GPU draws into
// VRAM render targets, one per PSP framebuffer address, and the displayed
// framebuffer is scaled to the top screen by the GPU.
//
// Transform-mode triangles go to the PICA200 vertex shader as model vertices
// (shaders/ge.v.pica: skinning, world/view/projection, lighting); through
// mode, sprites and clear mode are transformed on the CPU (screen vertices).
// Shared with SoftwareRenderer: vertex decoding, the CPU transform/lighting
// reference and texel decoding (core/src/ge/geometry.cpp). Known differences
// (see docs/3DS_PLATFORM.md section 4.4): GPU-drawn pixels are not written
// back to guest EDRAM (CPU readback sees stale data), points/lines are not
// drawn, fog is not applied, flat shading of transformed triangles is smooth,
// render-to-texture only for a texture that starts exactly at a render
// target, colour masks are per channel.
#include "p3p3ds/ge/geometry.hpp"
#include "p3p3ds/ge/model_batch.hpp"
#include "p3p3ds/ge/renderer.hpp"
#include "p3p3ds/ge/texture_cache.hpp"
#include "p3p3ds/ge/texture_pack.hpp"
#include "p3p3ds/ge/vertex_cache.hpp"
#include "p3p3ds/hle/display.hpp"

#include <citro3d.h>

#include <array>
#include <cstdint>
#include <atomic>
#include <cstdio>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace p3p3ds::n3ds {

struct GpuStats {
    std::uint64_t draws{}, triangles{}, skipped_prims{}, texture_uploads{}, texture_hits{}, texture_bytes{};
    std::uint64_t target_textures{}, cpu_presents{}, gpu_presents{}, cpu_to_target{}, frame_flushes{};
    std::uint64_t skipped_presents{}; // nothing new to show: no GPU frame, no buffer swap
    std::uint64_t model_draws{}, model_vertices{}; // transform-mode draws done by the vertex shader
    // CPU time (ARM11 system ticks) spent hashing texture data, converting
    // textures to PICA layout, and waiting in C3D_FrameBegin for the GPU.
    std::uint64_t hash_ticks{}, upload_ticks{}, wait_ticks{};
    // CPU time per draw step: target, texture and fragment state (prep),
    // vertex unpack or CPU transform (vertex), shader uniforms (uniform),
    // citro3d state emission and the draw command (submit).
    std::uint64_t prep_ticks{}, vertex_ticks{}, uniform_ticks{}, submit_ticks{};
    // Part of vertex_ticks for model draws: getting the shader vertices into
    // the arena (vertex cache lookup and copy, or unpacking).
    std::uint64_t fill_ticks{};
    // GPU command words added by draws (frames not flushed in between), and
    // why frames were submitted early: command buffer or vertex arena full.
    std::uint64_t command_words{}, counted_draws{}, command_flushes{}, arena_flushes{};
    std::uint64_t model_batches{}; // GPU draws that model draws were merged into
    std::uint64_t fast_draws{};    // model draws that joined a batch on the fast path
    std::uint64_t model_runs{};    // vertex blocks filled for runs of contiguous model draws
    std::uint64_t run_draws{};     // model draws that went into such a run
    // Texture pack (#23): uploads served from the pack, their bytes and the
    // CPU time spent finding and reading them (SD card reads included).
    std::uint64_t replaced_uploads{}, replaced_bytes{}, replace_ticks{};
    ge::TextureCacheStats cache{};
    // PICA time per submitted GPU frame without splitting: C3D_FrameEnd to the end of the
    // next C3D_FrameBegin wait, counted only when that wait was real (the GPU was still busy).
    // With splitting it is only the part after the last submission. splits: partial command
    // lists handed to the GPU before the frame ended (set_split).
    std::uint64_t pica_ticks{}, pica_frames{}, splits{};
    std::uint64_t prep_draws{}, prep_draws16{}; // slow-path draws; those into 16-bit PSP framebuffers
    // Geometry sent to the PICA: vertices (indices for indexed draws), vertices of
    // skinned model draws, vertex uniforms written, command words, render target binds.
    std::uint64_t pica_vertices{}, skin_vertices{}, uniform_sets{}, cmd_words{}, rt_binds{};
    std::uint64_t lit_vertices{}, light_terms{}; // lit model vertices; vertices x enabled lights
    std::uint64_t fast_light_terms{};            // of light_terms: directional diffuse-only (one_light_dir)
    // C3D_FrameBegin wait (ticks) and GPU frames, by whether the submitted frame used a
    // viewport clipped to the scissor rectangle (set_viewport_clip).
    std::uint64_t vp_wait[3]{}, vp_frames[3]{}; // by clip kind: 0 none, 1 viewport, 2 short framebuffer
    std::uint64_t lf_wait[2]{}, lf_frames[2]{}; // as vp_wait, by fast directional lights (set_fast_lights)
    std::uint32_t arena_peak{}, index_peak{}, cmd_peak_words{};
    std::uint64_t skipped_frames{}, skipped_draws{}; // set_frame_skip
    std::uint64_t gpu_busy_ticks{}, gpu_frames_done{}; // frame overlap: GPU busy time, GPU frames finished // largest use by one GPU frame (bytes, words)
    std::uint32_t textures{}, targets{};
};

// One texture conversion (upload diagnostics, sdmc:/p3p3ds/textures.csv).
struct UploadRecord {
    std::uint64_t frame{}, hash{};
    std::uint32_t address{}, width{}, height{}, format{}, clut_format{}, bytes{};
    std::uint32_t hash_ticks{}, decode_ticks{}, tile_ticks{};
    std::uint32_t cached_textures{}, cached_bytes{};
    // path 0 same size, 1 power of two, 2 generic, 3 direct CLUT; changed: key cached, contents differ
    std::uint8_t swizzled{}, path{}, changed{};
};

class GpuRenderer final : public ge::GeRenderer {
public:
    GpuRenderer();
    ~GpuRenderer() override;
    GpuRenderer(const GpuRenderer &) = delete;
    GpuRenderer &operator=(const GpuRenderer &) = delete;

    void draw(psprecomp::GuestMemory &memory, const ge::GeRegisters &regs, ge::Prim prim, std::uint32_t count,
              std::uint32_t vertex_address, std::uint32_t index_address) override;
    void transfer(psprecomp::GuestMemory &memory, const ge::GeRegisters &regs) override;
    void sync() override { close_run(); } // read the open run's vertices before the CPU runs
    [[nodiscard]] const ge::DrawStats &stats() const override { return draw_stats_; }

    // CPU store into guest EDRAM (GuestMemory::vram_write_observer).
    void note_cpu_write(std::uint32_t address, std::size_t bytes);
    // Shows the displayed PSP framebuffer on the top screen and ends the GPU frame.
    void present(psprecomp::GuestMemory &memory, const hle::DisplayFramebufInfo &fb);
    // Read on the rendering thread. Content generations include same-address redraws.
    [[nodiscard]] std::uint64_t presented_content_count() const { return presented_content_count_; }
    [[nodiscard]] std::uint64_t presented_source_version() const { return shown_seq_; }
    // Copies the last presented top-screen image to `rgb` (400x240, RGB, top row
    // first). Waits for the GPU. For frame dumps only.
    bool read_top_screen(std::vector<std::uint8_t> &rgb);

    [[nodiscard]] const GpuStats &gpu_stats() const { return gpu_stats_; }
    // Hand partial frames to the GPU while the frame is still being built (any thread).
    void set_split(bool on) { split_.store(on && split_ok_, std::memory_order_relaxed); }
    [[nodiscard]] bool split_on() const { return split_.load(std::memory_order_relaxed); }
    // Native resolution: draw the PSP's 480x272 frame at the top screen's 400x240
    // (about 26 % fewer pixels) instead of shrinking it with bilinear filtering.
    // Takes effect at the next frame.
    // Draw-cost capture (diagnostic): in up to `frames` heavy frames (the previous GPU
    // frame was still drawing 10 ms after submission) every GE draw is handed to the GPU
    // alone and timed; one CSV line per draw goes to `f` (frame,idx,ms,draw details).
    void set_capture(std::FILE *f, unsigned frames, std::uint64_t min_wait_ticks) {
        capture_file_ = f;
        capture_left_ = frames;
        capture_min_wait_ = min_wait_ticks;
    }
    // Drawing-area clipping (pixels outside the PSP scissor are rasterised and discarded):
    // 1 viewport clipped to the scissor rectangle (geometry cut before rasterisation;
    //   the changed clip-space mapping rounds slightly differently),
    // 2 native mode: framebuffer bound as its top 256 rows with the same viewport and
    //   matrices (same arithmetic; saves time only if the GPU skips rows outside it),
    // 3 frames rotate through 0, 1, 2 (for timing); 0 off.
    void set_viewport_clip(int mode) { vp_mode_req_.store(mode, std::memory_order_relaxed); }
    [[nodiscard]] int viewport_clip_mode() const { return vp_mode_req_.load(std::memory_order_relaxed); }
    // Frame overlap: the next GPU frame is built (second command buffer, vertex area and
    // top-screen image) while the GPU still draws the previous one. Takes effect at the
    // next frame boundary; no effect unless the constructor found memory for it.
    void set_pipeline(bool on) { pipe_req_.store(on, std::memory_order_relaxed); }
    [[nodiscard]] bool pipeline_requested() const { return pipe_req_.load(std::memory_order_relaxed) && pipe_ok_; }
    // Directional diffuse-only lights through the shorter one_light_dir (same result):
    // 0 off, 1 on, 2 every other frame (for timing).
    void set_fast_lights(int mode) { lf_mode_req_.store(mode, std::memory_order_relaxed); }
    [[nodiscard]] int fast_lights_mode() const { return lf_mode_req_.load(std::memory_order_relaxed); }
    // Adaptive frame skipping (frame overlap only): while the GPU needs more than 32 ms per
    // drawn frame, every other frame is not drawn (no GPU commands, no present; the game,
    // its GE lists and audio run as usual), until it needs less than 27 ms.
    // 2 (tests): skip every other frame regardless of GPU time.
    void set_frame_skip(int mode) { skip_req_.store(mode, std::memory_order_relaxed); }
    [[nodiscard]] int frame_skip_requested() const { return skip_req_.load(std::memory_order_relaxed); }
    [[nodiscard]] float gpu_cost_ms() const { return gpu_cost_ms_.load(std::memory_order_relaxed); }
    void set_native(bool on) { native_req_.store(on, std::memory_order_relaxed); }
    // At native resolution, screen-space draws whose TFLT register (0xC6) has a bit
    // of `marker` set and whose PSP-pixel bounds lie in [x0, x1] x [y0, y1] are drawn
    // one PSP pixel per target pixel, moved by (dx, dy) target pixels (whole pixels:
    // texels land on pixels). marker 0: off.
    struct PixelExact { std::uint32_t marker = 0; float x0 = 0, y0 = 0, x1 = 0, y1 = 0, dx = 0, dy = 0; };
    void set_pixel_exact(const PixelExact &p) { pixel_exact_ = p; }
    [[nodiscard]] bool native_requested() const { return native_req_.load(std::memory_order_relaxed); }
    // GPU cost probe (diagnostic only, wrong pictures): 0 normal, 1 draws clipped to a
    // 16x16 corner (no pixel fill), 2 every texture replaced by one 8x8 texture,
    // 3 no depth test or write, 4 no blending, 6 vertex shader without skinning or
    // lighting, 7 without lighting.
    void set_probe(int mode) { probe_.store(mode, std::memory_order_relaxed); }
    [[nodiscard]] int probe() const { return probe_.load(std::memory_order_relaxed); }
    // Texture replacement from a New 3DS pack (sdmc:/p3p3ds/textures); nullptr: off.
    void set_texture_pack(std::shared_ptr<const ge::TexturePack> pack) {
        replacer_ = pack ? std::make_unique<ge::TextureReplacer>(std::move(pack)) : nullptr;
    }
    [[nodiscard]] const ge::VertexCacheStats &vertex_cache_stats() const { return vertex_cache_.stats(); }
    [[nodiscard]] bool vertex_cache_enabled() const { return vertex_cache_enabled_; }
    // Developer options (config.ini cpu_vertices, vertex_cache), set before the first draw.
    void set_vertex_options(bool cpu_vertices, bool vertex_cache) {
        cpu_vertices_ = cpu_vertices;
        vertex_cache_enabled_ = vertex_cache;
    }
    // The last presented picture came from guest memory (CPU-written, e.g. a movie frame).
    [[nodiscard]] bool last_present_from_cpu() const { return last_present_cpu_; }
    // Diagnostic trace (sdmc:/p3p3ds/gpu_trace.txt present): one line per present
    // and per non-model draw until `presents` presents were written.
    void set_trace(std::FILE *file, std::uint32_t presents, bool texels = true) {
        trace_left_ = presents;
        trace_texels_ = texels;
        trace_ = file;
    }
    // Set before the render worker starts. Coarse renderer counters stay on.
    void set_draw_timing(bool on) { time_draws_ = on; }
    // Upload diagnostics: records are appended by the thread that renders and
    // taken (swapped out) by the main thread while the GE worker is idle.
    void set_upload_log(bool on) { log_uploads_ = on; }
    void take_upload_log(std::vector<UploadRecord> &out) {
        out.clear();
        out.swap(upload_log_);
    }

private:
    bool log_uploads_{false};
    std::vector<UploadRecord> upload_log_;
    // Screen vertex (CPU-transformed): v0 (x*w, y*w, z*w, w), v2 texels, v3 colour.
    struct Vertex {
        float x, y, z, w;
        float u, v;
        std::uint8_t r, g, b, a;
    };
    // Model vertex for the GPU transform: v0 position, v1 normal, v2 UV,
    // v3 colour, v4/v5 skinning weights (only in the skinned layout).
    struct ShaderVertex {
        float x, y, z;
        float nx, ny, nz;
        float u, v;
        std::uint8_t r, g, b, a;
        float w[8];
    };
    enum class Layout { Screen, Model, Skinned };
    struct Target {
        std::uint32_t address{}, format{};
        C3D_Tex tex{};
        C3D_RenderTarget *rt{};
        std::uint64_t gpu_seq{}, cpu_seq{};
    };
    struct CachedTexture {
        C3D_Tex tex{};
        std::uint64_t hash{};
        std::uint32_t width{}, height{}, bytes{};
        std::uint64_t last_frame{};    // GPU frame that last sampled it (gpu_frame_)
        std::uint64_t checked_frame{}; // present whose guest data it was compared with (frame_)
    };

    void begin_frame();
    void flush_frame();
    Target *target_for(std::uint32_t address, std::uint32_t format, bool create);
    Target *target_containing(std::uint32_t address);
    void bind_target(Target &t);
    void upload_guest_framebuffer(psprecomp::GuestMemory &memory, std::uint32_t address, std::uint32_t stride,
                                  std::uint32_t format);
    void blit(C3D_Tex &source, float src_w, float src_h, bool to_screen);
    const C3D_Tex *bind_texture(psprecomp::GuestMemory &memory, const ge::GeRegisters &regs, float &scale_u, float &scale_v,
                                bool through, std::uint16_t max_v);
    void apply_fragment_state(const ge::GeRegisters &regs, bool textured, bool clear_mode, bool no_cull);
    Vertex *alloc_vertices(std::uint32_t count, std::uint32_t &first);
    void *alloc_linear(std::uint32_t bytes, std::uint32_t align);
    void use_buffer(Layout layout);
    void set_scissor(const ge::GeRegisters &regs);
    void set_uniform(int loc, float x, float y, float z, float w);
    void set_matrix(int loc, const C3D_Mtx &m);
    void set_bool(int loc, bool value);
    void use_screen_vertices(float scale_u, float scale_v);
    void draw_model(psprecomp::GuestMemory &memory, const ge::GeRegisters &regs, const ge::VertexLayout &layout, ge::Prim prim,
                    std::uint32_t count, std::uint32_t vertex_address, std::uint32_t index_address, bool start, bool textured,
                    float scale_u, float scale_v);
    void set_model_uniforms(const ge::GeRegisters &regs, const ge::VertexLayout &layout, bool textured, float scale_u, float scale_v);
    // Shader vertices lo .. lo + n - 1 of the guest buffer into `out` (vertex
    // cache copy or unpack).
    void fill_model_vertices(psprecomp::GuestMemory &memory, const ge::GeRegisters &regs, const ge::VertexLayout &layout,
                             std::uint32_t vertex_address, std::uint32_t lo, std::uint32_t n, std::uint8_t *out);
    // Fills the open run's block and returns its unused tail to the arena.
    void close_run();
    void flush_batch();
    void evict_textures(std::uint32_t needed);
    [[noreturn]] void fail(const char *what);
    void release();

    ge::DrawStats draw_stats_;
    GpuStats gpu_stats_;
    shaderProgram_s program_{};
    DVLB_s *dvlb_{};
    struct Uniforms {
        int screen{-1}, world{-1}, bones{-1}, uvxf{-1}, emissive{-1}, matamb{-1}, matdif{-1}, matspe{-1}, sceneamb{-1};
        int matsel{-1}, misc{-1}, lpos{-1}, ldir{-1}, latt{-1}, lspot{-1}, lamb{-1}, ldif{-1}, lspe{-1};
        int skin{-1}, light{-1}, lights[4]{-1, -1, -1, -1}, lights_fast[4]{-1, -1, -1, -1};
    } u_;
    // Last values written per float uniform register / bool, so unchanged
    // uniforms add no GPU commands.
    float uniform_cache_[96][4]{};
    bool uniform_known_[96]{};
    int bool_cache_[16]{};
    C3D_AttrInfo attr_[3]{};
    // Every layout's attribute buffer starts at arena_ (draws address their
    // vertices by index), so its configuration is sent only when the layout
    // changes, not per draw.
    Layout attr_bound_{Layout::Screen};
    bool attr_valid_{};
    // GE registers the fragment state was last built from, the bound texture
    // and the scissor: unchanged state is not set again (citro3d re-sends
    // every block that is set, whether or not it changed). blit() sets its
    // own state and clears state_valid_.
    std::array<std::uint32_t, 20> frag_key_{};
    std::uint32_t scissor_key_[2]{};
    const C3D_Tex *bound_tex_{};
    C3D_Tex bound_tex_copy_{};
    bool state_valid_{};
    // Batching: consecutive model draws whose state, uniforms included, is
    // identical (batch_sig_) become one indexed triangle-list draw. The
    // pending draw is submitted before anything else touches the GPU.
    // 37 state words, 40 matrix words, up to 96 bone words, 80 light/material words.
    static constexpr std::size_t kMaxModelBatchWords = 37u + 40u + 96u + 80u;
    std::array<std::uint32_t, kMaxModelBatchWords> sig_{}, batch_sig_{};
    std::size_t sig_size_{}, batch_sig_size_{};
    std::uint32_t batch_index_count_{};
    const Target *batch_target_{};
    Layout batch_layout_{Layout::Model};
    bool batch_active_{};
    std::uint32_t index_used_{}; // bytes of the index area (after the vertex arena) used this GPU frame
    // The last model draw that went through the full path: its GE state
    // version and what was derived from it (fast path in draw()).
    bool fast_valid_{}, fast_textured_{};
    std::uint64_t fast_version_{}, fast_frame_{};
    Target *fast_target_{};
    ge::VertexLayout fast_layout_{};
    float fast_su_{1.0f}, fast_sv_{1.0f};
    // Step timing samples every 16th draw (svcGetSystemTick is a system call).
    std::uint32_t timed_seq_{};
    bool time_draws_{};
    bool timed_{};
    u64 tick_cost_{}; // ticks of one svcGetSystemTick, measured at start and subtracted per step
    // Model draws: the screen matrix and the lighting setup with the GE
    // registers they were built from (rebuilt only when those change).
    std::array<std::uint32_t, 36> screen_key_{};
    C3D_Mtx screen_mtx_{};
    bool screen_valid_{};
    std::array<std::uint32_t, 81> light_key_{};
    ge::LightingSetup light_{};
    bool light_valid_{};
    bool cpu_vertices_{}; // config.ini cpu_vertices: every draw through the CPU transform
    // Shader vertices of model draws kept across frames while their guest
    // bytes stay the same (main heap; config.ini vertex_cache = 0 turns it off).
    ge::VertexCache vertex_cache_{2u << 20};
    // Non-indexed model draws whose vertices follow each other in guest
    // memory share one arena block, filled once when the run ends (the first
    // battle: about 2,000 draws per frame of 4 vertices). While a run is open
    // nothing else is allocated from the arena (alloc_linear closes it).
    ge::ModelRun run_;
    ge::VertexLayout run_layout_{};
    ge::GeRegisters run_regs_{};                 // material colour registers of the run (0x55, 0x58)
    psprecomp::GuestMemory *run_memory_{};
    std::uint32_t run_offset_{};                 // arena offset of the run's block
    bool vertex_cache_enabled_{true};
    C3D_RenderTarget *top_{};
    void *shared_depth_{};
    C3D_Tex fallback_{}; // CPU-converted guest framebuffer (512x512 RGBA8, linear memory)
    std::vector<Target> targets_;
    Target *bound_{};
    bool bound_screen_{};
    std::unordered_map<std::uint64_t, CachedTexture> textures_;
    bool last_tex_valid_{false};
    std::uint64_t last_tex_key_{0};
    CachedTexture *last_tex_entry_{nullptr};
    ge::DeferredTextures<C3D_Tex> deferred_free_;
    std::uint8_t *arena_{};       // linear memory for vertices and indices of the open GPU frame
    std::uint32_t arena_used_{};
    std::vector<ge::ModelVertex> model_;
    std::uint32_t last_alloc_{}; // offset of the latest allocation (unused tail can be returned)
    bool in_frame_{};
    std::uint64_t frame_{1}, seq_{}; // frame_ counts presents, also those that submit nothing
    std::uint64_t gpu_frame_{};      // GPU frames begun: decides what the GPU may still read
    std::FILE *trace_{};
    std::uint32_t trace_left_{};
    bool trace_texels_ = true; // decoded texel counts per textured draw (slow)
    std::uint32_t trace_dumps_{}; // light trace: large textures saved at upload
    std::vector<ge::ScreenVertex> screen_;
    std::vector<std::uint32_t> bleed_tmp_;   // bleed_transparent[_tiled] scratch
    std::vector<std::uint64_t> bleed_masks_; // bleed_transparent_tiled tile masks
    std::vector<std::uint32_t> rgba_;
    std::unique_ptr<ge::TextureReplacer> replacer_;
    // What fallback_ holds: guest framebuffer address and the target's cpu_seq
    // at upload time (re-upload only after new CPU writes).
    std::uint32_t fallback_address_{};
    std::uint64_t fallback_seq_{~0ull};
    std::uint64_t fallback_frame_{}; // GPU frame that last sampled fallback_
    std::atomic<bool> last_present_cpu_{}; // written by the GE worker thread, read by the game's thread
    // What the top screen shows: source texture and its version (gpu_seq of
    // a target, or fallback_seq_ for a CPU picture).
    const C3D_Tex *shown_{};
    std::uint64_t shown_seq_{~0ull};
    std::uint64_t presented_content_count_{};
    void end_frame();
    // Splitting (set_split): every kSplitDraws GPU draws the commands so far go to the GPU,
    // which then draws them while this thread prepares the rest of the frame.
    std::atomic<bool> split_{};
    std::atomic<int> probe_{};
    std::atomic<bool> native_req_{};
    std::atomic<int> vp_mode_req_{};
    std::atomic<int> lf_mode_req_{};
    bool lf_on_{}, submitted_lf_{};
    // Frame overlap (set_pipeline). Each slot holds one GPU frame: its own GX queue,
    // half of citro3d's command buffer, a vertex/index area and a top-screen image.
    // A finished slot's queue callback starts the other slot's queue, so the GPU runs
    // frames in order while the GE worker builds the next one.
    struct Slot {
        gxCmdQueue_s queue{};
        std::uint8_t *arena{};
        u32 *cmd{};
        C3D_RenderTarget *top{};
        ge::DeferredTextures<C3D_Tex> deferred; // textures freed once this slot's frame has been drawn
        bool closed{}, swap{}, begun{};
        std::atomic<bool> done{true};
    };
    Slot slots_[2];
    int slot_{1};               // slot being built (pipe_)
    int running_{-1};           // slot whose queue libctru is running, -1 none (under chain_lock_)
    bool pipe_{}, pipe_ok_{}, present_pending_{};
    std::atomic<bool> pipe_req_{};
    LightLock chain_lock_{};
    LightEvent slot_event_{};
    u32 *fb_[2]{};              // top-screen framebuffers; fb_next_ receives the next presented frame
    int fb_next_{};
    int last_present_slot_{};   // slot holding the newest top-screen picture (read_top_screen)
    // GPU busy accounting (under chain_lock_): busy from when the running queue gets entries
    // until it runs dry; each finished slot is charged the busy time since the previous one.
    u64 gpu_busy_since_{}, busy_at_done_{};
    std::atomic<float> gpu_cost_ms_{0.0f}; // smoothed GPU ms per drawn frame
    std::atomic<int> skip_req_{};
    bool skipping_{}, skip_frame_{};
    std::uint32_t last_flip_addr_{}; // framebuffer the game displayed last (frame skipping)
    bool hold_until_flip_{};         // after a skipped frame: present nothing until the next flip
    void gpu_work_added_locked(int slot, std::uint16_t entries_before);
    void frame_boundary();
    static void slot_finished(gxCmdQueue_s *queue);
    void finish_slot_locked(int i);
    void pipe_wait(int i);
    void pipe_begin();
    void pipe_close(bool present);
    void pipe_enter();
    void pipe_leave();
    [[nodiscard]] gxCmdQueue_s *work_queue();
    [[nodiscard]] C3D_RenderTarget *present_target() { return pipe_ ? slots_[slot_].top : top_; }
    bool vp_on_{}, fb_short_{}, fb_short_bound_{};
    int clip_kind_{}, submitted_clip_{};
    float vp_kx_{1.0f}, vp_bx_{0.0f}, vp_ky_{1.0f}, vp_by_{0.0f}; // NDC correction for the clipped viewport
    std::uint32_t vp_[4]{};                                          // viewport emitted (x, y, w, h); w 0: unknown
    C3D_Mtx vp_adjust(const C3D_Mtx &m) const;
    std::FILE *capture_file_{};
    unsigned capture_left_{}, capture_cool_{}, capture_idx_{};
    bool capturing_{};
    std::uint64_t last_wait_ticks_{}, capture_min_wait_{};
    std::string capture_text_;
    char capture_draw_[160]{};
    void capture_flush();
    bool native_{};
    float sx_{1.0f}, sy_{1.0f}; // target pixels per PSP pixel (set_native)
    PixelExact pixel_exact_{};
    int probe_applied_{};
    C3D_Tex probe_tex_{};
    bool split_ok_{};                        // citro3d's queue found where expected (constructor)
    std::uint64_t split_draws_{}, end_tick_{};
    std::uint32_t frame_cmd_words_{}; // command words already split off in this GPU frame
    std::uint32_t arena_flushed_{}, index_flushed_{}; // bytes already written back from the data cache
    void split_frame();
};

} // namespace p3p3ds::n3ds
