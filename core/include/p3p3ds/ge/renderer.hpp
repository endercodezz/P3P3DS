#pragma once
// GE rendering interface. core/src/hle/ge.cpp executes display lists and calls
// a GeRenderer with the decoded GE register file; backends rasterize.
// SoftwareRenderer is the target-agnostic reference backend: it draws into
// guest EDRAM exactly where the PSP GE would, so CPU readback, render-to-
// texture and display presentation all observe the same pixels.
// Register meanings: PSPSDK psp/pspsdk/src/gu/pspge.h / pspgu.h command list;
// PPSSPP GPU/ge_constants.h was a behavioural cross-check only.
#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace psprecomp { class GuestMemory; }

namespace p3p3ds::ge {

// GE register file + matrices, as written by display-list commands.
struct GeRegisters {
    std::array<std::uint32_t, 256> reg{};
    std::array<float, 12 * 8> bone{};
    std::array<float, 12> world{}, view{}, tgen{};
    std::array<float, 16> proj{};
    std::array<std::uint32_t, 256> clut{}; // 1 KiB CLUT cache (as 32-bit words)
    std::uint32_t clut_words{};
    // Hash of the loaded CLUT words, updated with them (LOADCLUT): texture
    // cache keys use it instead of rehashing the palette on every draw.
    std::uint64_t clut_hash{};
    // Incremented by every command that changes render state (anything but
    // vertex/index address, PRIM and list control; a register or matrix element
    // rewritten with its own value changes nothing): a renderer may reuse what
    // it derived for the previous draw while this is unchanged.
    std::uint64_t state_version{};
    // Registers and matrices written since a GE worker (AsyncRenderer) last
    // received them: one bit per register in reg_dirty; matrix_dirty bit i
    // (0-7) for bone matrix i, then the k*Dirty bits. The command processor
    // marks every write (mark_reg, matrix_dirty); only AsyncRenderer clears
    // them, when it sends them, so they are mutable: it gets const registers.
    static constexpr std::uint32_t kWorldDirty = 1u << 8, kViewDirty = 1u << 9, kProjDirty = 1u << 10, kTgenDirty = 1u << 11;
    mutable std::array<std::uint32_t, 8> reg_dirty{};
    mutable std::uint32_t matrix_dirty{};
    void mark_reg(std::uint32_t index) noexcept { reg_dirty[(index >> 5) & 7u] |= 1u << (index & 31u); }
};

enum class Prim : std::uint32_t { Points = 0, Lines = 1, LineStrip = 2, Triangles = 3, TriangleStrip = 4, TriangleFan = 5, Sprites = 6 };

struct DrawStats {
    std::uint64_t prims{}, vertices{}, triangles{}, sprites{}, pixels{}, clears{}, transfers{};
};

class GeRenderer {
public:
    virtual ~GeRenderer() = default;
    // Draws `count` vertices from `vertex_address` (and `index_address` when
    // the vertex type is indexed). Returns the number of bytes of vertex data
    // consumed so the processor can advance VADDR/IADDR.
    virtual void draw(psprecomp::GuestMemory &memory, const GeRegisters &regs, Prim prim, std::uint32_t count,
                      std::uint32_t vertex_address, std::uint32_t index_address) = 0;
    // Block transfer (TRANSFERSTART) of a rectangle between guest addresses.
    virtual void transfer(psprecomp::GuestMemory &memory, const GeRegisters &regs) = 0;
    // The GE stops reading guest memory for now (list stalled or done, or a
    // finish callback runs guest code next): a backend that defers reading
    // vertices must read them before the CPU can change them.
    virtual void sync() {}
    // The game waits for the GE (sceGeDrawSync / sceGeListSync): a backend
    // that renders on another thread finishes everything queued so far.
    virtual void drain() {}
    [[nodiscard]] virtual const DrawStats &stats() const = 0;
};

// Byte size of one vertex for VTYPE `vtype` and per-component layout.
struct VertexLayout {
    std::uint32_t size{}, weight_offset{}, uv_offset{}, color_offset{}, normal_offset{}, pos_offset{};
    std::uint32_t weights{}, weight_format{}, uv_format{}, color_format{}, normal_format{}, pos_format{}, index_format{};
    std::uint32_t morphs{};
    bool through{};
};
[[nodiscard]] VertexLayout vertex_layout(std::uint32_t vtype);

class TexturePack;

struct ReplacementStats {
    std::uint64_t textured_draws{}, replaced_draws{}, loaded{}, read_errors{};
};

class SoftwareRenderer final : public GeRenderer {
public:
    SoftwareRenderer();
    ~SoftwareRenderer() override;
    void draw(psprecomp::GuestMemory &memory, const GeRegisters &regs, Prim prim, std::uint32_t count,
              std::uint32_t vertex_address, std::uint32_t index_address) override;
    void transfer(psprecomp::GuestMemory &memory, const GeRegisters &regs) override;
    [[nodiscard]] const DrawStats &stats() const override { return stats_; }
    // Texture replacement from a New 3DS pack (texture_pack.hpp); nullptr turns it off.
    void set_texture_pack(std::shared_ptr<const TexturePack> pack);
    [[nodiscard]] ReplacementStats replacement_stats() const;

private:
    struct Replacements;
    DrawStats stats_;
    std::unique_ptr<Replacements> replacements_;
};

// 24-bit GE float argument -> float.
[[nodiscard]] inline float ge_float(std::uint32_t arg) noexcept {
    const std::uint32_t bits = arg << 8;
    float f;
    static_assert(sizeof(f) == sizeof(bits));
    __builtin_memcpy(&f, &bits, sizeof(f));
    return f;
}

} // namespace p3p3ds::ge
