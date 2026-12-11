#pragma once
#include "p3p_native_record_scan.hpp"

#include <algorithm>
#include <array>
#include <string_view>

namespace psprecomp {

// FUN_08abc138 counts and finds the Nth matching child on each iteration.
// Its only memory write is strcpy to sp+354. Stage those writes while walking
// the children once, preserving the tail left by earlier, longer names.
template<unsigned Tag>
inline void scan_model_names(Runtime &rt, AllegrexContext &ctx) {
    static_assert(Tag == 4 || Tag == 5);
    constexpr std::string_view prefix = Tag == 4 ? "kabe_" : "atari_0";
    auto &r = ctx.gpr;
    if (rt.frontier_diagnostics || r[17] != 0 || r[19] != prefix[0] ||
        r[21] != prefix[1] || r[22] != (Tag == 4 ? 'b' : 'r') ||
        r[23] != (Tag == 4 ? 'e' : 'i') || r[30] != '_') return;

    constexpr auto limit = GuestMemory::canonical(~0u) + 1u;
    std::array<std::uint8_t, 64> staged;
    const auto base = GuestMemory::canonical(r[18]);
    const auto output = r[29] + 354u;
    const auto dest = GuestMemory::canonical(output);
    // The unaligned strcpy path leaves r9 untouched and r8 pointing at dest.
    if (base < GuestMemory::kPhysicalBase || base > limit - 12u ||
        dest < GuestMemory::kPhysicalBase || dest > limit - staged.size() || !(dest & 3u)) return;
    auto &mem = rt.memory();
    const auto *header = mem.raw_pointer(base, 12);
    if (!header || (header[1] & 0x80u)) return;
    const auto size = p3p_record_scan::read_stride(header + 4);
    auto offset = p3p_record_scan::read_stride(header + 8);
    if (offset < 12 || offset >= size || size > limit - base ||
        (base < dest + staged.size() && dest < base + size)) return;
    auto *out = mem.raw_pointer(dest, staged.size());
    const auto *bytes = mem.raw_pointer(base, size);
    if (!out || !bytes) return;

    std::size_t written = 0;
    unsigned count = 0, hits = 0;
    while (offset < size) {
        if (size - offset < 8) return;
        const auto *record = bytes + offset;
        const auto stride = p3p_record_scan::read_stride(record + 4);
        if (stride < 8 || stride > size - offset) return;
        if (p3p_record_scan::read_tag(record) == Tag) {
            if (stride <= 16 || (record[1] & 0x80u) || count == 32767) return;
            const auto *name = record + 16;
            const auto available = std::min<std::size_t>(staged.size(), stride - 16);
            const auto *end = static_cast<const std::uint8_t *>(std::memchr(name, 0, available));
            if (!end) return;
            const auto length = static_cast<std::size_t>(end - name);
            std::memcpy(staged.data(), name, length + 1);
            written = std::max(written, length + 1);
            if (length >= prefix.size() && std::memcmp(name, prefix.data(), prefix.size()) == 0) ++hits;
            ++count;
        }
        offset += stride;
    }
    if (!count) return;
    std::memcpy(out, staged.data(), written);
    r[17] = count;
    if (hits) r[20] = static_cast<std::int16_t>(r[20] + hits);
    r[8] = output;
    // The original final count and exit branch restore all other live GPRs.
}
} // namespace psprecomp
