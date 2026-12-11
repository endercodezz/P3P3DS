// PICA200 backend for the PSP GE (see gpu_renderer.hpp).
// GE register meanings: PSPSDK psp/pspsdk/src/gu/pspgu.h / pspge.h, as used by
// the software renderer (core/src/ge/software_renderer.cpp), which stays the
// reference for every mapping below. PICA/citro3d behaviour: 3ds/citro3d
// sources (depth range [-1,0]: source/maths/mtx_orthotilt.c; tiled texture
// and framebuffer layout: 8x8 Morton tiles).
#include "gpu_renderer.hpp"

#include "ge_shbin.h"
#include "psprecomp/guest_memory.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <stdexcept>

namespace p3p3ds::n3ds {
namespace {

constexpr std::uint32_t kTargetSize = 512;          // PSP framebuffers: stride <= 512, 272 rows
constexpr std::uint32_t kMaxTargets = 4;            // 1 MiB of VRAM each
constexpr std::uint32_t kVertexBytes = 1u << 20;    // vertices and indices per GPU frame
static_assert(kVertexBytes / 28u < 0x10000u, "u16 indices count vertices from the arena start");
constexpr std::uint32_t kIndexBytes = 256u << 10; // batched model indices per GPU frame, after the vertices
constexpr std::uint32_t kRunVertices = 1024;      // vertices reserved for a run of contiguous model draws
constexpr std::uint32_t kTextureBudget = 6u << 20;  // linear memory for decoded textures
constexpr std::uint32_t kCommandBufferBytes = 0xC0000; // C3D_Init
constexpr std::uint32_t kSplitDraws = 16;  // GPU draws per partial command list (set_split)
constexpr std::uint16_t kQueueSpare = 8;   // queue entries kept free for clears and FrameEnd
// Submit the queued frame when the citro3d command buffer (kCommandBufferBytes)
// is this full: GPUCMD_Add panics (svcBreak) on overflow. One draw adds a few
// KiB at most. Measured on hardware: a frame left open across vblanks (no new
// picture to present) overflowed at the first Shadow with a draw-count rule,
// and again with C3D_GetCmdBufUsage(), which is only updated when a frame is
// submitted (3ds/citro3d/source/base.c). The live fill comes from libctru.
constexpr float kCmdBufFlushUsage = 0.75f;

float command_buffer_fill() {
    u32 *buffer = nullptr;
    u32 size = 0, offset = 0;
    GPUCMD_GetBuffer(&buffer, &size, &offset);
    return size != 0u ? static_cast<float>(offset) / static_cast<float>(size) : 0.0f;
}
// Orientation, measured in Azahar with test bars drawn both by the GPU and by
// CPU tiling: a texture's memory rows run bottom-up (memory row k is sampled
// at t = (h - 1 - k) / h), and NDC y growing with PSP y puts PSP row y where
// t = y / 512 reads it back. So targets need no flip, every CPU upload stores
// PSP row y in memory row h - 1 - y (tiled_row), and the top-screen projection
// keeps image row 0 at the top. Scissor rectangles are in PSP y.
constexpr float kTargetYSign = 1.0f;

constexpr std::uint32_t kTransferFlags =
    GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(0) | GX_TRANSFER_RAW_COPY(0) |
    GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) | GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB8) |
    GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO);

std::uint32_t r24(const ge::GeRegisters &g, std::uint32_t i) { return g.reg[i] & 0xFFFFFFu; }
bool on(const ge::GeRegisters &g, std::uint32_t i) { return (g.reg[i] & 1u) != 0u; }

// Texture filter (0xC6) and wrap (0xC7) of the draw.
void set_texture_params(C3D_Tex *tex, const ge::GeRegisters &regs) {
    const auto filter_reg = r24(regs, 0xC6), wrap_reg = r24(regs, 0xC7);
    C3D_TexSetFilter(tex, (filter_reg >> 8) & 1u ? GPU_LINEAR : GPU_NEAREST, filter_reg & 1u ? GPU_LINEAR : GPU_NEAREST);
    C3D_TexSetWrap(tex, wrap_reg & 1u ? GPU_CLAMP_TO_EDGE : GPU_REPEAT, (wrap_reg >> 8) & 1u ? GPU_CLAMP_TO_EDGE : GPU_REPEAT);
}

// Memory row holding image row y of a texture h rows tall (see kTargetYSign).
std::uint32_t tiled_row(std::uint32_t y, std::uint32_t h) { return h - 1u - y; }

// Offset of texel (x, y) in a PICA tiled surface of width w (8x8 Morton tiles).
std::uint32_t tiled_index(std::uint32_t x, std::uint32_t y, std::uint32_t w) { return ge::pica_tiled_index(x, y, w); }

// RGBA (r in the low byte) -> PICA texel formats (shared with the host tests: ge/geometry.hpp).
ge::PicaTexel pica_texel(GPU_TEXCOLOR f) {
    switch (f) {
    case GPU_RGB565: return ge::PicaTexel::Rgb565;
    case GPU_RGBA5551: return ge::PicaTexel::Rgba5551;
    case GPU_RGBA8: return ge::PicaTexel::Rgba8;
    default: return ge::PicaTexel::Rgba4;
    }
}
std::uint32_t to_rgba8(std::uint32_t c) { return ge::pica_rgba8(c); }
std::uint16_t to_16(std::uint32_t c, GPU_TEXCOLOR f) { return ge::pica_16(c, pica_texel(f)); }

GPU_TEXCOLOR pica_format(const ge::TextureInfo &t) {
    const auto f = t.format <= 2 ? t.format : t.format <= 7 ? t.clut_format : 3u;
    return f == 0 ? GPU_RGB565 : f == 1 ? GPU_RGBA5551 : f == 2 ? GPU_RGBA4 : GPU_RGBA8;
}

GPU_BLENDFACTOR blend_factor(std::uint32_t f, bool src_side, std::uint32_t fixed, bool &uses_constant) {
    switch (f) {
    case 0: return src_side ? GPU_DST_COLOR : GPU_SRC_COLOR;
    case 1: return src_side ? GPU_ONE_MINUS_DST_COLOR : GPU_ONE_MINUS_SRC_COLOR;
    case 2: case 6: return GPU_SRC_ALPHA;           // 6-9: doubled alpha, approximated
    case 3: case 7: return GPU_ONE_MINUS_SRC_ALPHA;
    case 4: case 8: return GPU_DST_ALPHA;
    case 5: case 9: return GPU_ONE_MINUS_DST_ALPHA;
    default:
        if (fixed == 0u) return GPU_ZERO;
        if (fixed == 0xFFFFFFu) return GPU_ONE;
        uses_constant = true;
        return GPU_CONSTANT_COLOR;
    }
}

C3D_Mtx target_projection(float sx, float sy) {
    // (x*w, y*w, z*w, w) in PSP screen pixels -> clip space of a 512x512 target,
    // scaled by (sx, sy) for native-resolution rendering (set_native).
    C3D_Mtx m;
    Mtx_Zeros(&m);
    m.r[0].x = 2.0f * sx / kTargetSize; m.r[0].w = -1.0f;
    m.r[1].y = kTargetYSign * 2.0f * sy / kTargetSize; m.r[1].w = -kTargetYSign;
    m.r[2].z = -1.0f / 65535.0f; // depth 0..65535 -> [0,-1]
    m.r[3].w = 1.0f;
    return m;
}

// Transparent texels (alpha 0) next to visible ones take the average colour of
// those neighbours (wrapping like GE_REPEAT); they stay invisible. Only bilinear
// filtering mixes them in: at 400x240 a 2D image is sampled between texels, so a
// transparent white margin inside it gave a light line (portrait blink bands).
// True when a texel with alpha 0 cannot show in this draw: the texture's alpha
// reaches the fragment (TCC_RGBA) and the alpha test rejects 0, or the blend
// weights the colour by source alpha (add/subtract equations).
bool alpha0_hidden(const ge::GeRegisters &regs) {
    if ((r24(regs, 0xC9) & 0x100u) == 0u) return false;
    if (on(regs, 0x22)) {
        const std::uint32_t at = r24(regs, 0xDB), func = at & 7u, ref = (at >> 8) & 0xFFu;
        const bool zero_passes = func == 1u || (func == 2u && ref == 0u) || (func == 3u && ref != 0u) ||
                                 (func == 4u && ref != 0u) || func == 5u || (func == 7u && ref == 0u);
        if (!zero_passes) return true;
    }
    if (on(regs, 0x21)) {
        const std::uint32_t mode = r24(regs, 0xDF), src = mode & 0xFu;
        if ((src == 2u || src == 6u) && ((mode >> 8) & 0xFu) <= 2u) return true;
    }
    return false;
}

void bleed_transparent(std::vector<std::uint32_t> &px, std::uint32_t w, std::uint32_t h, std::vector<std::uint32_t> &rows) {
    if (w == 0u || h == 0u) return;
    // Per row: bit 0 has a transparent texel, bit 1 a visible one.
    rows.assign(h, 0u);
    std::uint32_t all = 0;
    for (std::uint32_t y = 0; y < h; ++y) {
        const std::uint32_t *r = px.data() + static_cast<std::size_t>(y) * w;
        std::uint32_t f = 0;
        for (std::uint32_t x = 0; x < w && f != 3u; ++x) f |= (r[x] >> 24) == 0u ? 1u : 2u;
        rows[y] = f;
        all |= f;
    }
    if (all != 3u) return;
    for (std::uint32_t y = 0; y < h; ++y) {
        const std::uint32_t ym = y != 0u ? y - 1u : h - 1u, yp = y + 1u < h ? y + 1u : 0u;
        if ((rows[y] & 1u) == 0u || ((rows[ym] | rows[y] | rows[yp]) & 2u) == 0u) continue;
        const std::uint32_t *r0 = px.data() + static_cast<std::size_t>(ym) * w, *r2 = px.data() + static_cast<std::size_t>(yp) * w;
        std::uint32_t *r1 = px.data() + static_cast<std::size_t>(y) * w;
        for (std::uint32_t x = 0; x < w; ++x) {
            if ((r1[x] >> 24) != 0u) continue;
            const std::uint32_t xm = x != 0u ? x - 1u : w - 1u, xp = x + 1u < w ? x + 1u : 0u;
            const std::uint32_t n[8] = {r1[xm], r1[xp], r0[x], r2[x], r0[xm], r0[xp], r2[xm], r2[xp]};
            std::uint32_t r = 0, g = 0, b = 0, k = 0;
            for (const std::uint32_t v : n)
                if ((v >> 24) != 0u) {
                    r += v & 0xFFu;
                    g += (v >> 8) & 0xFFu;
                    b += (v >> 16) & 0xFFu;
                    ++k;
                }
            if (k != 0u) r1[x] = r / k | (g / k) << 8 | (b / k) << 16;
        }
    }
}

// Texel m of an 8x8 Morton tile <-> bit y*8+x of a row-major tile mask.
struct MortonBits {
    std::uint8_t bit[64];
    std::uint8_t morton[64];
};
constexpr MortonBits make_morton_bits() {
    MortonBits t{};
    for (unsigned m = 0; m < 64u; ++m) {
        const unsigned x = (m & 1u) | ((m >> 1) & 2u) | ((m >> 2) & 4u), y = ((m >> 1) & 1u) | ((m >> 2) & 2u) | ((m >> 3) & 4u);
        t.bit[m] = static_cast<std::uint8_t>(y * 8u + x);
        t.morton[y * 8u + x] = static_cast<std::uint8_t>(m);
    }
    return t;
}
constexpr MortonBits kMortonBits = make_morton_bits();

// The same on a PICA RGBA8 surface (8x8 Morton tiles, alpha in the low byte), as
// convert_clut_to_pica writes it. A 64-bit mask of visible texels per tile, grown
// by one texel (into neighbouring tiles too), picks the transparent texels to fix.
void bleed_transparent_tiled(std::uint32_t *d, std::uint32_t w, std::uint32_t h, std::vector<std::uint64_t> &masks,
                             std::vector<std::uint32_t> &offsets) {
    const std::uint32_t tw = w >> 3, th = h >> 3, tiles = tw * th;
    if (tiles == 0u) return;
    masks.assign(static_cast<std::size_t>(tiles) * 2u, 0u);
    std::uint64_t *vis = masks.data(), *grown = vis + tiles;
    bool clear = false, visible = false;
    for (std::uint32_t t = 0; t < tiles; ++t) {
        const std::uint32_t *p = d + static_cast<std::size_t>(t) * 64u;
        std::uint64_t v = 0;
        for (std::uint32_t m = 0; m < 64u; ++m)
            if ((p[m] & 0xFFu) != 0u) v |= std::uint64_t{1} << kMortonBits.bit[m];
        vis[t] = v;
        visible = visible || v != 0u;
        clear = clear || v != ~std::uint64_t{0};
    }
    if (!clear || !visible) return;
    constexpr std::uint64_t kCol0 = 0x0101010101010101ull, kCol7 = kCol0 << 7;
    for (std::uint32_t ty = 0; ty < th; ++ty)
        for (std::uint32_t tx = 0; tx < tw; ++tx) {
            const std::uint64_t v = vis[ty * tw + tx], l = vis[ty * tw + (tx != 0u ? tx - 1u : tw - 1u)],
                                r = vis[ty * tw + (tx + 1u < tw ? tx + 1u : 0u)];
            grown[ty * tw + tx] = v | ((v << 1) & ~kCol0) | ((v >> 1) & ~kCol7) | ((l & kCol7) >> 7) | ((r & kCol0) << 7);
        }
    offsets.resize(static_cast<std::size_t>(w) + h);
    std::uint32_t *col = offsets.data(), *row = col + w;
    for (std::uint32_t x = 0; x < w; ++x) col[x] = (x >> 3) * 64u + ((x & 1u) | ((x & 2u) << 1) | ((x & 4u) << 2));
    for (std::uint32_t r = 0; r < h; ++r) row[r] = (r >> 3) * tw * 64u + (((r & 1u) << 1) | ((r & 2u) << 2) | ((r & 4u) << 3));
    static constexpr std::uint32_t kRecip[9] = {0, 65536, 32768, 21846, 16384, 13108, 10923, 9363, 8192};
    for (std::uint32_t ty = 0; ty < th; ++ty)
        for (std::uint32_t tx = 0; tx < tw; ++tx) {
            const std::uint32_t t = ty * tw + tx;
            const std::uint64_t g = grown[t], up = grown[(ty != 0u ? ty - 1u : th - 1u) * tw + tx],
                                down = grown[(ty + 1u < th ? ty + 1u : 0u) * tw + tx];
            std::uint64_t todo = (g | (g << 8) | (g >> 8) | (up >> 56) | (down << 56)) & ~vis[t];
            while (todo != 0u) {
                const unsigned b = static_cast<unsigned>(__builtin_ctzll(todo));
                todo &= todo - 1u;
                const std::uint32_t x = tx * 8u + (b & 7u), r = ty * 8u + (b >> 3);
                const std::uint32_t xm = col[x != 0u ? x - 1u : w - 1u], xp = col[x + 1u < w ? x + 1u : 0u], xc = col[x];
                const std::uint32_t rm = row[r != 0u ? r - 1u : h - 1u], rp = row[r + 1u < h ? r + 1u : 0u], rc = row[r];
                const std::uint32_t n[8] = {d[rc + xm], d[rc + xp], d[rm + xc], d[rp + xc], d[rm + xm], d[rm + xp], d[rp + xm], d[rp + xp]};
                std::uint32_t c1 = 0, c2 = 0, c3 = 0, k = 0;
                for (const std::uint32_t v : n)
                    if ((v & 0xFFu) != 0u) {
                        c1 += (v >> 8) & 0xFFu;
                        c2 += (v >> 16) & 0xFFu;
                        c3 += v >> 24;
                        ++k;
                    }
                const std::uint32_t q = kRecip[k]; // average by reciprocal (no divide instruction on the ARM11)
                d[static_cast<std::size_t>(t) * 64u + kMortonBits.morton[b]] = ((c1 * q) >> 16) << 8 | ((c2 * q) >> 16) << 16 | ((c3 * q) >> 16) << 24;
            }
        }
}

