#pragma once
// H.264 Annex B helpers of the mvd:STD probe (platform/3ds/mvd_probe.cpp, #198),
// without 3DS dependencies so tests/test_annexb.cpp checks them on the PC.
#include <cstddef>
#include <cstdint>

namespace p3p3ds::annexb {

// Calls fn(pointer, size) for each NAL unit in `data`, from its 3-byte start code
// (00 00 01) up to the zero bytes before the next one, as 3ds-examples/mvd feeds them.
template <typename Fn>
void for_each_nal(const std::uint8_t *data, std::size_t size, Fn &&fn) {
    auto find_start = [&](std::size_t from) {
        for (std::size_t i = from; i + 3 <= size; ++i)
            if (data[i] == 0 && data[i + 1] == 0 && data[i + 2] == 1) return i;
        return size;
    };
    for (std::size_t start = find_start(0); start < size;) {
        const std::size_t next = find_start(start + 3);
        std::size_t stop = next;
        while (stop > start + 3 && data[stop - 1] == 0) --stop;
        fn(data + start, stop - start);
        start = next;
    }
}

// adler32 seeded with 0, as FFmpeg's framecrc (libavformat/framecrcenc.c), over every
// second byte from `first`.
inline std::uint32_t adler32_every_other(const std::uint8_t *data, std::size_t size, std::size_t first) {
    std::uint32_t a = 0, b = 0;
    for (std::size_t i = first; i < size; i += 2) {
        a = (a + data[i]) % 65521u;
        b = (b + a) % 65521u;
    }
    return (b << 16) | a;
}

} // namespace p3p3ds::annexb
