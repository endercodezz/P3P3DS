#pragma once
// ULUS-10512 guest routines replaced by native host code (core/src/hle/native_layla.cpp).
// Every address is the relocated runtime address (load base 0x08804000).
//
// CRI LAYLA decompression (CRILAYLA blobs inside umd0.cpk: field2d maps, NPC
// and background files read on every floor/area change).
//  [VERIFIED] 2026-11-28, Azahar, $ra sampling of the dorm field load (vblank
//  1690-1740): 32 % of samples in the core at kLaylaCore, called only from
//  kLaylaWrapper (goto at 0x08B49454, generated unit 209); the two stalls of
//  175 / 246 ms scale with the decompressed sizes (0.186 / 0.187 ms per KiB).
//  [VERIFIED] the wrapper's only caller is the jal at 0x08B4424C (unit 208,
//  cross-unit chained call), so a runtime override of the wrapper is reached.
#include <cstdint>

namespace p3p3ds::profile::native {

// int64 layla_decompress(void *work, const u8 *src, u32 src_size, ?, u8 *dst, ?, u32 dst_size):
// copies the trailing 256-byte raw header to work+4, decompresses
// src[0, src_size-256) backwards into dst+256, then copies the header to dst.
inline constexpr std::uint32_t kLaylaWrapper = 0x08B493BCu;
inline constexpr std::uint32_t kLaylaWrapperEnd = 0x08B49564u; // first word after it
inline constexpr std::uint32_t kLaylaCore = 0x08B4B2F4u;
inline constexpr std::uint32_t kLaylaCoreEnd = 0x08B4B6BCu;
inline constexpr std::uint32_t kLaylaWrapperResume = 0x08B4945Cu; // $ra the wrapper passes to the core
inline constexpr std::uint32_t kLaylaMaskTable = 0x08C3A190u;    // u32[33]: 0, 1 << (n - 1)
inline constexpr std::uint32_t kLaylaCopyTable = 0x08B957FCu;    // u32[5]: short back-reference copies
inline constexpr std::uint32_t kLaylaCopyTargets[5] = {0x08B4B468u, 0x08B4B494u, 0x08B4B4B4u, 0x08B4B4D4u, 0x08B4B4F4u};
// FNV-1a over the relocated instruction words [kLaylaWrapper, kLaylaWrapperEnd)
// and [kLaylaCore, kLaylaCoreEnd): any other code there (EBOOT patch, other
// release) disables the override. 0: not yet recorded (the override stays off
// and the report shows the hash it found).
// [VERIFIED] 2026-11-28: hash of the relocated ULUS-10512 EBOOT in Azahar
// (report line `native : layla ... 2cfd2197`).
inline constexpr std::uint32_t kLaylaCodeHash = 0x2CFD2197u;

// Tartarus minimap drawn with nearest-neighbour texture sampling (user request,
// 2026-12-02): the shared 2D setup asks for bilinear filtering (sceGuTexFilter(7, 1));
// only the GE commands written by the minimap's draw callback are changed to nearest.
//  [VERIFIED] 2026-12-02, Ghidra: task "minimap parts draw" (FUN_088b0898,
//  ../skeleton/src/smap/y_smap.c) runs FUN_088b07d8 every frame, which queues
//  kMinimapDraw (LAB_088b23fc) on the 2D draw queue. kMinimapDraw calls the
//  shared 2D setup FUN_08b1557c (sceGuTexFilter(7, 1) among others) and draws
//  the minimap background, tiles and icons (Azahar GPU trace on Thebel 2F:
//  CLUT textures 64x64/32x32/64x32 inside the minimap circle).
//  kGuTexFilter = sceGuTexFilter(min, mag): *(ctx->list_current)++ = 0xC6000000 |
//  mag << 8 | min, with ctx = *(u32 *)kGuContext and list_current at ctx + 8.
inline constexpr std::uint32_t kMinimapDraw = 0x088B23FCu;
inline constexpr std::uint32_t kGuContext = 0x08E072F0u;
inline constexpr std::uint32_t kGuListCurrentOffset = 8u;
// Relocated instruction words that must match before the override is used
// (prologue of kMinimapDraw, its jal to the 2D setup, sceGuTexFilter's body).
struct GuestWord { std::uint32_t address, word; };
inline constexpr GuestWord kMinimapGuard[] = {
    {0x088B23FCu, 0x27BDFD50u}, {0x088B2404u, 0x00002021u}, {0x088B2408u, 0x2405006Cu},
    {0x088B240Cu, 0x2406006Cu}, {0x088B2410u, 0x2407000Fu}, {0x088B2418u, 0xAFBF0274u},
    {0x088B24ACu, 0x0E2C555Fu}, {0x08B62398u, 0x3C0A08E0u}, {0x08B6239Cu, 0x8D4772F0u},
    {0x08B623A8u, 0x8CE60008u}, {0x08B623ACu, 0x3C04C600u}, {0x08B623C0u, 0xACE20008u},
};
// Unused guest address used as the return address of kMinimapDraw while it runs
// (next to ThreadManager's sentinels 0x20/0x24/0x2C).
inline constexpr std::uint32_t kMinimapReturnSentinel = 0x00000030u;
// Bit 16 of the rewritten TFLT commands (unused by the PSP GE) marks the minimap's
// draws for the 3DS renderer, which draws them one texel per pixel at 400x240
// (GpuRenderer::set_pixel_exact) instead of scaling them by 400/480 x 240/272.
inline constexpr std::uint32_t kMinimapTfltMarker = 1u << 16;
//  [VERIFIED] 2026-12-02, Azahar GPU trace on Thebel 2F: the
//  background quarters (54x54 texels at 18..126 x 131..239 PSP pixels) and icons
//  are drawn 1:1 on the PSP; room tiles 20 texels -> 14 pixels.
// PSP-pixel bounds a marked draw must lie in, and the corner kept in place.
inline constexpr float kMinimapRect[4] = {12.0f, 125.0f, 132.0f, 245.0f}; // x0, y0, x1, y1
inline constexpr float kMinimapAnchor[2] = {18.0f, 239.0f};               // bottom-left of the circle

} // namespace p3p3ds::profile::native