// Row-major 4x4 product a * b.
C3D_Mtx multiply(const C3D_Mtx &a, const C3D_Mtx &b) {
    C3D_Mtx m;
    Mtx_Multiply(&m, &a, &b);
    return m;
}

// Rows of a GE 4x3 matrix (four columns of three floats: x' = x*m0 + y*m3 +
// z*m6 + m9) as a 4x4 matrix with the row (0, 0, 0, 1).
C3D_Mtx ge_matrix43(const float *m) {
    C3D_Mtx r;
    Mtx_Zeros(&r);
    for (int j = 0; j < 3; ++j) {
        r.r[j].x = m[j]; r.r[j].y = m[3 + j]; r.r[j].z = m[6 + j]; r.r[j].w = m[9 + j];
    }
    r.r[3].w = 1.0f;
    return r;
}

C3D_Mtx screen_projection() {
    // Top screen, 400x240 with y down (rotated framebuffer), z = 0.5 -> -0.5.
    C3D_Mtx m;
    Mtx_OrthoTilt(&m, 0.0f, 400.0f, 240.0f, 0.0f, 0.0f, 1.0f, true);
    return m;
}

// citro3d 1.7.1 keeps its GX command queue as the first member of the context
// (source/internal.h) and starts it only in C3D_FrameEnd. Splitting needs it
// running mid-frame; the constructor checks the queue before splitting is allowed.
extern "C" unsigned char __C3D_Context[];
gxCmdQueue_s *c3d_queue() { return reinterpret_cast<gxCmdQueue_s *>(__C3D_Context); }
// The members that follow the queue in citro3d 1.7.1's context (source/internal.h).
struct C3DContextHead {
    gxCmdQueue_s queue;
    u32 *cmd_buf;
    size_t cmd_buf_size; // words
};
C3DContextHead *c3d_head() { return reinterpret_cast<C3DContextHead *>(__C3D_Context); }

} // namespace

// A start that fails (no linear memory or VRAM left) throws with what was
// missing: main() reports it in report.txt under stage "init gpu" instead of
// crashing later on a null buffer. What was made so far is released first.
[[noreturn]] void GpuRenderer::fail(const char *what) {
    char text[160];
    std::snprintf(text, sizeof text, "GPU renderer: %s (linear free %lu KiB, VRAM free %lu KiB)", what,
                  static_cast<unsigned long>(linearSpaceFree() / 1024u), static_cast<unsigned long>(vramSpaceFree() / 1024u));
    release();
    throw std::runtime_error(text);
}

GpuRenderer::GpuRenderer() {
    if (!C3D_Init(kCommandBufferBytes)) throw std::runtime_error("GPU renderer: C3D_Init failed (command buffer)");
    split_ok_ = c3d_queue()->maxEntries == 32u && c3d_queue()->entries != nullptr;
    top_ = C3D_RenderTargetCreate(240, 400, GPU_RB_RGBA8, -1);
    if (top_ == nullptr) fail("no top screen render target");
    C3D_RenderTargetSetOutput(top_, GFX_TOP, GFX_LEFT, kTransferFlags);
    // Frame overlap (set_pipeline): created now so that VRAM and linear memory are
    // reserved before the game's render targets and textures take them.
    LightLock_Init(&chain_lock_);
    LightEvent_Init(&slot_event_, RESET_ONESHOT);
    fb_[0] = reinterpret_cast<u32 *>(gfxGetFramebuffer(GFX_TOP, GFX_LEFT, nullptr, nullptr));
    gfxScreenSwapBuffers(GFX_TOP, false);
    fb_[1] = reinterpret_cast<u32 *>(gfxGetFramebuffer(GFX_TOP, GFX_LEFT, nullptr, nullptr));
    gfxScreenSwapBuffers(GFX_TOP, false);
    slots_[0].top = top_;
    slots_[1].top = C3D_RenderTargetCreate(240, 400, GPU_RB_RGBA8, -1);
    slots_[1].arena = static_cast<std::uint8_t *>(linearAlloc(kVertexBytes + kIndexBytes));
    const bool cmd_ok = c3d_head()->cmd_buf != nullptr && c3d_head()->cmd_buf_size == kCommandBufferBytes / 4u;
    for (int i = 0; i < 2; ++i) {
        slots_[i].queue.maxEntries = 32;
        slots_[i].queue.entries = static_cast<gxCmdEntry_s *>(std::malloc(32u * sizeof(gxCmdEntry_s)));
        gxCmdQueueSetCallback(&slots_[i].queue, &GpuRenderer::slot_finished, this);
        if (cmd_ok) slots_[i].cmd = c3d_head()->cmd_buf + static_cast<std::size_t>(i) * (kCommandBufferBytes / 8u);
    }
    pipe_ok_ = split_ok_ && cmd_ok && fb_[0] != fb_[1] && slots_[1].top != nullptr && slots_[1].arena != nullptr &&
               slots_[0].queue.entries != nullptr && slots_[1].queue.entries != nullptr;

    dvlb_ = DVLB_ParseFile(reinterpret_cast<u32 *>(const_cast<u8 *>(ge_shbin)), ge_shbin_size);
    if (dvlb_ == nullptr) fail("vertex shader not parsed");
    shaderProgramInit(&program_);
    shaderProgramSetVsh(&program_, &dvlb_->DVLE[0]);
    C3D_BindProgram(&program_);
    auto loc = [this](const char *name) { return shaderInstanceGetUniformLocation(program_.vertexShader, name); };
    u_.screen = loc("screen"); u_.world = loc("world"); u_.bones = loc("bones"); u_.uvxf = loc("uvxf");
    u_.emissive = loc("emissive"); u_.matamb = loc("matamb"); u_.matdif = loc("matdif"); u_.matspe = loc("matspe");
    u_.sceneamb = loc("sceneamb"); u_.matsel = loc("matsel"); u_.misc = loc("misc");
    u_.lpos = loc("lpos"); u_.ldir = loc("ldir"); u_.latt = loc("latt"); u_.lspot = loc("lspot");
    u_.lamb = loc("lamb"); u_.ldif = loc("ldif"); u_.lspe = loc("lspe");
    u_.skin = loc("skin"); u_.light = loc("light");
    for (int i = 0; i < 4; ++i) {
        char name[4] = {'l', static_cast<char>('0' + i), 0, 0};
        u_.lights[i] = loc(name);
        const char fast[4] = {'l', 'f', static_cast<char>('0' + i), 0};
        u_.lights_fast[i] = loc(fast);
    }
    for (auto &b : bool_cache_) b = -1;

    // Attribute layouts (shader inputs v0..v5). Inputs a layout lacks are
    // fixed zero attributes; the shader only reads them when skinning or
    // lighting is on, which only the model layouts do.
    {
        C3D_AttrInfo &a = attr_[0]; // screen
        AttrInfo_Init(&a);
        AttrInfo_AddLoader(&a, 0, GPU_FLOAT, 4);         // v0 (x*w, y*w, z*w, w)
        AttrInfo_AddLoader(&a, 2, GPU_FLOAT, 2);         // v2 texels
        AttrInfo_AddLoader(&a, 3, GPU_UNSIGNED_BYTE, 4); // v3 colour
        AttrInfo_AddFixed(&a, 1);
        AttrInfo_AddFixed(&a, 4);
        AttrInfo_AddFixed(&a, 5);
    }
    for (int k = 1; k < 3; ++k) {
        C3D_AttrInfo &a = attr_[k]; // model, skinned model
        AttrInfo_Init(&a);
        AttrInfo_AddLoader(&a, 0, GPU_FLOAT, 3);         // v0 position (w = 1)
        AttrInfo_AddLoader(&a, 1, GPU_FLOAT, 3);         // v1 normal
        AttrInfo_AddLoader(&a, 2, GPU_FLOAT, 2);         // v2 UV
        AttrInfo_AddLoader(&a, 3, GPU_UNSIGNED_BYTE, 4); // v3 colour
        if (k == 2) {
            AttrInfo_AddLoader(&a, 4, GPU_FLOAT, 4);     // v4 weights 0-3
            AttrInfo_AddLoader(&a, 5, GPU_FLOAT, 4);     // v5 weights 4-7
        } else {
            AttrInfo_AddFixed(&a, 4);
            AttrInfo_AddFixed(&a, 5);
        }
    }
    for (int reg : {1, 4, 5}) {
        C3D_FVec *f = C3D_FixedAttribGetWritePtr(reg);
        f->x = f->y = f->z = f->w = 0.0f;
    }

    arena_ = static_cast<std::uint8_t *>(linearAlloc(kVertexBytes + kIndexBytes));
    if (arena_ == nullptr) fail("no linear memory for the vertex arena");
    slots_[0].arena = arena_;
    pipe_ok_ = pipe_ok_ && arena_ != nullptr;
    {
        const u64 t0 = svcGetSystemTick();
        u64 t = t0;
        for (int i = 0; i < 64; ++i) t = svcGetSystemTick();
        tick_cost_ = (t - t0) / 64u;
    }
    for (int i = 1; i < 6; ++i) C3D_TexEnvInit(C3D_GetTexEnv(i));
    shared_depth_ = vramAlloc(C3D_CalcDepthBufSize(kTargetSize, kTargetSize, GPU_RB_DEPTH24_STENCIL8));
    if (shared_depth_ == nullptr) fail("no VRAM for the depth buffer");
    if (!C3D_TexInit(&fallback_, kTargetSize, kTargetSize, GPU_RGBA8)) fail("no linear memory for the framebuffer texture");
    if (C3D_TexInit(&probe_tex_, 8, 8, GPU_RGBA8)) {
        std::memset(probe_tex_.data, 0xFF, 8u * 8u * 4u);
        C3D_TexFlush(&probe_tex_);
    }
    targets_.reserve(kMaxTargets);
}

GpuRenderer::~GpuRenderer() {
    if (in_frame_) end_frame();
    if (pipe_) pipe_leave();
    for (auto &[key, t] : textures_) C3D_TexDelete(&t.tex);
    for (auto &t : deferred_free_) C3D_TexDelete(&t);
    for (auto &t : targets_) { C3D_RenderTargetDelete(t.rt); C3D_TexDelete(&t.tex); }
    if (trace_) std::fclose(trace_);
    release();
}

// Everything the constructor made, in reverse order; each part only if it was made.
void GpuRenderer::release() {
    if (probe_tex_.data != nullptr) C3D_TexDelete(&probe_tex_);
    if (fallback_.data != nullptr) C3D_TexDelete(&fallback_);
    if (shared_depth_ != nullptr) vramFree(shared_depth_);
    if (slots_[1].arena != nullptr) linearFree(slots_[1].arena);
    if (slots_[1].top != nullptr) C3D_RenderTargetDelete(slots_[1].top);
    for (auto &sl : slots_) {
        std::free(sl.queue.entries);
        sl.queue.entries = nullptr;
    }
    if (arena_ != nullptr) linearFree(arena_);
    if (top_ != nullptr) C3D_RenderTargetDelete(top_);
    if (dvlb_ != nullptr) {
        shaderProgramFree(&program_);
        DVLB_Free(dvlb_);
    }
    probe_tex_ = {};
    fallback_ = {};
    shared_depth_ = nullptr;
    slots_[0].arena = nullptr;
    slots_[1].arena = nullptr;
    slots_[1].top = nullptr;
    arena_ = nullptr;
    top_ = nullptr;
    dvlb_ = nullptr;
    C3D_Fini();
}

void GpuRenderer::begin_frame() {
    if (in_frame_) return;
    const u64 start = svcGetSystemTick();
    if (pipe_) pipe_begin(); // waits until this slot's previous frame has been drawn
    else C3D_FrameBegin(0);  // waits until the GPU finished the previous frame
    const u64 done = svcGetSystemTick();
    gpu_stats_.wait_ticks += done - start;
    last_wait_ticks_ = done - start;
    if (end_tick_ != 0u) {
        gpu_stats_.vp_wait[submitted_clip_] += done - start;
        ++gpu_stats_.vp_frames[submitted_clip_];
        gpu_stats_.lf_wait[submitted_lf_ ? 1 : 0] += done - start;
        ++gpu_stats_.lf_frames[submitted_lf_ ? 1 : 0];
    }
    if (end_tick_ != 0u && done - start > SYSCLOCK_ARM11 / 10000u) { // waited > 0.1 ms: done is the GPU's end
        gpu_stats_.pica_ticks += done - end_tick_;
        ++gpu_stats_.pica_frames;
    }
    end_tick_ = 0;
    split_draws_ = gpu_stats_.draws;
    arena_flushed_ = 0;
    index_flushed_ = 0;
    in_frame_ = true;
    arena_used_ = 0;
    last_alloc_ = 0;
    index_used_ = 0;
    bound_ = nullptr;
    bound_screen_ = false;
    for (auto &t : deferred_free_) C3D_TexDelete(&t);
    deferred_free_.clear();
}

gxCmdQueue_s *GpuRenderer::work_queue() { return pipe_ ? &slots_[slot_].queue : c3d_queue(); }

// GSP event thread: a slot's queue ran out of entries. Its frame is finished once the
// slot is closed and every entry has completed.
void GpuRenderer::slot_finished(gxCmdQueue_s *queue) {
    auto *self = static_cast<GpuRenderer *>(queue->user);
    LightLock_Lock(&self->chain_lock_);
    if (self->gpu_busy_since_ != 0u) { // ran dry: the GPU is idle until more work arrives
        self->gpu_stats_.gpu_busy_ticks += svcGetSystemTick() - self->gpu_busy_since_;
        self->gpu_busy_since_ = 0u;
    }
    self->finish_slot_locked(queue == &self->slots_[0].queue ? 0 : 1);
    LightLock_Unlock(&self->chain_lock_);
}

void GpuRenderer::finish_slot_locked(int i) {
    Slot &s = slots_[i];
    if (!s.closed || s.done.load() || running_ != i || s.queue.lastEntry != s.queue.numEntries) return;
    if (s.swap) gfxScreenSwapBuffers(GFX_TOP, false);
    s.done.store(true);
    { // GPU time of this frame: busy time since the previous frame finished
        const u64 busy = gpu_stats_.gpu_busy_ticks + (gpu_busy_since_ != 0u ? svcGetSystemTick() - gpu_busy_since_ : 0u);
        const float ms = static_cast<float>(busy - busy_at_done_) * 1000.0f / static_cast<float>(SYSCLOCK_ARM11);
        busy_at_done_ = busy;
        ++gpu_stats_.gpu_frames_done;
        const float prev = gpu_cost_ms_.load(std::memory_order_relaxed);
        gpu_cost_ms_.store(prev == 0.0f ? ms : prev + (ms - prev) * 0.25f, std::memory_order_relaxed);
    }
    running_ = -1;
    LightEvent_Signal(&slot_event_);
    Slot &o = slots_[i ^ 1];
    if (o.begun && !o.done.load()) {
        running_ = i ^ 1;
        const std::uint16_t before = o.queue.lastEntry;
        gxCmdQueueRun(&o.queue);          // its entries so far; later ones start as they are added
        if (o.queue.numEntries > before && gpu_busy_since_ == 0u) gpu_busy_since_ = svcGetSystemTick();
        finish_slot_locked(i ^ 1);        // already closed with nothing to draw
    }
}

