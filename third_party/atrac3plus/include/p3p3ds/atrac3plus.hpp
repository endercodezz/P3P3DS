// P3P3DS: interface of the ATRAC3plus decoder module (third_party/atrac3plus),
// a C++ port of FFmpeg's decoder by Maxim Poliakovski. LGPL-2.1-or-later: see
// ../../README.md and ../../COPYING.LGPLv2.1.
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>

namespace p3p3ds::atrac3plus {

inline constexpr std::size_t kFrameSamples = 2048;

class Decoder {
public:
    // channels 1-4 or 6-8 (FFmpeg's layouts); block_align is the frame size
    // in bytes. nullptr for anything else.
    static std::unique_ptr<Decoder> create(int channels, int block_align);
    ~Decoder();
    Decoder(const Decoder &) = delete;
    Decoder &operator=(const Decoder &) = delete;

    [[nodiscard]] int channels() const noexcept;

    // Decodes one frame into kFrameSamples interleaved S16 samples per channel
    // (float to S16 as FFmpeg's swresample does: lrintf(x * 32768), clipped).
    // Returns the bytes used, or a negative error code with `out` unchanged;
    // `out` must hold kFrameSamples * channels() samples.
    int decode(std::span<const std::uint8_t> frame, std::span<std::int16_t> out);

    // The decoder's state, defined in src/decoder.cpp.
    struct State;

private:
    explicit Decoder(std::unique_ptr<State> state);
    std::unique_ptr<State> state_;
};

} // namespace p3p3ds::atrac3plus
