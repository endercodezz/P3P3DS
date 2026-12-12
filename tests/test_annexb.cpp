// platform/3ds/annexb.hpp (#198), the NAL splitter and luma checksum of the
// mvd:STD probe, on the PC: start codes of 3 and 4 bytes, zero bytes inside and
// after NAL units, a buffer without start codes, and adler32 seeded with 0 as
// FFmpeg's framecrc (zlib.adler32(b"Wikipedia", 0) == 0x11dd0397).
#include "annexb.hpp"

#include <cstdio>
#include <initializer_list>
#include <random>
#include <string>
#include <vector>

using Bytes = std::vector<std::uint8_t>;

namespace {
int failures = 0;
void check(bool ok, const char *what) {
    if (!ok) { std::printf("FAIL: %s\n", what); ++failures; }
}

std::vector<Bytes> split(const Bytes &stream) {
    std::vector<Bytes> out;
    p3p3ds::annexb::for_each_nal(stream.data(), stream.size(), [&](const std::uint8_t *p, std::size_t n) { out.emplace_back(p, p + n); });
    return out;
}

Bytes cat(std::initializer_list<Bytes> parts) {
    Bytes out;
    for (const auto &p : parts) out.insert(out.end(), p.begin(), p.end());
    return out;
}
} // namespace

int main() {
    // An access unit as PsDemuxer hands it out: AUD with a 4-byte start code, SPS and a
    // slice with 3-byte ones, a zero byte inside the slice, trailing zeros.
    const Bytes aud = {0, 0, 1, 9, 0xF0}, sps = {0, 0, 1, 0x67, 0x4D, 0x00, 0x15}, idr = {0, 0, 1, 0x65, 0x88, 0x00, 0x84, 0x21};
    const auto nals = split(cat({{0}, aud, {0}, sps, idr, {0, 0}}));
    check(nals.size() == 3 && nals[0] == aud && nals[1] == sps && nals[2] == idr, "access unit");
    check(split({}).empty() && split({1, 2, 3, 0, 0}).empty(), "no NAL unit");
    check(split({0, 0, 1}) == std::vector<Bytes>{{0, 0, 1}}, "a start code alone");

    std::mt19937 rng(198);
    std::vector<Bytes> want;
    Bytes stream;
    for (int i = 0; i < 300; ++i) {
        Bytes nal = {0, 0, 1, static_cast<std::uint8_t>(i % 2 ? 0x41 : 0x65)};
        for (std::size_t k = 0, size = 1 + rng() % 5000; k < size; ++k) nal.push_back(static_cast<std::uint8_t>(2 + rng() % 250));
        stream.insert(stream.end(), i % 3 ? 1 : 0, std::uint8_t{0});
        stream.insert(stream.end(), nal.begin(), nal.end());
        want.push_back(std::move(nal));
    }
    check(split(stream) == want, "300 NAL units");

    const std::string w = "Wikipedia";
    Bytes even, odd;
    for (char c : w) { even.push_back(static_cast<std::uint8_t>(c)); even.push_back(0xEE); odd.push_back(0xEE); odd.push_back(static_cast<std::uint8_t>(c)); }
    check(p3p3ds::annexb::adler32_every_other(even.data(), even.size(), 0) == 0x11dd0397u, "adler32 of bytes 0, 2, 4...");
    check(p3p3ds::annexb::adler32_every_other(odd.data(), odd.size(), 1) == 0x11dd0397u, "adler32 of bytes 1, 3, 5...");

    if (failures == 0) std::printf("test_annexb: all checks passed\n");
    return failures == 0 ? 0 : 1;
}