void GpuRenderer::gpu_work_added_locked(int slot, std::uint16_t entries_before) {
    if (running_ == slot && slots_[slot].queue.numEntries > entries_before && gpu_busy_since_ == 0u)
        gpu_busy_since_ = svcGetSystemTick();
}

void GpuRenderer::pipe_wait(int i) {
    while (!slots_[i].done.load()) LightEvent_Wait(&slot_event_);
}

// Start building the next slot once its previous frame has been drawn.
void GpuRenderer::pipe_begin() {
    slot_ ^= 1;
    Slot &s = slots_[slot_];
    pipe_wait(slot_);
    for (auto &t : s.deferred) C3D_TexDelete(&t);
    s.deferred.clear();
    LightLock_Lock(&chain_lock_);
    gxCmdQueueClear(&s.queue);
    s.closed = s.swap = false;
    s.done.store(false);
    s.begun = true;
    GX_BindQueue(&s.queue);
    if (running_ < 0) {
        running_ = slot_;
        gxCmdQueueRun(&s.queue); // current queue: entries start as they are added
    }
    LightLock_Unlock(&chain_lock_);
    GPUCMD_SetBuffer(s.cmd, kCommandBufferBytes / 8u, 0);
    arena_ = s.arena;
    attr_valid_ = false; // the vertex buffer base moved
}

// Hand the slot's last commands (and the top-screen transfer when presenting) to its queue.
void GpuRenderer::pipe_close(bool present) {
    Slot &s = slots_[slot_];
    LightLock_Lock(&chain_lock_);
    s.closed = true;
    const std::uint16_t before = s.queue.numEntries;
    C3D_FrameSplit(GX_CMDLIST_FLUSH);
    if (present) {
        GX_DisplayTransfer(static_cast<u32 *>(s.top->frameBuf.colorBuf), GX_BUFFER_DIM(240, 400), fb_[fb_next_],
                           GX_BUFFER_DIM(240, 400), kTransferFlags);
        s.swap = true;
        fb_next_ ^= 1;
    }
    gpu_work_added_locked(slot_, before);
    finish_slot_locked(slot_); // nothing left to run
    LightLock_Unlock(&chain_lock_);
}

// Switch to frame overlap between frames (in_frame_ false): citro3d stays inside one
// frame from here on, and the slots submit their own command lists.
void GpuRenderer::pipe_enter() {
    C3D_FrameBegin(0); // the last classic frame (and its top-screen swap) has completed
    const u32 *back = reinterpret_cast<u32 *>(gfxGetFramebuffer(GFX_TOP, GFX_LEFT, nullptr, nullptr));
    fb_next_ = back == fb_[0] ? 0 : 1;
    for (auto &sl : slots_) { sl.done.store(true); sl.begun = false; }
    running_ = -1;
    slot_ = 1;
    pipe_ = true;
}

void GpuRenderer::pipe_leave() {
    pipe_wait(0);
    pipe_wait(1);
    for (auto &sl : slots_) {
        for (auto &t : sl.deferred) C3D_TexDelete(&t);
        sl.deferred.clear();
        sl.begun = false;
    }
    GX_BindQueue(c3d_queue());
    top_->used = false; // no transfer of a stale picture
    GPUCMD_SetBuffer(c3d_head()->cmd_buf, c3d_head()->cmd_buf_size, 0);
    C3D_FrameEnd(GX_CMDLIST_FLUSH); // leaves citro3d's frame (nothing queued)
    arena_ = slots_[0].arena;
    attr_valid_ = false;
    pipe_ = false;
}

// C3D_FrameEnd(0) flushes the data cache over the whole 12 MiB linear heap on
// every call (3ds/citro3d/source/renderqueue.c). Textures are flushed when
// they are written (C3D_TexFlush), so only this frame's vertices need it;
// GX_CMDLIST_FLUSH makes citro3d flush just the command list.
void GpuRenderer::end_frame() {
    flush_batch();
    if (arena_used_ > arena_flushed_) GSPGPU_FlushDataCache(arena_ + arena_flushed_, arena_used_ - arena_flushed_);
    if (index_used_ > index_flushed_)
        GSPGPU_FlushDataCache(arena_ + kVertexBytes + index_flushed_, index_used_ - index_flushed_);
    gpu_stats_.arena_peak = std::max(gpu_stats_.arena_peak, arena_used_);
    gpu_stats_.index_peak = std::max(gpu_stats_.index_peak, index_used_);
    gpu_stats_.cmd_peak_words = std::max(gpu_stats_.cmd_peak_words, frame_cmd_words_ + static_cast<std::uint32_t>(gpuCmdBufOffset));
    frame_cmd_words_ = 0;
    gpu_stats_.cmd_words += gpuCmdBufOffset;
    submitted_clip_ = clip_kind_;
    submitted_lf_ = lf_on_;
    if (pipe_) {
        pipe_close(present_pending_);
        present_pending_ = false;
        in_frame_ = false;
        return;
    }
    C3D_FrameEnd(GX_CMDLIST_FLUSH);
    end_tick_ = svcGetSystemTick();
    in_frame_ = false;
}

// Hand the frame's commands so far to the GPU and keep building the frame. The
// vertices and indices they use are complete (flush_batch closes the open run)
// and are written back first; the arena is reused only after C3D_FrameBegin
// waited for the whole frame, and replaced textures are freed only then too.
void GpuRenderer::split_frame() {
    gxCmdQueue_s *queue = work_queue();
    if (!in_frame_ || queue->numEntries + kQueueSpare >= queue->maxEntries) return;
    flush_batch();
    if (arena_used_ > arena_flushed_) GSPGPU_FlushDataCache(arena_ + arena_flushed_, arena_used_ - arena_flushed_);
    if (index_used_ > index_flushed_)
        GSPGPU_FlushDataCache(arena_ + kVertexBytes + index_flushed_, index_used_ - index_flushed_);
    arena_flushed_ = std::max(arena_flushed_, arena_used_);
    index_flushed_ = std::max(index_flushed_, index_used_);
    gpu_stats_.cmd_words += gpuCmdBufOffset;
    frame_cmd_words_ += static_cast<std::uint32_t>(gpuCmdBufOffset);
    if (pipe_) { // the slot's queue runs (or waits for the other slot) on its own
        LightLock_Lock(&chain_lock_);
        const std::uint16_t before = queue->numEntries;
        C3D_FrameSplit(GX_CMDLIST_FLUSH);
        gpu_work_added_locked(slot_, before);
        LightLock_Unlock(&chain_lock_);
    } else {
        C3D_FrameSplit(GX_CMDLIST_FLUSH);
        gxCmdQueueRun(queue); // later entries of this frame start as they are added
    }
    ++gpu_stats_.splits;
    split_draws_ = gpu_stats_.draws;
}

// Capture frames: run everything queued so far on the GPU alone and charge the time
// to the previous GE draw (capture_draw_). The queue is drained and emptied after
// each draw, so its 32 entries never fill.
void GpuRenderer::capture_flush() {
    gxCmdQueue_s *queue = c3d_queue();
    flush_batch();
    if (arena_used_ > arena_flushed_) GSPGPU_FlushDataCache(arena_ + arena_flushed_, arena_used_ - arena_flushed_);
    if (index_used_ > index_flushed_)
        GSPGPU_FlushDataCache(arena_ + kVertexBytes + index_flushed_, index_used_ - index_flushed_);
    arena_flushed_ = std::max(arena_flushed_, arena_used_);
    index_flushed_ = std::max(index_flushed_, index_used_);
    const u64 t0 = svcGetSystemTick();
    C3D_FrameSplit(GX_CMDLIST_FLUSH);
    gxCmdQueueRun(queue);
    gxCmdQueueWait(queue, -1);
    const u64 t1 = svcGetSystemTick();
    gxCmdQueueStop(queue);
    gxCmdQueueClear(queue);
    if (capture_draw_[0] != '\0') {
        char line[224];
        std::snprintf(line, sizeof line, "%llu,%u,%.3f,%s\n", static_cast<unsigned long long>(frame_), capture_idx_++,
                      static_cast<double>(t1 - t0) * 1000.0 / SYSCLOCK_ARM11, capture_draw_);
        capture_text_ += line;
    }
    capture_draw_[0] = '\0';
}

void GpuRenderer::flush_frame() {
    // Submit what is queued and start over with an empty vertex buffer and
    // command list (no presentation: the top target is only drawn in present()).
    Target *keep = bound_;
    end_frame();
    ++gpu_stats_.frame_flushes;
    begin_frame();
    if (keep) bind_target(*keep);
}

// Vertices and indices of the open GPU frame, at an offset that is a multiple
// of align (a vertex stride: the draw then addresses its vertices by index
// from arena_); a full arena submits the frame first (the GPU must finish
// reading it before reuse).
void *GpuRenderer::alloc_linear(std::uint32_t bytes, std::uint32_t align) {
    close_run(); // an open run owns the end of the arena
    bytes = (bytes + 3u) & ~3u;
    if (bytes > kVertexBytes) return nullptr;
    std::uint32_t at = (arena_used_ + align - 1u) / align * align;
    if (at + bytes > kVertexBytes) {
        ++gpu_stats_.arena_flushes;
        flush_frame();
        at = 0;
    }
    last_alloc_ = at;
    arena_used_ = at + bytes;
    return arena_ + at;
}

GpuRenderer::Vertex *GpuRenderer::alloc_vertices(std::uint32_t count, std::uint32_t &first) {
    constexpr auto stride = static_cast<std::uint32_t>(sizeof(Vertex));
    auto *v = static_cast<Vertex *>(alloc_linear(count * stride, stride));
    if (v != nullptr) first = static_cast<std::uint32_t>(reinterpret_cast<std::uint8_t *>(v) - arena_) / stride;
    return v;
}

// One attribute buffer at arena_ per layout; set only when the layout changes
// (the buffer configuration is about 40 command words).
void GpuRenderer::use_buffer(Layout layout) {
    if (attr_valid_ && attr_bound_ == layout) return;
    C3D_SetAttrInfo(&attr_[static_cast<int>(layout)]);
    C3D_BufInfo buf;
    BufInfo_Init(&buf);
    if (layout == Layout::Screen) BufInfo_Add(&buf, arena_, sizeof(Vertex), 3, 0x210);
    else if (layout == Layout::Model) BufInfo_Add(&buf, arena_, offsetof(ShaderVertex, w), 4, 0x3210);
    else BufInfo_Add(&buf, arena_, sizeof(ShaderVertex), 6, 0x543210);
    C3D_SetBufInfo(&buf);
    attr_bound_ = layout;
    attr_valid_ = true;
}

void GpuRenderer::set_uniform(int loc, float x, float y, float z, float w) {
    if (loc < 0 || loc >= 96) return;
    float *c = uniform_cache_[loc];
    if (uniform_known_[loc] && c[0] == x && c[1] == y && c[2] == z && c[3] == w) return;
    c[0] = x; c[1] = y; c[2] = z; c[3] = w;
    uniform_known_[loc] = true;
    ++gpu_stats_.uniform_sets;
    C3D_FVUnifSet(GPU_VERTEX_SHADER, loc, x, y, z, w);
}

// Clip space for the full 512x512 target -> clip space for the clipped viewport: the
// same NDC point lands on the same pixel (x' = x*kx + w*bx, likewise y).
C3D_Mtx GpuRenderer::vp_adjust(const C3D_Mtx &m) const {
    C3D_Mtx out = m;
    out.r[0].x = m.r[0].x * vp_kx_ + m.r[3].x * vp_bx_; out.r[0].y = m.r[0].y * vp_kx_ + m.r[3].y * vp_bx_;
    out.r[0].z = m.r[0].z * vp_kx_ + m.r[3].z * vp_bx_; out.r[0].w = m.r[0].w * vp_kx_ + m.r[3].w * vp_bx_;
    out.r[1].x = m.r[1].x * vp_ky_ + m.r[3].x * vp_by_; out.r[1].y = m.r[1].y * vp_ky_ + m.r[3].y * vp_by_;
    out.r[1].z = m.r[1].z * vp_ky_ + m.r[3].z * vp_by_; out.r[1].w = m.r[1].w * vp_ky_ + m.r[3].w * vp_by_;
    return out;
}

void GpuRenderer::set_matrix(int loc, const C3D_Mtx &m) {
    for (int i = 0; i < 4; ++i) set_uniform(loc + i, m.r[i].x, m.r[i].y, m.r[i].z, m.r[i].w);
}

void GpuRenderer::set_bool(int loc, bool value) {
    const int id = loc - 0x68;
    if (loc < 0 || id < 0 || id >= 16) return;
    if (bool_cache_[id] == static_cast<int>(value)) return;
    bool_cache_[id] = value ? 1 : 0;
    C3D_BoolUnifSet(GPU_VERTEX_SHADER, loc, value);
}

// Screen vertices: identity world, no skinning or lighting; UVs in texels.
void GpuRenderer::use_screen_vertices(float scale_u, float scale_v) {
    set_uniform(u_.world + 0, 1.0f, 0.0f, 0.0f, 0.0f);
    set_uniform(u_.world + 1, 0.0f, 1.0f, 0.0f, 0.0f);
    set_uniform(u_.world + 2, 0.0f, 0.0f, 1.0f, 0.0f);
    set_uniform(u_.uvxf, scale_u, scale_v, 0.0f, 0.0f);
    set_bool(u_.skin, false);
    set_bool(u_.light, false);
}

GpuRenderer::Target *GpuRenderer::target_for(std::uint32_t address, std::uint32_t format, bool create) {
    for (auto &t : targets_)
        if (t.address == address) { t.format = format; return &t; }
    if (!create || targets_.size() >= kMaxTargets) return nullptr;
    Target t;
    t.address = address;
    t.format = format;
    if (!C3D_TexInitVRAM(&t.tex, kTargetSize, kTargetSize, GPU_RGBA8)) return nullptr;
    t.rt = C3D_RenderTargetCreateFromTex(&t.tex, GPU_TEXFACE_2D, 0, -1);
    if (t.rt == nullptr) { C3D_TexDelete(&t.tex); return nullptr; }
    C3D_FrameBufDepth(&t.rt->frameBuf, shared_depth_, GPU_RB_DEPTH24_STENCIL8);
    // VRAM keeps whatever the previous application left there (on hardware:
    // pictures of the Homebrew Launcher, issue #3). Black until drawn; the
    // fill is queued before this frame's draws.
    C3D_FrameBufClear(&t.rt->frameBuf, C3D_CLEAR_COLOR, 0x000000FFu, 0);
    t.cpu_seq = ++seq_; // guest EDRAM holds the current contents until the GE draws
    targets_.push_back(t);
    gpu_stats_.targets = static_cast<std::uint32_t>(targets_.size());
    return &targets_.back();
}

