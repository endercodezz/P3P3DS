#pragma once
// Target-agnostic GE front end shared by every renderer backend: vertex
// decoding + transform to screen space, texture parameters and texel decoding.
// SoftwareRenderer rasterizes the result on the CPU; the New 3DS backend
// (platform/3ds/gpu_renderer.cpp) hands it to the PICA200.
// Register meanings: PSPSDK psp/pspsdk/src/gu/pspge.h / pspgu.h.
#include "p3p3ds/ge/renderer.hpp"

#include <array>
#include <cstdint>
#include <vector>

namespace p3p3ds::ge {

using Rgba = std::array<std::uint8_t, 4>; // r, g, b, a

struct ScreenVertex {
    // Screen pixels (x, y), depth 0..65535 (z) and clip w (1 in through mode).
    float x{}, y{}, z{}, w{1.0f};
    float u{}, v{}; // texels
    Rgba color{255, 255, 255, 255};
    bool clipped{}; // outside guest memory, or behind the eye (w <= 0)
};

struct TextureInfo {
    std::uint32_t address{}, stride{}, width{1}, height{1}, format{}, clut_format{};
    bool swizzled{};
};

[[nodiscard]] inline Rgba unpack16(std::uint32_t c, std::uint32_t format) {
    auto expand = [](std::uint32_t v, int bits) { return static_cast<std::uint8_t>((v << (8 - bits)) | (v >> (2 * bits - 8 > 0 ? 2 * bits - 8 : 0))); };
    switch (format) {
    case 0: return {expand(c & 0x1F, 5), expand((c >> 5) & 0x3F, 6), expand((c >> 11) & 0x1F, 5), 255};
    case 1: return {expand(c & 0x1F, 5), expand((c >> 5) & 0x1F, 5), expand((c >> 10) & 0x1F, 5), static_cast<std::uint8_t>((c >> 15) ? 255 : 0)};
    default: return {static_cast<std::uint8_t>((c & 0xF) * 17), static_cast<std::uint8_t>(((c >> 4) & 0xF) * 17),
                     static_cast<std::uint8_t>(((c >> 8) & 0xF) * 17), static_cast<std::uint8_t>(((c >> 12) & 0xF) * 17)};
    }
}

[[nodiscard]] inline Rgba unpack32(std::uint32_t c) {
    return {static_cast<std::uint8_t>(c), static_cast<std::uint8_t>(c >> 8), static_cast<std::uint8_t>(c >> 16), static_cast<std::uint8_t>(c >> 24)};
}

// Texturing applies to this draw (TEXTURE_ENABLE, UVs present, not clear mode).
[[nodiscard]] bool draw_is_textured(const GeRegisters &regs, const VertexLayout &layout);
[[nodiscard]] TextureInfo texture_info(const GeRegisters &regs);

// One vertex as stored (morph targets already blended): model-space position
// and normal (s8/s16 scaled to [-1, 1) in transform mode, raw in through
// mode), UV (texels in through mode, else normalised), colour (the material
// ambient colour when the vertex has none) and skinning weights.
struct ModelVertex {
    float pos[3]{}, normal[3]{}, uv[2]{}, weights[8]{};
    Rgba color{255, 255, 255, 255};
    bool has_color{};
};

// Vertex `index` of the buffer at `vertex_address`; false outside guest memory.
bool decode_model_vertex(psprecomp::GuestMemory &memory, const GeRegisters &regs, const VertexLayout &layout,
                         std::uint32_t vertex_address, std::uint32_t index, ModelVertex &out);
// Vertices first .. first + count - 1, the same values as decode_model_vertex,
// in one pass over guest memory. False (out untouched) for morphing, through
// mode or a range outside guest memory: the caller then decodes per vertex.
bool decode_model_vertices(psprecomp::GuestMemory &memory, const GeRegisters &regs, const VertexLayout &layout,
                           std::uint32_t vertex_address, std::uint32_t first, std::uint32_t count, ModelVertex *out);
// The same vertices written straight into a renderer's packed layout: float
// position[3], normal[3], UV[2], RGBA8 colour, float weights[8]. `stride` is
// kPackedWeightOffset (no weights) or kPackedVertexBytes. Each attribute is
// converted in its own loop with its format chosen once. False as above.
inline constexpr std::uint32_t kPackedColorOffset = 32, kPackedWeightOffset = 36, kPackedVertexBytes = 68;
bool decode_packed_vertices(psprecomp::GuestMemory &memory, const GeRegisters &regs, const VertexLayout &layout,
                            std::uint32_t vertex_address, std::uint32_t first, std::uint32_t count, std::uint8_t *out,
                            std::uint32_t stride);
// i-th index of an indexed draw (i itself when VTYPE has no index buffer).
[[nodiscard]] std::uint32_t vertex_index(psprecomp::GuestMemory &memory, const VertexLayout &layout,
                                         std::uint32_t index_address, std::uint32_t i);
// Bone-weighted position and normal (the model ones when VTYPE has no weights).
void skin_vertex(const GeRegisters &regs, const VertexLayout &layout, const ModelVertex &v, float pos[3], float normal[3]);

// GE lighting parameters of a draw (LIGHTING_ENABLE 0x17 .. light colours 0x9A).
struct LightingSetup {
    struct Light {
        bool enabled{};
        std::uint32_t kind{};       // 0 directional, 1 point, 2 spot
        std::uint32_t components{}; // 0 diffuse, 1 diffuse + specular, 2 powered diffuse
        float position[3]{}, direction[3]{}, attenuation[3]{};
        float spot_exponent{}, spot_cutoff{};
        std::array<float, 4> ambient{}, diffuse{}, specular{};
    };
    bool enabled{};
    bool vertex_ambient{}, vertex_diffuse{}, vertex_specular{}, reverse_normals{};
    std::array<float, 4> emissive{}, material_ambient{}, material_diffuse{}, material_specular{}, scene_ambient{};
    float specular_power{};
    std::array<Light, 4> lights{};
};
[[nodiscard]] LightingSetup lighting_setup(const GeRegisters &regs, const VertexLayout &layout);
// Lit colour of a vertex from its world-space position and normal.
[[nodiscard]] Rgba light_vertex(const LightingSetup &s, const float pos[3], const float normal[3], const Rgba &vertex_color);

// Decodes `count` vertices (indexed when VTYPE says so), skins, lights and
// maps them to screen space. `out` is resized to `count`.
void decode_screen_vertices(psprecomp::GuestMemory &memory, const GeRegisters &regs, std::uint32_t count,
                            std::uint32_t vertex_address, std::uint32_t index_address, std::vector<ScreenVertex> &out);

// Level-0 texel (x, y) after CLUT lookup; {0,0,0,0} outside guest memory,
// magenta for DXT (not observed in P3P).
[[nodiscard]] Rgba fetch_texel(psprecomp::GuestMemory &memory, const GeRegisters &regs, const TextureInfo &t,
                               std::int32_t x, std::int32_t y);

// Whole level-0 texture, row-major from the top row, one RGBA texel per
// uint32 (r in the low byte); identical to fetch_texel for every texel.
void decode_texture(psprecomp::GuestMemory &memory, const GeRegisters &regs, const TextureInfo &t,
                    std::vector<std::uint32_t> &out);

// 64-bit content hash of the texture bytes plus, for CLUT formats, the
// palette entries it can reach. Used to detect texture changes.
[[nodiscard]] std::uint64_t texture_hash(psprecomp::GuestMemory &memory, const GeRegisters &regs, const TextureInfo &t);

// PICA200 texture storage (the New 3DS backend maps these to GPU_TEXCOLOR):
// 8x8 tiles row-major, Morton order inside a tile, PSP row y stored as surface
// row height - 1 - y. Kept here so the backend and host tests share one copy.
enum class PicaTexel : std::uint8_t { Rgba8, Rgb565, Rgba5551, Rgba4 };

// RGBA (r in the low byte) -> PICA RGBA8 texel.
[[nodiscard]] inline std::uint32_t pica_rgba8(std::uint32_t c) noexcept {
    return ((c & 0xFFu) << 24) | (((c >> 8) & 0xFFu) << 16) | (((c >> 16) & 0xFFu) << 8) | (c >> 24);
}
// RGBA (r in the low byte) -> 16-bit PICA texel (truncating, as the GPU path always did).
[[nodiscard]] inline std::uint16_t pica_16(std::uint32_t c, PicaTexel f) noexcept {
    const std::uint32_t r = c & 0xFFu, g = (c >> 8) & 0xFFu, b = (c >> 16) & 0xFFu, a = c >> 24;
    switch (f) {
    case PicaTexel::Rgb565: return static_cast<std::uint16_t>(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
    case PicaTexel::Rgba5551: return static_cast<std::uint16_t>(((r >> 3) << 11) | ((g >> 3) << 6) | ((b >> 3) << 1) | (a >> 7));
    default: return static_cast<std::uint16_t>(((r >> 4) << 12) | ((g >> 4) << 8) | ((b >> 4) << 4) | (a >> 4));
    }
}
// Offset of texel (x, row) in a PICA tiled surface `w` texels wide.
[[nodiscard]] inline std::uint32_t pica_tiled_index(std::uint32_t x, std::uint32_t row, std::uint32_t w) noexcept {
    const std::uint32_t m = (x & 1u) | ((row & 1u) << 1) | ((x & 2u) << 1) | ((row & 2u) << 2) | ((x & 4u) << 2) | ((row & 4u) << 3);
    return ((row >> 3) * (w >> 3) + (x >> 3)) * 64u + m;
}

// CLUT4/CLUT8 texture (swizzled or linear) of t.width x t.height texels, both
// multiples of 8, straight into a PICA surface of the same size: the palette is
// converted to `f` once, then each 8-texel source run is written into its tile.
// The result equals decode_texture followed by pica_tiled_index /
// pica_rgba8 / pica_16 per texel (tests/test_ge_geometry.cpp). Returns false,
// writing nothing, for any other texture (the caller uses the general path).
[[nodiscard]] bool convert_clut_to_pica(psprecomp::GuestMemory &memory, const GeRegisters &regs, const TextureInfo &t,
                                        PicaTexel f, void *dst);

} // namespace p3p3ds::ge
