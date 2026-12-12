// P3P3DS: part of the ATRAC3plus decoder module (third_party/atrac3plus),
// LGPL-2.1-or-later like the rest of this module: see ../README.md
// and ../COPYING.LGPLv2.1. Written for P3P3DS.
//
// MSB-first bit reader with FFmpeg's safe-reader behaviour (the position stops
// 8 bits past the end; the caller pads the buffer with kPadding zero bytes, so
// reads there see zeros), and single-level VLC tables: ATRAC3plus builds every
// table with as many index bits as its longest code (unpack.cpp,
// build_canonical_huff) and reads each code with one lookup.
#pragma once

#include <algorithm>
#include <cstdint>
#include <span>
#include <vector>

namespace p3p3ds::atrac3plus {

inline constexpr std::size_t kPadding = 64;

struct VlcEntry {
    std::int16_t sym{-1}; // -1, length 0: no code starts with these bits
    std::int16_t len{0};
};

struct Vlc {
    int bits{};
    const VlcEntry *table{};
};

// Codes are assigned in list order, each the previous one plus one at the
// previous code's length (FFmpeg's ff_init_vlc_from_lengths); `lengths[i]`
// is the length of the code for `symbols[i]`, 0 skips an entry. The table
// gets 1 << max_length entries appended to `storage`; returns false for a
// length over max_length or more codes than fit.
bool build_vlc(std::vector<VlcEntry> &storage, int max_length, std::span<const std::uint8_t> lengths,
               std::span<const std::uint8_t> symbols);

class BitReader {
public:
    // `data` must be followed by kPadding readable bytes.
    BitReader(const std::uint8_t *data, int bytes)
        : data_(data), size_bits_(bytes * 8), limit_(bytes * 8 + 8) {}

    // Up to 25 bits.
    [[nodiscard]] unsigned peek(int n) const {
        const std::uint8_t *p = data_ + (index_ >> 3);
        const std::uint32_t v = std::uint32_t{p[0]} << 24 | std::uint32_t{p[1]} << 16 | std::uint32_t{p[2]} << 8 | p[3];
        return (v << (index_ & 7)) >> (32 - n);
    }
    void skip(int n) { index_ += std::clamp(n, -index_, limit_ - index_); }
    unsigned bits(int n) {
        const unsigned v = peek(n);
        skip(n);
        return v;
    }
    unsigned bitsz(int n) { return n ? bits(n) : 0u; }
    unsigned bit() { return bits(1); }
    [[nodiscard]] int left() const { return size_bits_ - index_; }
    int vlc(const Vlc &v) {
        const VlcEntry &e = v.table[peek(v.bits)];
        skip(e.len);
        return e.sym;
    }

private:
    const std::uint8_t *data_;
    int index_{0}, size_bits_, limit_;
};

// The low `bits` bits of `val` as a signed number (FFmpeg's sign_extend).
inline int sign_extend(int val, unsigned bits) {
    const unsigned shift = 32 - bits;
    return static_cast<int>(static_cast<unsigned>(val) << shift) >> shift;
}

// floor(log2(v)), 0 for v = 0 (FFmpeg's av_log2).
inline int log2_floor(unsigned v) {
    int n = 0;
    while (v >>= 1) ++n;
    return n;
}

} // namespace p3p3ds::atrac3plus