GpuRenderer::Target *GpuRenderer::target_containing(std::uint32_t address) {
    for (auto &t : targets_) {
        const std::uint32_t bytes = kTargetSize * 272u * (t.format == 3 ? 4u : 2u);
        if (address >= t.address && address < t.address + bytes) return &t;
    }
    return nullptr;
}

void GpuRenderer::note_cpu_write(std::uint32_t address, std::size_t) {
    if (Target *t = target_containing(psprecomp::GuestMemory::canonical(address))) t->cpu_seq = ++seq_;
}

void GpuRenderer::bind_target(Target &t) {
    C3D_FrameDrawOn(t.rt); // resets the viewport to the whole target
    vp_[2] = 0u;
    fb_short_bound_ = false;
    state_valid_ = false;  // set_scissor emits the viewport again
    ++gpu_stats_.rt_binds;
    bound_ = &t;
    bound_screen_ = false;
}

void GpuRenderer::upload_guest_framebuffer(psprecomp::GuestMemory &memory, std::uint32_t address, std::uint32_t stride,
                                           std::uint32_t format) {
    // The GPU reads fallback_ only when the frame is submitted: a second upload
    // in the same frame must submit the first use before overwriting it.
    if (in_frame_ && fallback_frame_ == frame_) flush_frame();
    if (pipe_ && fallback_frame_ + 1u == frame_) pipe_wait(slot_ ^ 1); // the frame the GPU may still be drawing
    fallback_frame_ = frame_;
    const std::uint32_t bpp = format == 3 ? 4u : 2u;
    auto *dst = static_cast<std::uint32_t *>(fallback_.data);
    const std::uint8_t *src = memory.raw_pointer(address, stride * 272u * bpp);
    for (std::uint32_t y = 0; y < 272u; ++y)
        for (std::uint32_t x = 0; x < 480u; ++x) {
            std::uint32_t rgba = 0xFF000000u;
            if (src != nullptr) {
                const std::uint8_t *p = src + (y * stride + x) * bpp;
                if (bpp == 4u) rgba = p[0] | (p[1] << 8) | (p[2] << 16) | 0xFF000000u;
                else {
                    const auto c = ge::unpack16(p[0] | (p[1] << 8), format);
                    rgba = c[0] | (c[1] << 8) | (c[2] << 16) | 0xFF000000u;
                }
            }
            dst[tiled_index(x, tiled_row(y, kTargetSize), kTargetSize)] = to_rgba8(rgba);
        }
    C3D_TexFlush(&fallback_);
}

void GpuRenderer::blit(C3D_Tex &source, float src_w, float src_h, bool to_screen) {
    std::uint32_t first = 0;
    Vertex *v = alloc_vertices(6, first);
    if (v == nullptr) return;
    flush_batch();
    state_valid_ = false; // the state below is not the GE's
    if (!to_screen) { // the whole target, as C3D_FrameDrawOn set it
        C3D_SetViewport(0, 0, kTargetSize, kTargetSize);
        vp_[2] = 0u;
    }
    set_matrix(u_.screen, to_screen ? screen_projection() : target_projection(sx_, sy_));
    use_screen_vertices(1.0f / kTargetSize, 1.0f / kTargetSize);
    const float w = to_screen ? 400.0f : src_w, h = to_screen ? 240.0f : src_h;
    const float z = to_screen ? 0.5f : 0.0f;
    const Vertex q[4] = {{0, 0, z, 1, 0, 0, 255, 255, 255, 255}, {w, 0, z, 1, src_w, 0, 255, 255, 255, 255},
                         {0, h, z, 1, 0, src_h, 255, 255, 255, 255}, {w, h, z, 1, src_w, src_h, 255, 255, 255, 255}};
    v[0] = q[0]; v[1] = q[1]; v[2] = q[2]; v[3] = q[2]; v[4] = q[1]; v[5] = q[3];
    C3D_TexEnv *env = C3D_GetTexEnv(0);
    C3D_TexEnvInit(env);
    C3D_TexEnvSrc(env, C3D_Both, GPU_TEXTURE0);
    C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);
    C3D_AlphaTest(false, GPU_ALWAYS, 0);
    C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
    C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
    C3D_CullFace(GPU_CULL_NONE);
    C3D_SetScissor(GPU_SCISSOR_DISABLE, 0, 0, 0, 0);
    C3D_TexSetFilter(&source, to_screen ? GPU_LINEAR : GPU_NEAREST, to_screen ? GPU_LINEAR : GPU_NEAREST);
    C3D_TexSetWrap(&source, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
    C3D_TexBind(0, &source);
    // The next textured GE draw must bind its texture again even when it is the
    // one bound before this blit: untextured draws in between (clears) make the
    // state valid again without binding. Without this the ATLUS and CRIWARE
    // logos sampled the black render target and were invisible.
    bound_tex_ = nullptr;
    use_buffer(Layout::Screen);
    C3D_DrawArrays(GPU_TRIANGLES, static_cast<int>(first), 6);
    gpu_stats_.pica_vertices += 6u;
}

void GpuRenderer::evict_textures(std::uint32_t needed) {
    while (texture_bytes_ + needed > kTextureBudget) {
        auto oldest = textures_.end();
        for (auto it = textures_.begin(); it != textures_.end(); ++it)
            // Not used by this frame, nor (frame overlap) by the one the GPU may still be drawing.
            if (it->second.last_frame + (pipe_ ? 1u : 0u) < frame_ &&
                (oldest == textures_.end() || it->second.last_frame < oldest->second.last_frame))
                oldest = it;
        if (oldest == textures_.end()) return; // everything is in use by this frame
        texture_bytes_ -= oldest->second.bytes;
        ++gpu_stats_.evicted_textures;
        if (&oldest->second == last_tex_entry_) {
            last_tex_valid_ = false;
            last_tex_entry_ = nullptr;
        }
        C3D_TexDelete(&oldest->second.tex);
        textures_.erase(oldest);
    }
}

const C3D_Tex *GpuRenderer::bind_texture(psprecomp::GuestMemory &memory, const ge::GeRegisters &regs, float &scale_u, float &scale_v,
                                         bool through, std::uint16_t max_v) {
    const auto info = ge::texture_info(regs);
    // Render-to-texture: a texture that starts at a GPU-drawn framebuffer.
    const std::uint32_t canonical = psprecomp::GuestMemory::canonical(info.address);
    if ((canonical & 0x0F000000u) == 0x04000000u) {
        for (auto &t : targets_)
            if (t.address == canonical && t.gpu_seq > t.cpu_seq) {
                scale_u = sx_ / kTargetSize; // drawn at the current scale (set_native)
                scale_v = sy_ / kTargetSize;
                ++gpu_stats_.target_textures;
                return &t.tex;
            }
    }

    // Cache key: texture parameters plus, for CLUT formats, the palette.
    std::uint64_t key = (static_cast<std::uint64_t>(info.address) << 32) ^
                        (static_cast<std::uint64_t>(info.format) << 4 | info.clut_format | (info.swizzled ? 0x100u : 0u)) ^
                        (static_cast<std::uint64_t>(info.width) << 12) ^ (static_cast<std::uint64_t>(info.height) << 20) ^
                        (static_cast<std::uint64_t>(info.stride) << 40);
    if (info.format >= 4) {
        key ^= static_cast<std::uint64_t>(r24(regs, 0xC5)) * 0x9E3779B97F4A7C15ull;
        key = (key ^ regs.clut_hash) * 0x100000001B3ull; // palette hash computed at LOADCLUT
    }
    if (last_tex_valid_ && last_tex_key_ == key && last_tex_entry_->checked_frame == frame_) {
        ++gpu_stats_.texture_hits;
        last_tex_entry_->last_frame = frame_;
        gpu_stats_.textures = static_cast<std::uint32_t>(textures_.size());
        scale_u = 1.0f / static_cast<float>(last_tex_entry_->width);
        scale_v = 1.0f / static_cast<float>(last_tex_entry_->height);
        return &last_tex_entry_->tex;
    }
    auto it = textures_.find(key);
    if (it != textures_.end() && it->second.checked_frame == frame_) {
        ++gpu_stats_.texture_hits;
    } else {
        const u64 hash_start = svcGetSystemTick();
        const std::uint64_t hash = ge::texture_hash(memory, regs, info);
        const u64 hash_ticks = svcGetSystemTick() - hash_start;
        gpu_stats_.hash_ticks += hash_ticks;
        if (it != textures_.end() && it->second.hash == hash) {
            it->second.checked_frame = frame_;
            ++gpu_stats_.texture_hits;
        } else {
            const bool changed = it != textures_.end();
            if (trace_ && !trace_texels_ && info.width >= 128u && info.height >= 128u && trace_dumps_ < 24u) {
                // Light trace: decoded copy of a large texture at each (re)upload, for offline viewing.
                std::vector<std::uint32_t> texels;
                ge::decode_texture(memory, regs, info, texels);
                char name[80];
                std::snprintf(name, sizeof name, "sdmc:/p3p3ds/tex_%04u_%08lX_%ux%u.rgba", trace_dumps_++,
                              static_cast<unsigned long>(info.address), static_cast<unsigned>(info.width), static_cast<unsigned>(info.height));
                if (std::FILE *out = std::fopen(name, "wb")) {
                    std::fwrite(texels.data(), sizeof(std::uint32_t), texels.size(), out);
                    std::fclose(out);
                }
                std::fprintf(trace_, "U %llu %s changed=%d\n", static_cast<unsigned long long>(frame_), name, changed ? 1 : 0);
            }
            if (it != textures_.end()) { // contents changed: never rewrite a texture the GPU may still read
                texture_bytes_ -= it->second.bytes;
                if (&it->second == last_tex_entry_) {
                    last_tex_valid_ = false;
                    last_tex_entry_ = nullptr;
                }
                if (pipe_ && it->second.last_frame + 1u >= frame_) slots_[slot_].deferred.push_back(it->second.tex);
                else if (it->second.last_frame == frame_) deferred_free_.push_back(it->second.tex);
                else C3D_TexDelete(&it->second.tex);
                textures_.erase(it);
            }
            const std::uint32_t tw = std::max<std::uint32_t>(info.width, 8u), th = std::max<std::uint32_t>(info.height, 8u);
            CachedTexture entry;
            std::uint32_t bytes = 0;
            // Texture pack (#23): a replacement covers the whole PSP texture and is
            // sampled with the same normalised coordinates (scale from tw/th below).
            // Textures narrower than 8 texels are repeated to 8 here, so they keep the original.
            if (replacer_ && info.width >= 8u && info.height >= 8u) {
                const u64 start = svcGetSystemTick();
                if (const ge::PackEntry *rep = replacer_->find(memory, regs, through, max_v)) {
                    evict_textures(rep->size);
                    const auto rfmt = static_cast<GPU_TEXCOLOR>(rep->format);
                    bool ok = C3D_TexInit(&entry.tex, rep->width, rep->height, rfmt);
                    if (!ok) {
                        evict_textures(kTextureBudget);
                        ok = C3D_TexInit(&entry.tex, rep->width, rep->height, rfmt);
                    }
                    if (ok && replacer_->pack().read_into(*rep, entry.tex.data)) {
                        C3D_TexFlush(&entry.tex);
                        bytes = rep->size;
                        ++gpu_stats_.replaced_uploads;
                        gpu_stats_.replaced_bytes += bytes;
                    } else if (ok) {
                        C3D_TexDelete(&entry.tex);
                    }
                }
                gpu_stats_.replace_ticks += svcGetSystemTick() - start;
            }
            if (bytes == 0) {
                const auto fmt = pica_format(info);
                bytes = tw * th * (fmt == GPU_RGBA8 ? 4u : 2u);
                evict_textures(bytes);
                if (!C3D_TexInit(&entry.tex, static_cast<u16>(tw), static_cast<u16>(th), fmt)) {
                    evict_textures(kTextureBudget); // free everything not used by this frame and retry
                    if (!C3D_TexInit(&entry.tex, static_cast<u16>(tw), static_cast<u16>(th), fmt)) return nullptr;
                }
                const u64 upload_start = svcGetSystemTick();
                const bool same_size = (tw == info.width && th == info.height);
                const bool pow2 = (info.width & (info.width - 1u)) == 0u && (info.height & (info.height - 1u)) == 0u;
                // CLUT4/CLUT8 at full size: palette converted once, texels written
                // straight into the tiles (same bytes as the two passes below).
                // 2D draw at 400x240 in which alpha-0 texels are invisible (alpha0_hidden):
                // they take their neighbours' colour (bleed_transparent[_tiled]).
                // Textures under 64x64 (glyphs, icons; uploaded in bursts) are left as they are.
                const bool bleed = through && sx_ != 1.0f && fmt != GPU_RGB565 && info.width >= 64u && info.height >= 64u && alpha0_hidden(regs);
                const bool direct = same_size && ge::convert_clut_to_pica(memory, regs, info, pica_texel(fmt), entry.tex.data);
                if (!direct) ge::decode_texture(memory, regs, info, rgba_);
                if (bleed && !direct) bleed_transparent(rgba_, info.width, info.height, bleed_tmp_);
                else if (bleed && fmt == GPU_RGBA8) bleed_transparent_tiled(static_cast<std::uint32_t *>(entry.tex.data), tw, th, bleed_masks_, bleed_tmp_);
                const u64 decode_end = svcGetSystemTick();
                if (direct) {
                } else if (same_size) {
                    if (fmt == GPU_RGBA8) {
                        auto *dst = static_cast<std::uint32_t *>(entry.tex.data);
                        for (std::uint32_t y = 0; y < th; ++y) {
                            const std::uint32_t *row_ptr = rgba_.data() + static_cast<std::size_t>(y) * tw;
                            const std::uint32_t trow = tiled_row(y, th);
                            for (std::uint32_t x = 0; x < tw; ++x)
                                dst[tiled_index(x, trow, tw)] = to_rgba8(row_ptr[x]);
                        }
                    } else {
                        auto *dst = static_cast<std::uint16_t *>(entry.tex.data);
                        for (std::uint32_t y = 0; y < th; ++y) {
                            const std::uint32_t *row_ptr = rgba_.data() + static_cast<std::size_t>(y) * tw;
                            const std::uint32_t trow = tiled_row(y, th);
                            for (std::uint32_t x = 0; x < tw; ++x)
                                dst[tiled_index(x, trow, tw)] = to_16(row_ptr[x], fmt);
                        }
                    }
                } else if (pow2) {
                    const std::uint32_t wmask = info.width - 1u;
                    const std::uint32_t hmask = info.height - 1u;
                    if (fmt == GPU_RGBA8) {
                        auto *dst = static_cast<std::uint32_t *>(entry.tex.data);
                        for (std::uint32_t y = 0; y < th; ++y) {
                            const std::uint32_t *row_ptr = rgba_.data() + static_cast<std::size_t>(y & hmask) * info.width;
                            const std::uint32_t trow = tiled_row(y, th);
                            for (std::uint32_t x = 0; x < tw; ++x)
                                dst[tiled_index(x, trow, tw)] = to_rgba8(row_ptr[x & wmask]);
                        }
                    } else {
                        auto *dst = static_cast<std::uint16_t *>(entry.tex.data);
                        for (std::uint32_t y = 0; y < th; ++y) {
                            const std::uint32_t *row_ptr = rgba_.data() + static_cast<std::size_t>(y & hmask) * info.width;
                            const std::uint32_t trow = tiled_row(y, th);
                            for (std::uint32_t x = 0; x < tw; ++x)
                                dst[tiled_index(x, trow, tw)] = to_16(row_ptr[x & wmask], fmt);
                        }
                    }
                } else {
                    for (std::uint32_t y = 0; y < th; ++y)
                        for (std::uint32_t x = 0; x < tw; ++x) {
                            const std::uint32_t c = rgba_[static_cast<std::size_t>(y % info.height) * info.width + (x % info.width)];
                            const std::uint32_t at = tiled_index(x, tiled_row(y, th), tw);
                            if (fmt == GPU_RGBA8) static_cast<std::uint32_t *>(entry.tex.data)[at] = to_rgba8(c);
                            else static_cast<std::uint16_t *>(entry.tex.data)[at] = to_16(c, fmt);
                        }
                }
                C3D_TexFlush(&entry.tex);
                const u64 upload_end = svcGetSystemTick();
                gpu_stats_.upload_ticks += upload_end - upload_start;
                if (log_uploads_) {
                    UploadRecord r;
                    r.frame = frame_;
                    r.hash = hash;
                    r.address = info.address;
                    r.width = info.width;
                    r.height = info.height;
                    r.format = info.format;
                    r.clut_format = info.clut_format;
                    r.bytes = bytes;
                    r.hash_ticks = static_cast<std::uint32_t>(hash_ticks);
                    r.decode_ticks = static_cast<std::uint32_t>(decode_end - upload_start);
                    r.tile_ticks = static_cast<std::uint32_t>(upload_end - decode_end);
                    r.cached_textures = static_cast<std::uint32_t>(textures_.size());
                    r.cached_bytes = texture_bytes_;
                    r.swizzled = info.swizzled ? 1u : 0u;
                    r.path = direct ? 3u : same_size ? 0u : pow2 ? 1u : 2u;
                    r.changed = changed ? 1u : 0u;
                    upload_log_.push_back(r);
                }
            }
            entry.hash = hash;
            entry.width = tw;
            entry.height = th;
            entry.bytes = bytes;
            entry.checked_frame = frame_;
            texture_bytes_ += bytes;
            ++gpu_stats_.texture_uploads;
            gpu_stats_.texture_bytes += bytes;
            it = textures_.emplace(key, entry).first;
        }
    }
    it->second.last_frame = frame_;
    last_tex_key_ = key;
    last_tex_entry_ = &it->second;
    last_tex_valid_ = true;
    gpu_stats_.textures = static_cast<std::uint32_t>(textures_.size());
    scale_u = 1.0f / static_cast<float>(it->second.width);
    scale_v = 1.0f / static_cast<float>(it->second.height);
    return &it->second.tex;
}

void GpuRenderer::apply_fragment_state(const ge::GeRegisters &regs, bool textured, bool clear_mode, bool no_cull) {
    C3D_TexEnv *env = C3D_GetTexEnv(0);
    C3D_TexEnvInit(env);
    if (clear_mode) {
        // Clear mode: vertex colour/depth, masks from CLEARMODE bits (0x100
        // colour, 0x200 alpha/stencil, 0x400 depth); no tests or blending.
        const auto clear = r24(regs, 0xD3);
        C3D_TexEnvSrc(env, C3D_Both, GPU_PRIMARY_COLOR);
        C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);
        int mask = 0;
        if (clear & 0x100u) mask |= GPU_WRITE_RED | GPU_WRITE_GREEN | GPU_WRITE_BLUE;
        if (clear & 0x200u) mask |= GPU_WRITE_ALPHA;
        if (clear & 0x400u) mask |= GPU_WRITE_DEPTH;
        C3D_AlphaTest(false, GPU_ALWAYS, 0);
        C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
        C3D_DepthTest(true, GPU_ALWAYS, static_cast<GPU_WRITEMASK>(mask));
        C3D_CullFace(GPU_CULL_NONE);
        return;
    }

    if (!textured) {
        C3D_TexEnvSrc(env, C3D_Both, GPU_PRIMARY_COLOR);
        C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);
    } else {
        // Texture function (TFUNC 0xC9): modulate, decal, blend, replace, add;
        // bit 8 = use texture alpha, bit 16 = colour doubling.
        const auto func = r24(regs, 0xC9);
        const bool use_alpha = (func & 0x100u) != 0u;
        switch (func & 7u) {
        case 0:
            C3D_TexEnvSrc(env, C3D_RGB, GPU_TEXTURE0, GPU_PRIMARY_COLOR);
            C3D_TexEnvFunc(env, C3D_RGB, GPU_MODULATE);
            break;
        case 1:
            C3D_TexEnvSrc(env, C3D_RGB, GPU_TEXTURE0, GPU_PRIMARY_COLOR, GPU_TEXTURE0);
            C3D_TexEnvOpRgb(env, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_SRC_ALPHA);
            C3D_TexEnvFunc(env, C3D_RGB, GPU_INTERPOLATE);
            break;
        case 2:
            C3D_TexEnvSrc(env, C3D_RGB, GPU_CONSTANT, GPU_PRIMARY_COLOR, GPU_TEXTURE0);
            C3D_TexEnvFunc(env, C3D_RGB, GPU_INTERPOLATE);
            C3D_TexEnvColor(env, r24(regs, 0xCA) | 0xFF000000u);
            break;
        case 3:
            C3D_TexEnvSrc(env, C3D_RGB, GPU_TEXTURE0);
            C3D_TexEnvFunc(env, C3D_RGB, GPU_REPLACE);
            break;
        default:
            C3D_TexEnvSrc(env, C3D_RGB, GPU_TEXTURE0, GPU_PRIMARY_COLOR);
            C3D_TexEnvFunc(env, C3D_RGB, GPU_ADD);
            break;
        }
        if ((func & 7u) == 1u || !use_alpha) {
            C3D_TexEnvSrc(env, C3D_Alpha, GPU_PRIMARY_COLOR);
            C3D_TexEnvFunc(env, C3D_Alpha, GPU_REPLACE);
        } else if ((func & 7u) == 3u) {
            C3D_TexEnvSrc(env, C3D_Alpha, GPU_TEXTURE0);
            C3D_TexEnvFunc(env, C3D_Alpha, GPU_REPLACE);
        } else {
            C3D_TexEnvSrc(env, C3D_Alpha, GPU_TEXTURE0, GPU_PRIMARY_COLOR);
            C3D_TexEnvFunc(env, C3D_Alpha, GPU_MODULATE);
        }
        if (func & 0x10000u) C3D_TexEnvScale(env, C3D_RGB, GPU_TEVSCALE_2);
    }

    if (on(regs, 0x22)) {
        const auto at = r24(regs, 0xDB); // func, reference; the mask (bits 16-23) is not modelled
        C3D_AlphaTest(true, static_cast<GPU_TESTFUNC>(at & 7u), static_cast<int>((at >> 8) & 0xFFu));
    } else {
        C3D_AlphaTest(false, GPU_ALWAYS, 0);
    }

    if (on(regs, 0x21)) {
        const auto mode = r24(regs, 0xDF);
        bool constant = false;
        const auto fix_a = r24(regs, 0xE0), fix_b = r24(regs, 0xE1);
        const auto src = blend_factor(mode & 0xFu, true, fix_a, constant);
        bool constant_b = false;
        const auto dst = blend_factor((mode >> 4) & 0xFu, false, fix_b, constant_b);
        // One PICA blend constant: when both sides need one, side A wins ([INFERRED] approximation).
        if (constant) C3D_BlendingColor(fix_a | 0xFF000000u);
        else if (constant_b) C3D_BlendingColor(fix_b | 0xFF000000u);
        GPU_BLENDEQUATION eq;
        switch ((mode >> 8) & 0xFu) {
        case 1: eq = GPU_BLEND_SUBTRACT; break;
        case 2: eq = GPU_BLEND_REVERSE_SUBTRACT; break;
        case 3: eq = GPU_BLEND_MIN; break;
        case 4: eq = GPU_BLEND_MAX; break;
        default: eq = GPU_BLEND_ADD; break; // 5 (absolute difference) approximated
        }
        C3D_AlphaBlend(eq, eq, src, dst, src, dst);
    } else {
        C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
    }

    // Colour mask (0xE8: set bits keep the old value): per channel only. The
    // alpha channel holds stencil on the PSP and is left unchanged, as in the
    // software renderer.
    const auto keep = r24(regs, 0xE8);
    int mask = 0;
    if ((keep & 0xFFu) != 0xFFu) mask |= GPU_WRITE_RED;
    if (((keep >> 8) & 0xFFu) != 0xFFu) mask |= GPU_WRITE_GREEN;
    if (((keep >> 16) & 0xFFu) != 0xFFu) mask |= GPU_WRITE_BLUE;
    const bool depth_test = on(regs, 0x23);
    if (depth_test && (r24(regs, 0xE7) & 1u) == 0u) mask |= GPU_WRITE_DEPTH;
    C3D_DepthTest(depth_test, depth_test ? static_cast<GPU_TESTFUNC>(r24(regs, 0xDE) & 7u) : GPU_ALWAYS,
                  static_cast<GPU_WRITEMASK>(mask));
    if (probe_applied_ == 3) C3D_DepthTest(false, GPU_ALWAYS, static_cast<GPU_WRITEMASK>(mask & GPU_WRITE_COLOR));
    if (probe_applied_ == 4) C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);

    // Culling (0x1D): one rule for through and transform mode, as in the
    // software renderer (CULL = 1 keeps triangles with area > 0 in PSP screen
    // space) [VERIFIED, pspautotests gpu/commands/cull.expected]. Both modes
    // reach PICA with the same y orientation (kTargetYSign); this mapping is
    // [VERIFIED] on hardware in transform mode (first battle, 2026-10).
    if (on(regs, 0x1D) && !no_cull) C3D_CullFace((r24(regs, 0x9B) & 1u) != 0u ? GPU_CULL_BACK_CCW : GPU_CULL_FRONT_CCW);
    else C3D_CullFace(GPU_CULL_NONE); // sprites are never culled
}

void GpuRenderer::set_scissor(const ge::GeRegisters &regs) {
    const std::uint32_t a = r24(regs, 0xD4), b = r24(regs, 0xD5);
    if (state_valid_ && scissor_key_[0] == a && scissor_key_[1] == b) return;
    scissor_key_[0] = a;
    scissor_key_[1] = b;
    if (probe_applied_ == 1) { C3D_SetScissor(GPU_SCISSOR_NORMAL, 0, 0, 16, 16); return; }
    // PSP pixels [x1, x2] x [y1, y2] -> target pixels [l, r) x [t, bt) at the current scale.
    const auto x1 = a & 0x3FFu, y1 = (a >> 10) & 0x3FFu, x2 = b & 0x3FFu, y2 = (b >> 10) & 0x3FFu;
    const auto lo = [](std::uint32_t v, float k) { return static_cast<std::uint32_t>(static_cast<float>(v) * k); };
    const auto hi = [](std::uint32_t v, float k) { return std::min(kTargetSize, static_cast<std::uint32_t>(std::ceil(static_cast<float>(v) * k))); };
    const std::uint32_t l = lo(x1, sx_), r = hi(x2 + 1u, sx_), t = lo(y1, sy_), bt = hi(y2 + 1u, sy_);
    if (kTargetYSign > 0.0f) C3D_SetScissor(GPU_SCISSOR_NORMAL, l, t, r, bt);
    else C3D_SetScissor(GPU_SCISSOR_NORMAL, l, kTargetSize - bt, r, kTargetSize - t);
    // Short framebuffer (clip kind 2): rows 0..255 of the target, at the same memory rows
    // (the framebuffer runs top-down: row y is at memory row height - 1 - y), so a
    // 256-row buffer starts 256 rows into the 512-row one. Only while every pixel the
    // scissor lets through lies in those rows.
    if (const bool want = fb_short_ && bound_ != nullptr && !bound_screen_ && bt <= 256u && kTargetYSign > 0.0f;
        want != fb_short_bound_) {
        C3D_FrameBuf fb = bound_->rt->frameBuf;
        if (want) {
            constexpr std::size_t kHalf = static_cast<std::size_t>(kTargetSize) * 256u * 4u; // RGBA8 and D24S8
            fb.colorBuf = static_cast<std::uint8_t *>(fb.colorBuf) + kHalf;
            fb.depthBuf = static_cast<std::uint8_t *>(fb.depthBuf) + kHalf;
            fb.height = 256;
        }
        C3D_SetFrameBuf(&fb);
        fb_short_bound_ = want;
    }
    // Viewport: the scissor rectangle when clipping (set_viewport_clip), else the whole target.
    std::uint32_t v[4] = {0u, 0u, kTargetSize, kTargetSize};
    if (vp_on_ && r > l && bt > t) {
        v[0] = l; v[1] = kTargetYSign > 0.0f ? t : kTargetSize - bt; v[2] = r - l; v[3] = bt - t;
    }
    if (v[0] != vp_[0] || v[1] != vp_[1] || v[2] != vp_[2] || v[3] != vp_[3]) {
        std::memcpy(vp_, v, sizeof vp_);
        C3D_SetViewport(v[0], v[1], v[2], v[3]);
        const float k = static_cast<float>(kTargetSize);
        vp_kx_ = k / static_cast<float>(v[2]); vp_bx_ = (k - 2.0f * static_cast<float>(v[0])) / static_cast<float>(v[2]) - 1.0f;
        vp_ky_ = k / static_cast<float>(v[3]); vp_by_ = (k - 2.0f * static_cast<float>(v[1])) / static_cast<float>(v[3]) - 1.0f;
    }
}

// Submit the pending batch of model draws (one triangle list).
void GpuRenderer::flush_batch() {
    close_run(); // the batch's indices may point into the open run's block
    if (!batch_active_) return;
    batch_active_ = false;
    const auto count = batch_index_count_;
    if (count == 0u) return;
    auto *indices = reinterpret_cast<std::uint16_t *>(arena_ + kVertexBytes + index_used_);
    index_used_ += (count * 2u + 3u) & ~3u;
    batch_index_count_ = 0;
    use_buffer(batch_layout_);
    C3D_DrawElements(GPU_TRIANGLES, static_cast<int>(count), C3D_UNSIGNED_SHORT, indices);
    gpu_stats_.pica_vertices += count;
    ++gpu_stats_.draws;
    ++gpu_stats_.model_batches;
}

void GpuRenderer::draw(psprecomp::GuestMemory &memory, const ge::GeRegisters &regs, ge::Prim prim, std::uint32_t count,
                       std::uint32_t vertex_address, std::uint32_t index_address) {
    ++draw_stats_.prims;
    draw_stats_.vertices += count;
    if (prim == ge::Prim::Points || prim == ge::Prim::Lines || prim == ge::Prim::LineStrip) { ++gpu_stats_.skipped_prims; return; }
    const std::uint32_t color_address = 0x04000000u | (r24(regs, 0x9C) & 0x1FFFF0u);
    const std::uint32_t stride = r24(regs, 0x9D) & 0x7FCu;
    if (stride == 0u) return;
    if (skip_frame_) { // not drawn this frame (set_frame_skip)
        ++gpu_stats_.skipped_draws;
        return;
    }
    if (capturing_) {
        if (in_frame_) capture_flush(); // times the previous draw
        const auto ti = ge::texture_info(regs);
        const std::uint32_t vt = r24(regs, 0x12);
        std::snprintf(capture_draw_, sizeof capture_draw_, "%u,%lu,%lu,%lu,%d,%lu,%lu,%lu,%d,%d,%d,%d,%08lX", static_cast<unsigned>(prim),
                      static_cast<unsigned long>(count), static_cast<unsigned long>((vt >> 23) & 1u),
                      static_cast<unsigned long>((vt >> 14) & 7u), on(regs, 0x1E) ? 1 : 0, static_cast<unsigned long>(ti.width),
                      static_cast<unsigned long>(ti.height), static_cast<unsigned long>(ti.format), on(regs, 0x21) ? 1 : 0,
                      on(regs, 0x23) ? 1 : 0, (r24(regs, 0xE7) & 1u) == 0u ? 1 : 0, on(regs, 0x17) ? 1 : 0,
                      static_cast<unsigned long>(color_address));
    }
    timed_ = time_draws_ && (++timed_seq_ & 15u) == 0u;
    auto tick = [this] { return timed_ ? svcGetSystemTick() : 0u; };
    auto add = [this](std::uint64_t &acc, u64 from, u64 to) { if (timed_ && to - from > tick_cost_) acc += (to - from - tick_cost_) * 16u; };
    // Fast path: no state-changing GE command since the previous model draw
    // (state_version), same GPU frame and target: the draw joins the pending
    // batch without looking up its texture or building its signature.
    const bool triangles = prim == ge::Prim::Triangles || prim == ge::Prim::TriangleStrip || prim == ge::Prim::TriangleFan;
    if (triangles && batch_active_ && fast_valid_ && regs.state_version == fast_version_ && frame_ == fast_frame_ && in_frame_ &&
        bound_ == fast_target_ && !bound_screen_ && fast_target_->cpu_seq <= fast_target_->gpu_seq &&
        index_used_ + batch_index_count_ * 2u + (count * 3u + 1u) * 2u <= kIndexBytes) {
        fast_target_->gpu_seq = ++seq_;
        ++gpu_stats_.fast_draws;
        draw_model(memory, regs, fast_layout_, prim, count, vertex_address, index_address, false, fast_textured_, fast_su_, fast_sv_);
        return;
    }
    const u64 prep_start = tick();
    begin_frame();
    if (command_buffer_fill() > kCmdBufFlushUsage) {
        ++gpu_stats_.command_flushes;
        flush_frame();
    }
    if (gpu_stats_.draws - split_draws_ >= kSplitDraws && !capturing_ && split_.load(std::memory_order_relaxed)) split_frame();
    if (const int probe = probe_.load(std::memory_order_relaxed); probe != probe_applied_) {
        flush_batch();
        probe_applied_ = probe;
        state_valid_ = false; // every state below is emitted again under the new probe
        fast_valid_ = false;
    }
    Target *target = target_for(color_address, r24(regs, 0xD2) & 3u, true);
    ++gpu_stats_.prep_draws;
    if ((r24(regs, 0xD2) & 3u) != 3u) ++gpu_stats_.prep_draws16;
    if (target == nullptr) {
        if (trace_) std::fprintf(trace_, "D %llu fb=%08lX no target\n", static_cast<unsigned long long>(frame_), static_cast<unsigned long>(color_address));
        ++gpu_stats_.skipped_prims;
        return;
    }
    if (batch_active_ && target != batch_target_) flush_batch();
    if (bound_ != target || bound_screen_) bind_target(*target);
    const bool trace_upload = target->cpu_seq > target->gpu_seq;
    if (target->cpu_seq > target->gpu_seq) {
        // The guest wrote this framebuffer since the GPU last drew it: start from its contents.
        upload_guest_framebuffer(memory, color_address, stride, target->format);
        fallback_address_ = color_address;
        fallback_seq_ = target->cpu_seq;
        blit(fallback_, 480.0f, 272.0f, false);
        ++gpu_stats_.cpu_to_target;
    }
    target->gpu_seq = ++seq_;

    const auto layout = ge::vertex_layout(r24(regs, 0x12));
    const bool clear_mode = (r24(regs, 0xD3) & 1u) != 0u;
    if (clear_mode) ++draw_stats_.clears;
    const bool textured = ge::draw_is_textured(regs, layout);

    float su = 1.0f, sv = 1.0f;
    // maxSeenV of a 512-tall through-mode texture keys a pack replacement (#23).
    std::uint16_t max_v = 0;
    if (textured && replacer_ && layout.through && ((r24(regs, 0xB8) >> 8) & 0xFu) == 9u)
        max_v = ge::through_max_v(memory, regs, count, vertex_address, index_address);
    C3D_Tex *tex = textured ? const_cast<C3D_Tex *>(bind_texture(memory, regs, su, sv, layout.through, max_v)) : nullptr;
    const bool sprites = prim == ge::Prim::Sprites;
    if (trace_ && (layout.through || clear_mode || sprites) && (trace_texels_ || tex != nullptr)) {
        const auto ti = ge::texture_info(regs);
        std::fprintf(trace_, "D %llu fb=%08lX prim=%u n=%lu vt=%06lX up=%d clear=%d tex=%d:%08lX %lux%lu f%lu ok=%d tf=%06lX bl=%lu:%06lX at=%lu:%06lX zt=%lu:%06lX sc=%06lX,%06lX\n",
                     static_cast<unsigned long long>(frame_), static_cast<unsigned long>(color_address), static_cast<unsigned>(prim),
                     static_cast<unsigned long>(count), static_cast<unsigned long>(r24(regs, 0x12)), trace_upload ? 1 : 0, clear_mode ? 1 : 0,
                     textured ? 1 : 0, static_cast<unsigned long>(ti.address), static_cast<unsigned long>(ti.width),
                     static_cast<unsigned long>(ti.height), static_cast<unsigned long>(ti.format), tex != nullptr ? 1 : 0,
                     static_cast<unsigned long>(r24(regs, 0xC9)), static_cast<unsigned long>(regs.reg[0x21] & 1u),
                     static_cast<unsigned long>(r24(regs, 0xDF)), static_cast<unsigned long>(regs.reg[0x22] & 1u),
                     static_cast<unsigned long>(r24(regs, 0xDB)), static_cast<unsigned long>(regs.reg[0x23] & 1u),
                     static_cast<unsigned long>(r24(regs, 0xDE)), static_cast<unsigned long>(r24(regs, 0xD4)),
                     static_cast<unsigned long>(r24(regs, 0xD5)));
        if (tex != nullptr && trace_texels_) {
            // Decoded contents: texels with alpha > 0 and with a non-black colour.
            std::vector<std::uint32_t> texels;
            ge::decode_texture(memory, regs, ti, texels);
            std::size_t alpha = 0, colour = 0;
            std::uint32_t amin = 255, amax = 0;
            for (const std::uint32_t c : texels) {
                alpha += (c >> 24) != 0u;
                colour += (c & 0xFFFFFFu) != 0u;
                if ((c & 0xFFFFFFu) != 0u) { amin = std::min(amin, c >> 24); amax = std::max(amax, c >> 24); }
            }
            std::fprintf(trace_, "  colour alpha %lu..%lu mask E8=%06lX E7=%06lX E9=%06lX\n", static_cast<unsigned long>(amin),
                         static_cast<unsigned long>(amax), static_cast<unsigned long>(r24(regs, 0xE8)), static_cast<unsigned long>(r24(regs, 0xE7)),
                         static_cast<unsigned long>(r24(regs, 0xE9)));
            std::fprintf(trace_, "  texels %zu alpha>0 %zu colour %zu clut=%06lX words=%lu cull=%lu:%lu tex %ux%u fmt %d\n", texels.size(), alpha,
                         colour, static_cast<unsigned long>(r24(regs, 0xC5)), static_cast<unsigned long>(regs.clut_words),
                         static_cast<unsigned long>(regs.reg[0x1D] & 1u), static_cast<unsigned long>(r24(regs, 0x9B)), tex->width,
                         tex->height, static_cast<int>(tex->fmt));
        }
    }
    const std::array<std::uint32_t, 20> key = {
        r24(regs, 0xC9), r24(regs, 0xCA), regs.reg[0x22] & 1u, r24(regs, 0xDB), regs.reg[0x21] & 1u, r24(regs, 0xDF),
        r24(regs, 0xE0), r24(regs, 0xE1), r24(regs, 0xE8), regs.reg[0x23] & 1u, r24(regs, 0xDE), r24(regs, 0xE7),
        regs.reg[0x1D] & 1u, r24(regs, 0x9B), layout.through ? 1u : 0u, r24(regs, 0xD3), tex != nullptr ? 1u : 0u,
        sprites ? 1u : 0u, r24(regs, 0xD4), r24(regs, 0xD5)};

    // Transform-mode triangles go through the vertex shader and are batched:
    // a draw whose state and uniforms equal the pending batch's only adds
    // its vertices and indices.
    const bool model = !layout.through && !clear_mode && !sprites && !cpu_vertices_ &&
                       (prim == ge::Prim::Triangles || prim == ge::Prim::TriangleStrip || prim == ge::Prim::TriangleFan);
    if (model) {
        auto *word = sig_.data();
        auto append_words = [&word](const void *source, std::size_t count) {
            std::memcpy(word, source, count * sizeof(*word));
            word += count;
        };
        *word++ = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(target));
        *word++ = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(tex));
        append_words(key.data(), key.size());
        *word++ = r24(regs, 0x12);
        for (std::uint32_t reg = 0x42u; reg <= 0x4Du; ++reg) *word++ = r24(regs, reg);
        *word++ = r24(regs, 0xC6);
        *word++ = r24(regs, 0xC7);
        append_words(regs.view.data(), 12);
        append_words(regs.proj.data(), 16);
        append_words(regs.world.data(), 12);
        if (layout.weights != 0u) append_words(regs.bone.data(), 12u * std::min<std::uint32_t>(layout.weights, 8u));
        append_words(&regs.reg[0x17], 5);
        append_words(&regs.reg[0x50], 0x4B);
        sig_size_ = static_cast<std::size_t>(word - sig_.data());
        // Index room: a pending batch that cannot take this draw is submitted;
        // a full index area submits the GPU frame.
        const std::uint32_t need = (count * 3u + 1u) * 2u;
        if (batch_active_ && index_used_ + batch_index_count_ * 2u + need > kIndexBytes) flush_batch();
        if (index_used_ + need > kIndexBytes) {
            if (need > kIndexBytes) { ++gpu_stats_.skipped_prims; return; }
            flush_frame();
        }
        const bool join = batch_active_ && sig_size_ == batch_sig_size_ &&
                          std::memcmp(sig_.data(), batch_sig_.data(), sig_size_ * sizeof(sig_[0])) == 0;
        if (!join) {
            flush_batch();
            if (tex != nullptr) set_texture_params(tex, regs);
            if (!state_valid_ || key != frag_key_) {
                apply_fragment_state(regs, tex != nullptr, clear_mode, sprites);
                frag_key_ = key;
            }
            if (tex != nullptr && (!state_valid_ || tex != bound_tex_ || std::memcmp(tex, &bound_tex_copy_, sizeof(C3D_Tex)) != 0)) {
                C3D_TexBind(0, probe_applied_ == 2 && probe_tex_.data ? &probe_tex_ : tex);
                bound_tex_ = tex;
                std::memcpy(&bound_tex_copy_, tex, sizeof(C3D_Tex));
            }
            set_scissor(regs);
            state_valid_ = true;
        }
        const u64 vertex_start = tick();
        add(gpu_stats_.prep_ticks, prep_start, vertex_start);
        draw_model(memory, regs, layout, prim, count, vertex_address, index_address, !join, tex != nullptr, su, sv);
        fast_valid_ = true;
        fast_version_ = regs.state_version;
        fast_frame_ = frame_;
        fast_target_ = target;
        fast_layout_ = layout;
        fast_textured_ = tex != nullptr;
        fast_su_ = su;
        fast_sv_ = sv;
        return;
    }

    flush_batch();
    if (tex != nullptr) set_texture_params(tex, regs);
    if (!state_valid_ || key != frag_key_) {
        apply_fragment_state(regs, tex != nullptr, clear_mode, sprites);
        frag_key_ = key;
    }
    if (tex != nullptr && (!state_valid_ || tex != bound_tex_ || std::memcmp(tex, &bound_tex_copy_, sizeof(C3D_Tex)) != 0)) {
        C3D_TexBind(0, probe_applied_ == 2 && probe_tex_.data ? &probe_tex_ : tex);
        bound_tex_ = tex;
        std::memcpy(&bound_tex_copy_, tex, sizeof(C3D_Tex));
    }
    set_scissor(regs);
    state_valid_ = true;
    u32 *cmd_base = nullptr;
    u32 cmd_size = 0, cmd_before = 0;
    GPUCMD_GetBuffer(&cmd_base, &cmd_size, &cmd_before);
    const u64 vertex_start = tick();
    add(gpu_stats_.prep_ticks, prep_start, vertex_start);

    ge::decode_screen_vertices(memory, regs, count, vertex_address, index_address, screen_);

    const bool flat = (r24(regs, 0x50) & 1u) == 0u;
    std::uint32_t emitted = 0;
    Vertex *out = nullptr;
    auto put = [&](const ge::ScreenVertex &s, float x, float y, float z, float u, float v, const ge::Rgba &c) {
        *out++ = Vertex{x * s.w, y * s.w, z * s.w, s.w, u, v, c[0], c[1], c[2], c[3]};
        ++emitted;
    };
    auto triangle = [&](const ge::ScreenVertex &a, const ge::ScreenVertex &b, const ge::ScreenVertex &d) {
        if (a.clipped || b.clipped || d.clipped) return;
        const auto &ca = flat ? d.color : a.color, &cb = flat ? d.color : b.color;
        put(a, a.x, a.y, a.z, a.u, a.v, ca);
        put(b, b.x, b.y, b.z, b.u, b.v, cb);
        put(d, d.x, d.y, d.z, d.u, d.v, d.color);
    };

    std::uint32_t capacity = 0;
    switch (prim) {
    case ge::Prim::Sprites: capacity = count / 2u * 6u; break;
    case ge::Prim::Triangles: capacity = count / 3u * 3u; break;
    default: capacity = count >= 3u ? (count - 2u) * 3u : 0u; break;
    }
    if (capacity == 0u) return;
    std::uint32_t first = 0;
    out = alloc_vertices(capacity, first);
    if (out == nullptr) { ++gpu_stats_.skipped_prims; return; }
    const auto &v = screen_;
    switch (prim) {
    case ge::Prim::Sprites:
        for (std::uint32_t i = 0; i + 1 < count; i += 2) {
            const auto &a = v[i], &b = v[i + 1];
            // Corners keep the software mapping: u follows x and v follows y from a to b.
            ge::ScreenVertex s = b;
            s.w = 1.0f;
            put(s, a.x, a.y, b.z, a.u, a.v, b.color);
            put(s, b.x, a.y, b.z, b.u, a.v, b.color);
            put(s, a.x, b.y, b.z, a.u, b.v, b.color);
            put(s, a.x, b.y, b.z, a.u, b.v, b.color);
            put(s, b.x, a.y, b.z, b.u, a.v, b.color);
            put(s, b.x, b.y, b.z, b.u, b.v, b.color);
        }
        break;
    case ge::Prim::Triangles:
        for (std::uint32_t i = 0; i + 2 < count; i += 3) triangle(v[i], v[i + 1], v[i + 2]);
        break;
    case ge::Prim::TriangleStrip:
        for (std::uint32_t i = 0; i + 2 < count; ++i)
            (i & 1u) ? triangle(v[i + 1], v[i], v[i + 2]) : triangle(v[i], v[i + 1], v[i + 2]);
        break;
    default: // TriangleFan
        for (std::uint32_t i = 1; i + 1 < count; ++i) triangle(v[0], v[i], v[i + 1]);
        break;
    }
    arena_used_ = last_alloc_ + emitted * static_cast<std::uint32_t>(sizeof(Vertex)); // return the unused tail
    const u64 uniform_start = tick();
    add(gpu_stats_.vertex_ticks, vertex_start, uniform_start);
    if (trace_) {
        std::fprintf(trace_, "  emitted %lu", static_cast<unsigned long>(emitted));
        for (std::uint32_t i = 0; i < count && i < 4u; ++i)
            std::fprintf(trace_, " (%.1f,%.1f,%.3f uv %.1f,%.1f c%02X%02X%02X%02X%s)", screen_[i].x, screen_[i].y, screen_[i].z, screen_[i].u,
                         screen_[i].v, screen_[i].color[0], screen_[i].color[1], screen_[i].color[2], screen_[i].color[3],
                         screen_[i].clipped ? " clip" : "");
        std::fputc('\n', trace_);
    }
    if (emitted == 0u) return;
    C3D_Mtx projection = target_projection(sx_, sy_);
    if (pixel_exact_.marker != 0u && native_ && (r24(regs, 0xC6) & pixel_exact_.marker) != 0u) {
        bool inside = count != 0u;
        for (std::uint32_t i = 0; inside && i < count; ++i)
            inside = screen_[i].x >= pixel_exact_.x0 && screen_[i].x <= pixel_exact_.x1 &&
                     screen_[i].y >= pixel_exact_.y0 && screen_[i].y <= pixel_exact_.y1;
        if (inside) {
            projection = target_projection(1.0f, 1.0f);
            projection.r[0].w += 2.0f * pixel_exact_.dx / kTargetSize;
            projection.r[1].w += kTargetYSign * 2.0f * pixel_exact_.dy / kTargetSize;
        }
    }
    set_matrix(u_.screen, vp_adjust(projection));
    use_screen_vertices(su, sv);
    const u64 submit_start = tick();
    add(gpu_stats_.uniform_ticks, uniform_start, submit_start);
    use_buffer(Layout::Screen);
    C3D_DrawArrays(GPU_TRIANGLES, static_cast<int>(first), static_cast<int>(emitted));
    gpu_stats_.pica_vertices += emitted;
    add(gpu_stats_.submit_ticks, submit_start, tick());
    u32 *b = nullptr;
    u32 s = 0, after = 0;
    GPUCMD_GetBuffer(&b, &s, &after);
    if (b == cmd_base && after >= cmd_before) {
        gpu_stats_.command_words += after - cmd_before;
        ++gpu_stats_.counted_draws;
    }
    ++gpu_stats_.draws;
    gpu_stats_.triangles += emitted / 3u;
}

// Shader uniforms of a model draw (start of a batch): screen matrix and
// lighting rebuilt only when their GE registers change.
void GpuRenderer::set_model_uniforms(const ge::GeRegisters &regs, const ge::VertexLayout &layout, bool textured, float scale_u,
                                     float scale_v) {
    // screen = target projection x viewport x PROJ x VIEW (see the shader
    // header): the screen mapping of decode_screen_vertices as a matrix.
    {
        std::array<std::uint32_t, 8 + 12 + 16> key{};
        for (std::uint32_t i = 0; i < 6; ++i) key[i] = r24(regs, 0x42 + i);
        key[6] = r24(regs, 0x4C);
        key[7] = r24(regs, 0x4D);
        std::memcpy(&key[8], regs.view.data(), 12 * sizeof(float));
        std::memcpy(&key[20], regs.proj.data(), 16 * sizeof(float));
        if (!screen_valid_ || key != screen_key_) {
            screen_key_ = key;
            screen_valid_ = true;
            const float vpx = ge::ge_float(r24(regs, 0x42)), vpy = ge::ge_float(r24(regs, 0x43)), vpz = ge::ge_float(r24(regs, 0x44));
            const float vcx = ge::ge_float(r24(regs, 0x45)), vcy = ge::ge_float(r24(regs, 0x46)), vcz = ge::ge_float(r24(regs, 0x47));
            const float offx = static_cast<float>(r24(regs, 0x4C) & 0xFFFFu) / 16.0f, offy = static_cast<float>(r24(regs, 0x4D) & 0xFFFFu) / 16.0f;
            C3D_Mtx a;
            Mtx_Zeros(&a);
            a.r[0].x = 2.0f * vpx * sx_ / kTargetSize; a.r[0].w = 2.0f * (vcx - offx) * sx_ / kTargetSize - 1.0f;
            a.r[1].y = kTargetYSign * 2.0f * vpy * sy_ / kTargetSize;
            a.r[1].w = kTargetYSign * (2.0f * (vcy - offy) * sy_ / kTargetSize - 1.0f);
            a.r[2].z = -vpz / 65535.0f; a.r[2].w = -vcz / 65535.0f;
            a.r[3].w = 1.0f;
            C3D_Mtx p;
            const auto &pr = regs.proj; // column-major: clip.x = e.x*p0 + e.y*p4 + e.z*p8 + p12
            for (int i = 0; i < 4; ++i) { p.r[i].x = pr[i]; p.r[i].y = pr[4 + i]; p.r[i].z = pr[8 + i]; p.r[i].w = pr[12 + i]; }
            screen_mtx_ = multiply(a, multiply(p, ge_matrix43(regs.view.data())));
        }
        set_matrix(u_.screen, vp_adjust(screen_mtx_));
    }
    {
        const float *w = regs.world.data(); // rows: x' = x*m0 + y*m3 + z*m6 + m9 (ge_matrix43)
        for (int j = 0; j < 3; ++j) set_uniform(u_.world + j, w[j], w[3 + j], w[6 + j], w[9 + j]);
    }

    if (textured) {
        const auto info = ge::texture_info(regs);
        const float tw = static_cast<float>(info.width) * scale_u, th = static_cast<float>(info.height) * scale_v;
        set_uniform(u_.uvxf, ge::ge_float(r24(regs, 0x48)) * tw, ge::ge_float(r24(regs, 0x49)) * th,
                    ge::ge_float(r24(regs, 0x4A)) * tw, ge::ge_float(r24(regs, 0x4B)) * th);
    }

    const bool skinned = layout.weights != 0u;
    set_bool(u_.skin, skinned && probe_applied_ != 6);
    if (skinned) {
        for (std::uint32_t b = 0; b < layout.weights && b < 8u; ++b) {
            const float *m = &regs.bone[b * 12u];
            for (int j = 0; j < 3; ++j) set_uniform(u_.bones + static_cast<int>(b) * 3 + j, m[j], m[3 + j], m[6 + j], m[9 + j]);
        }
    }

    // Lighting: LIGHTING_ENABLE, LIGHT_ENABLE0-3 and 0x50-0x9A, plus whether
    // the vertex has a colour (material colour selection).
    std::array<std::uint32_t, 5 + 0x4B + 1> lkey{};
    for (std::uint32_t i = 0; i < 5; ++i) lkey[i] = regs.reg[0x17 + i];
    for (std::uint32_t i = 0; i < 0x4B; ++i) lkey[5 + i] = regs.reg[0x50 + i];
    lkey[5 + 0x4B] = layout.color_format >= 4u ? 1u : 0u;
    if (!light_valid_ || lkey != light_key_) {
        light_key_ = lkey;
        light_valid_ = true;
        light_ = ge::lighting_setup(regs, layout);
        const ge::LightingSetup &l = light_;
        if (l.enabled) {
            auto color = [this](int loc, const std::array<float, 4> &c, float alpha) { set_uniform(loc, c[0], c[1], c[2], alpha); };
            color(u_.emissive, l.emissive, 0.0f);
            color(u_.matamb, l.material_ambient, l.material_ambient[3]);
            color(u_.matdif, l.material_diffuse, 0.0f);
            color(u_.matspe, l.material_specular, 0.0f);
            color(u_.sceneamb, l.scene_ambient, l.scene_ambient[3]);
            set_uniform(u_.matsel, l.vertex_ambient ? 1.0f : 0.0f, l.vertex_diffuse ? 1.0f : 0.0f, l.vertex_specular ? 1.0f : 0.0f,
                        l.reverse_normals ? -1.0f : 1.0f);
            set_uniform(u_.misc, l.specular_power, 0.0f, 0.0f, 0.0f);
            for (int i = 0; i < 4; ++i) {
                const auto &li = l.lights[i];
                if (!li.enabled) continue;
                set_uniform(u_.lpos + i, li.position[0], li.position[1], li.position[2], 0.0f);
                float d[3] = {li.direction[0], li.direction[1], li.direction[2]};
                const float dl = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                if (dl > 0.0f) for (auto &c : d) c /= dl;
                set_uniform(u_.ldir + i, d[0], d[1], d[2], 0.0f);
                if (li.kind == 0u) set_uniform(u_.latt + i, 1.0f, 0.0f, 0.0f, 0.0f);
                else set_uniform(u_.latt + i, li.attenuation[0], li.attenuation[1], li.attenuation[2], 0.0f);
                set_uniform(u_.lspot + i, li.kind == 2u ? li.spot_exponent : 0.0f, li.kind == 2u ? li.spot_cutoff : -2.0f,
                            li.kind != 0u ? 1.0f : 0.0f, li.components == 2u ? l.specular_power : 1.0f);
                color(u_.lamb + i, li.ambient, 0.0f);
                color(u_.ldif + i, li.diffuse, 0.0f);
                if (li.components == 1u) color(u_.lspe + i, li.specular, 0.0f);
                else set_uniform(u_.lspe + i, 0.0f, 0.0f, 0.0f, 0.0f);
            }
        }
    }
    set_bool(u_.light, light_.enabled && probe_applied_ != 6 && probe_applied_ != 7);
    if (light_.enabled)
        for (int i = 0; i < 4; ++i) {
            const auto &li = light_.lights[i];
            set_bool(u_.lights[i], li.enabled);
            set_bool(u_.lights_fast[i], lf_on_ && li.enabled && li.kind == 0u && li.components == 0u);
        }
}

// Transform-mode triangles through the vertex shader (shaders/ge.v.pica): the
// CPU only unpacks the referenced vertices (morph targets blended) into the
// arena and appends triangle-list indices to the batch; transform, skinning
// and lighting run on the PICA200 with the GE matrices and light registers
// as uniforms (set when the draw starts a batch).
void GpuRenderer::draw_model(psprecomp::GuestMemory &memory, const ge::GeRegisters &regs, const ge::VertexLayout &layout,
                             ge::Prim prim, std::uint32_t count, std::uint32_t vertex_address, std::uint32_t index_address,
                             bool start, bool textured, float scale_u, float scale_v) {
    if (count < 3u) return;
    if (layout.weights != 0u) gpu_stats_.skin_vertices += count;
    if (light_.enabled) {
        gpu_stats_.lit_vertices += count;
        for (const auto &li : light_.lights) {
            gpu_stats_.light_terms += li.enabled ? count : 0u;
            gpu_stats_.fast_light_terms += li.enabled && li.kind == 0u && li.components == 0u ? count : 0u;
        }
    }
    auto tick = [this] { return timed_ ? svcGetSystemTick() : 0u; };
    auto add = [this](std::uint64_t &acc, u64 from, u64 to) { if (timed_ && to - from > tick_cost_) acc += (to - from - tick_cost_) * 16u; };
    const u64 vertex_start = tick();
    // Referenced vertex range; indices read through one pointer when the
    // index buffer is in guest memory.
    const std::uint32_t isize = layout.index_format == 1u ? 1u : layout.index_format == 2u ? 2u : 0u;
    const std::uint8_t *ip = isize != 0u ? memory.raw_pointer(index_address, count * isize) : nullptr;
    auto index_at = [&](std::uint32_t i) -> std::uint32_t {
        if (ip != nullptr) return isize == 1u ? ip[i] : static_cast<std::uint32_t>(ip[2u * i] | (ip[2u * i + 1u] << 8));
        return ge::vertex_index(memory, layout, index_address, i);
    };
    std::uint32_t lo = 0, hi = count - 1u;
    if (isize != 0u) {
        lo = ~0u; hi = 0u;
        for (std::uint32_t i = 0; i < count; ++i) {
            const auto index = index_at(i);
            lo = std::min(lo, index);
            hi = std::max(hi, index);
        }
    }
    const std::uint32_t n = hi - lo + 1u;
    const bool skinned = layout.weights != 0u;
    const std::uint32_t stride = skinned ? sizeof(ShaderVertex) : static_cast<std::uint32_t>(offsetof(ShaderVertex, w));
    if (n * stride > kVertexBytes) { ++gpu_stats_.skipped_prims; return; }
    const std::uint32_t material = layout.color_format >= 4u ? 0u : (r24(regs, 0x55) | ((r24(regs, 0x58) & 0xFFu) << 24));
    std::uint32_t first;
    if (isize == 0u && layout.morphs <= 1u) {
        // Non-indexed: the draw joins (or opens) a run of contiguous draws;
        // its vertices are converted when the run ends (close_run).
        const std::uint32_t vtype = r24(regs, 0x12);
        if (!run_.continues(vertex_address, vtype, material, count)) {
            close_run();
            // Reserve room for the run in one block; a full arena submits the
            // GPU frame first (no run is open, the batch continues).
            const std::uint32_t at = (arena_used_ + stride - 1u) / stride * stride;
            const std::uint32_t room = at < kVertexBytes ? (kVertexBytes - at) / stride : 0u;
            const std::uint32_t capacity = std::max(count, std::min<std::uint32_t>(kRunVertices, room >= count ? room : kRunVertices));
            auto *block = static_cast<std::uint8_t *>(alloc_linear(capacity * stride, stride));
            if (block == nullptr) { ++gpu_stats_.skipped_prims; return; }
            run_offset_ = static_cast<std::uint32_t>(block - arena_);
            run_ = ge::ModelRun{true, vertex_address, layout.size, vtype, material, 0u, capacity, run_offset_ / stride};
            run_layout_ = layout;
            run_regs_.reg[0x55] = regs.reg[0x55];
            run_regs_.reg[0x58] = regs.reg[0x58];
            run_memory_ = &memory;
        }
        first = run_.append(count);
        ++gpu_stats_.run_draws;
    } else {
        close_run();
        // A full vertex arena submits the GPU frame (and with it the pending
        // batch); the GPU state stays, so the batch simply continues.
        auto *block = static_cast<std::uint8_t *>(alloc_linear(n * stride, stride));
        if (block == nullptr) { ++gpu_stats_.skipped_prims; return; }
        // Index of the first vertex from arena_ (the attribute buffer base); the
        // arena holds fewer than 0x10000 vertices of any layout.
        first = static_cast<std::uint32_t>(block - arena_) / stride;
        const u64 fill_start = tick();
        fill_model_vertices(memory, regs, layout, vertex_address, lo, n, block);
        add(gpu_stats_.fill_ticks, fill_start, tick());
    }
    // Pick the destination after vertex allocation, which can submit the old
    // batch and reset the arena. draw() reserved space for this draw and padding.
    auto *const indices = reinterpret_cast<std::uint16_t *>(arena_ + kVertexBytes + index_used_) + batch_index_count_;
    auto *out = indices;
    auto tri = [&out](std::uint16_t a, std::uint16_t b, std::uint16_t c) {
        *out++ = a;
        *out++ = b;
        *out++ = c;
    };
    if (isize == 0u) {
        ge::append_triangles(prim, count, [first](std::uint32_t i) { return static_cast<std::uint16_t>(first + i); }, tri);
    } else {
        ge::append_triangles(prim, count, [&](std::uint32_t i) { return static_cast<std::uint16_t>(first + index_at(i) - lo); }, tri);
    }
    const auto index_count = static_cast<std::uint32_t>(out - indices);
    batch_index_count_ += index_count;
    const u64 uniform_start = tick();
    add(gpu_stats_.vertex_ticks, vertex_start, uniform_start);
    if (start || !batch_active_) {
        // Starts a batch (also when a full arena submitted the previous one
        // while this draw was joining it: the state is still set).
        if (start) set_model_uniforms(regs, layout, textured, scale_u, scale_v);
        batch_active_ = true;
        batch_sig_size_ = sig_size_;
        std::memcpy(batch_sig_.data(), sig_.data(), sig_size_ * sizeof(sig_[0]));
        batch_target_ = bound_;
        batch_layout_ = skinned ? Layout::Skinned : Layout::Model;
    }
    add(gpu_stats_.uniform_ticks, uniform_start, tick());
    ++gpu_stats_.model_draws;
    gpu_stats_.model_vertices += n;
    gpu_stats_.triangles += index_count / 3u;
}

void GpuRenderer::fill_model_vertices(psprecomp::GuestMemory &memory, const ge::GeRegisters &regs, const ge::VertexLayout &layout,
                                      std::uint32_t vertex_address, std::uint32_t lo, std::uint32_t n, std::uint8_t *out) {
    const std::uint32_t stride = layout.weights != 0u ? sizeof(ShaderVertex) : static_cast<std::uint32_t>(offsetof(ShaderVertex, w));
    static_assert(offsetof(ShaderVertex, r) == ge::kPackedColorOffset && offsetof(ShaderVertex, w) == ge::kPackedWeightOffset &&
                  sizeof(ShaderVertex) == ge::kPackedVertexBytes);
    auto unpack = [&](std::uint8_t *dst) {
        // Straight into the shader layout; morphing and odd ranges per vertex below.
        if (ge::decode_packed_vertices(memory, regs, layout, vertex_address, lo, n, dst, stride)) return;
        if (model_.size() < n) model_.resize(n);
        if (!ge::decode_model_vertices(memory, regs, layout, vertex_address, lo, n, model_.data()))
            for (std::uint32_t k = 0; k < n; ++k)
                if (!ge::decode_model_vertex(memory, regs, layout, vertex_address, lo + k, model_[k])) model_[k] = ge::ModelVertex{};
        ShaderVertex s;
        for (std::uint32_t k = 0; k < n; ++k) {
            const ge::ModelVertex &m = model_[k];
            s.x = m.pos[0]; s.y = m.pos[1]; s.z = m.pos[2];
            s.nx = m.normal[0]; s.ny = m.normal[1]; s.nz = m.normal[2];
            s.u = m.uv[0]; s.v = m.uv[1];
            s.r = m.color[0]; s.g = m.color[1]; s.b = m.color[2]; s.a = m.color[3];
            std::memcpy(s.w, m.weights, sizeof s.w);
            std::memcpy(dst + k * stride, &s, stride);
        }
    };
    // Unchanged guest vertices drawn again (most models, every frame) are
    // copied from the vertex cache instead of being unpacked. Morphing blends
    // with GE weight registers, so it is always unpacked.
    const std::uint32_t raw_size = n * layout.size;
    const std::uint8_t *raw = vertex_cache_enabled_ && layout.morphs <= 1u ? memory.raw_pointer(vertex_address + lo * layout.size, raw_size)
                                                                            : nullptr;
    const std::uint8_t *cached = nullptr;
    if (raw != nullptr) {
        const std::uint32_t material = layout.color_format >= 4u ? 0u : (r24(regs, 0x55) | ((r24(regs, 0x58) & 0xFFu) << 24));
        cached = vertex_cache_.get(ge::VertexCacheKey{vertex_address, r24(regs, 0x12), lo, n, material}, raw, raw_size, n * stride, frame_,
                                   unpack);
    }
    if (cached != nullptr) std::memcpy(out, cached, n * stride);
    else unpack(out);
}

void GpuRenderer::close_run() {
    if (!run_.active) return;
    run_.active = false;
    const u64 start = timed_ ? svcGetSystemTick() : 0u;
    const std::uint32_t stride = run_layout_.weights != 0u ? sizeof(ShaderVertex) : static_cast<std::uint32_t>(offsetof(ShaderVertex, w));
    run_regs_.reg[0x12] = run_.vertex_type;
    fill_model_vertices(*run_memory_, run_regs_, run_layout_, run_.address, 0u, run_.count, arena_ + run_offset_);
    // Nothing was allocated after the run's block (alloc_linear closes runs
    // first): its unused tail goes back to the arena.
    arena_used_ = run_offset_ + run_.count * stride;
    last_alloc_ = run_offset_;
    ++gpu_stats_.model_runs;
    if (timed_) {
        const u64 end = svcGetSystemTick();
        if (end - start > tick_cost_) gpu_stats_.fill_ticks += (end - start - tick_cost_) * 16u;
    }
}

void GpuRenderer::transfer(psprecomp::GuestMemory &memory, const ge::GeRegisters &regs) {
    // Block transfers copy guest memory exactly like the reference renderer; a
    // destination inside a GPU framebuffer then holds newer data than the GPU copy.
    close_run(); // the copy may overwrite vertices of the open run
    ge::SoftwareRenderer copy;
    copy.transfer(memory, regs);
    ++draw_stats_.transfers;
    const auto dst = (r24(regs, 0xB4) & 0xFFFFF0u) | ((r24(regs, 0xB5) >> 16) & 0xFFu) << 24;
    note_cpu_write(dst, 1);
}

void GpuRenderer::present(psprecomp::GuestMemory &memory, const hle::DisplayFramebufInfo &fb) {
    // A frame that is not drawn (set_frame_skip) is not shown either: the screen keeps the
    // last drawn frame. The game's flip to a new framebuffer ends the skipped frame.
    const bool flip = fb.active && fb.topaddr != last_flip_addr_;
    if (flip) last_flip_addr_ = fb.topaddr;
    if (skip_frame_) {
        if (flip) {
            ++gpu_stats_.skipped_frames;
            hold_until_flip_ = true; // the framebuffer just displayed was not drawn: stale
            frame_boundary();
        }
        return;
    }
    if (hold_until_flip_) { // show nothing new until the game flips to a frame that was drawn
        if (!flip) return;
        hold_until_flip_ = false;
    }
    // The picture to show and its version. When the screen already shows it,
    // nothing is submitted: draws of the frame being built stay queued until
    // the game displays it (the game runs at 30 frames/s or less, presents
    // come every vblank).
    C3D_Tex *source = nullptr;
    std::uint64_t source_seq = 0;
    Target *t = nullptr;
    std::uint32_t address = 0, format = 0;
    bool cpu = false;
    if (fb.active && fb.topaddr != 0u) {
        address = psprecomp::GuestMemory::canonical(fb.topaddr);
        format = static_cast<std::uint32_t>(fb.pixelformat);
        t = target_for(address, format, false);
        if (t != nullptr && t->gpu_seq > t->cpu_seq) {
            source = &t->tex;
            source_seq = t->gpu_seq;
        } else {
            cpu = true;
            source = &fallback_;
        }
    }
    if (trace_) {
        std::fprintf(trace_, "P %llu active=%d top=%08lX fmt=%lu w=%lu target=%d gseq=%llu cseq=%llu cpu=%d src=%s same=%d\n",
                     static_cast<unsigned long long>(frame_), fb.active ? 1 : 0, static_cast<unsigned long>(fb.topaddr),
                     static_cast<unsigned long>(fb.pixelformat), static_cast<unsigned long>(fb.bufferwidth), t != nullptr ? 1 : 0,
                     static_cast<unsigned long long>(t ? t->gpu_seq : 0), static_cast<unsigned long long>(t ? t->cpu_seq : 0), cpu ? 1 : 0,
                     source == nullptr ? "none" : (cpu ? "guest" : "target"), (!cpu && source == shown_ && source_seq == shown_seq_) ? 1 : 0);
        if (--trace_left_ == 0u) { std::fclose(trace_); trace_ = nullptr; }
    }
    if (!cpu && source == shown_ && source_seq == shown_seq_) {
        ++gpu_stats_.skipped_presents;
        return;
    }
    begin_frame();
    flush_batch(); // before the top screen becomes the render target
    last_present_cpu_ = cpu;
    bool new_content = source != nullptr;
    if (cpu) {
        // Movie frames and other CPU-written pictures: convert only when changed.
        const std::uint64_t version = t != nullptr ? t->cpu_seq : ++seq_;
        const bool upload = fallback_address_ != address || fallback_seq_ != version;
        new_content = upload || shown_ != source;
        if (upload) {
            upload_guest_framebuffer(memory, address, static_cast<std::uint32_t>(fb.bufferwidth), format);
            fallback_address_ = address;
            fallback_seq_ = version;
        }
        source_seq = version;
        ++gpu_stats_.cpu_presents;
    } else if (source != nullptr) {
        ++gpu_stats_.gpu_presents;
    }
    shown_ = source;
    shown_seq_ = source_seq;
    if (capturing_ && in_frame_) capture_flush();
    if (capturing_) std::snprintf(capture_draw_, sizeof capture_draw_, "99,6,1,0,1,%u,%u,0,0,0,0,0,00000000", cpu ? 480u : 400u, cpu ? 272u : 240u);
    C3D_FrameDrawOn(present_target());
    bound_ = nullptr;
    bound_screen_ = true;
    if (source == nullptr) C3D_RenderTargetClear(present_target(), C3D_CLEAR_ALL, 0x000000FFu, 0);
    else if (cpu) blit(*source, 480.0f, 272.0f, true);
    else blit(*source, 480.0f * sx_, 272.0f * sy_, true); // native: 400x240, one texel per screen pixel
    if (capturing_) capture_flush(); // the present blit
    present_pending_ = true;
    if (pipe_) last_present_slot_ = slot_;
    end_frame();
    if (new_content) ++presented_content_count_;
    if (capturing_) {
        std::fputs(capture_text_.c_str(), capture_file_);
        std::fflush(capture_file_);
        capture_text_.clear();
        capturing_ = false;
        capture_cool_ = 20u;
    } else if (capture_file_ != nullptr && capture_left_ > 0u && !pipe_) {
        if (capture_cool_ > 0u) --capture_cool_;
        else if (last_wait_ticks_ >= capture_min_wait_) { // the previous GPU frame drew this long past submission
            capturing_ = true;
            capture_idx_ = 0;
            capture_draw_[0] = '\0';
            --capture_left_;
        }
    }
    frame_boundary();
}

// Between game frames: frame overlap (set_pipeline), viewport clipping, light path and scale
// changes (set_native) start with the next frame, never inside one; frame skipping decides
// whether the next frame is drawn.
void GpuRenderer::frame_boundary() {
    ++frame_;
    if (const int mode = skip_req_.load(std::memory_order_relaxed); mode != 0 && pipe_) {
        const float cost = gpu_cost_ms_.load(std::memory_order_relaxed);
        if (mode == 2) skipping_ = true;
        else if (!skipping_ && cost > 32.0f) skipping_ = true;
        else if (skipping_ && cost < 27.0f) skipping_ = false;
        skip_frame_ = skipping_ && !skip_frame_; // every other frame: a steady half rate
    } else {
        skipping_ = skip_frame_ = false;
    }
    if (const int lm = lf_mode_req_.load(std::memory_order_relaxed); (lm == 1 || (lm == 2 && (frame_ & 1u) != 0u)) != lf_on_) {
        lf_on_ = !lf_on_;
        light_valid_ = false; // set_model_uniforms sets the light bools again
    }
    if (pipe_ok_ && !in_frame_ && pipe_req_.load(std::memory_order_relaxed) != pipe_) {
        if (pipe_) pipe_leave();
        else pipe_enter();
    }
    if (const int vm = vp_mode_req_.load(std::memory_order_relaxed);
        (vm == 3 ? static_cast<int>(frame_ % 3u) : vm) != clip_kind_) {
        clip_kind_ = vm == 3 ? static_cast<int>(frame_ % 3u) : vm;
        vp_on_ = clip_kind_ == 1;
        fb_short_ = clip_kind_ == 2 && native_;
        state_valid_ = false; // set_scissor binds viewport and framebuffer again
        fast_valid_ = false;
    }
    if (const bool n = native_req_.load(std::memory_order_relaxed); n != native_) {
        native_ = n;
        sx_ = n ? 400.0f / 480.0f : 1.0f;
        sy_ = n ? 240.0f / 272.0f : 1.0f;
        screen_valid_ = false;
        state_valid_ = false;
        fast_valid_ = false;
    }
}

bool GpuRenderer::read_top_screen(std::vector<std::uint8_t> &rgb) {
    if (in_frame_) return false;
    auto *buffer = static_cast<std::uint32_t *>(linearAlloc(240u * 400u * 4u));
    if (buffer == nullptr) return false;
    const std::uint32_t flags = GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(0) | GX_TRANSFER_RAW_COPY(0) |
                                GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) | GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGBA8) |
                                GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO);
    if (pipe_) { // both slots drawn, then a direct transfer outside the slot queues
        pipe_wait(0);
        pipe_wait(1);
        GX_BindQueue(nullptr);
        GX_DisplayTransfer(static_cast<u32 *>(slots_[last_present_slot_].top->frameBuf.colorBuf), GX_BUFFER_DIM(240, 400),
                           reinterpret_cast<u32 *>(buffer), GX_BUFFER_DIM(240, 400), flags);
        gspWaitForPPF();
        GX_BindQueue(&slots_[slot_].queue);
    } else {
        C3D_SyncDisplayTransfer(static_cast<u32 *>(top_->frameBuf.colorBuf), GX_BUFFER_DIM(240, 400), reinterpret_cast<u32 *>(buffer),
                                GX_BUFFER_DIM(240, 400), flags);
    }
    GSPGPU_InvalidateDataCache(buffer, 240u * 400u * 4u);
    rgb.resize(400u * 240u * 3u);
    // Same layout as the LCD framebuffer: column sx of the screen is row sx, bottom pixel first.
    for (std::uint32_t sy = 0; sy < 240u; ++sy)
        for (std::uint32_t sx = 0; sx < 400u; ++sx) {
            const std::uint32_t c = buffer[sx * 240u + (239u - sy)]; // 0xRRGGBBAA
            auto *p = &rgb[(static_cast<std::size_t>(sy) * 400u + sx) * 3u];
            p[0] = static_cast<std::uint8_t>(c >> 24); p[1] = static_cast<std::uint8_t>(c >> 16); p[2] = static_cast<std::uint8_t>(c >> 8);
        }
    linearFree(buffer);
    return true;
}

} // namespace p3p3ds::n3ds
