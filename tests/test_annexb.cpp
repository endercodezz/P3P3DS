// platform/3ds/annexb.hpp (#198), the Annex B reader and luma checksum of the
// mvd:STD probe, on the PC: start codes of 3 and 4 bytes, trailing zero bytes,
// NAL units across the reader's buffer and larger than it, and adler32 seeded
// with 0 as FFmpeg's framecrc (zlib.adler32(b"Wikipedia", 0) == 0x11dd0397).
#include "annexb.hpp"

#include <cstdio>
#include <filesystem>
#include <random>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using Bytes = std::vector<std::uint8_t>;
using p3p3ds::annexb::NalReader;

namespace {
int failures = 0;
void check(bool ok, const char *what) {
    if (!ok) { std::printf("FAIL: %s\n", what); ++failures; }
}

std::vector<Bytes> read_all(const fs::path &path, const Bytes &content) {
    if (std::FILE *f = std::fopen(path.string().c_str(), "wb")) {
        std::fwrite(content.data(), 1, content.size(), f);
        std::fclose(f);
    }
    std::vector<Bytes> out;
    std::FILE *f = std::fopen(path.string().c_str(), "rb");
    if (!f) return out;
    NalReader reader(f);
    Bytes nal;
    while (reader.next(nal)) out.push_back(nal);
    std::fclose(f);
    return out;
}

Bytes cat(std::initializer_list<Bytes> parts) {
    Bytes out;
    for (const auto &p : parts) out.insert(out.end(), p.begin(), p.end());
    return out;
}
} // namespace

int main() {
    const fs::path dir = fs::temp_directory_path() / "p3p3ds_test_annexb";
    fs::create_directories(dir);

    // 4- and 3-byte start codes, a zero byte inside a NAL unit, trailing zeros.
    const Bytes aud = {0, 0, 1, 9, 0xF0}, sps = {0, 0, 1, 0x67, 0x4D, 0x00, 0x15}, idr = {0, 0, 1, 0x65, 0x88, 0x00, 0x84, 0x21};
    const auto nals = read_all(dir / "small.h264", cat({{0}, aud, {0}, sps, idr, {0, 0}}));
    check(nals.size() == 3 && nals[0] == aud && nals[1] == sps && nals[2] == idr, "small stream");
    check(read_all(dir / "empty.h264", {}).empty() && read_all(dir / "none.h264", {1, 2, 3, 0, 0}).empty(), "no NAL unit");

    // Many NAL units over several buffer refills, and one of 9 MiB (larger than the buffer).
    std::mt19937 rng(198);
    std::vector<Bytes> want;
    Bytes stream;
    for (int i = 0; i < 400; ++i) {
        Bytes nal = {0, 0, 1, static_cast<std::uint8_t>(i % 2 ? 0x41 : 0x65)};
        const std::size_t size = i == 200 ? (9u << 20) : 1 + rng() % 60000;
        for (std::size_t k = 0; k < size; ++k) nal.push_back(static_cast<std::uint8_t>(2 + rng() % 250)); // no 00 00 01 inside
        stream.insert(stream.end(), i % 3 ? 1 : 0, std::uint8_t{0}); // some 4-byte start codes
        stream.insert(stream.end(), nal.begin(), nal.end());
        want.push_back(std::move(nal));
    }
    const auto got = read_all(dir / "large.h264", stream);
    check(got.size() == want.size(), "large stream: count");
    bool same = got.size() == want.size();
    for (std::size_t i = 0; same && i < got.size(); ++i) same = got[i] == want[i];
    check(same, "large stream: every NAL unit");

    const std::string w = "Wikipedia";
    Bytes even, odd;
    for (char c : w) { even.push_back(static_cast<std::uint8_t>(c)); even.push_back(0xEE); odd.push_back(0xEE); odd.push_back(static_cast<std::uint8_t>(c)); }
    check(p3p3ds::annexb::adler32_every_other(even.data(), even.size(), 0) == 0x11dd0397u, "adler32 of bytes 0, 2, 4...");
    check(p3p3ds::annexb::adler32_every_other(odd.data(), odd.size(), 1) == 0x11dd0397u, "adler32 of bytes 1, 3, 5...");

    fs::remove_all(dir);
    if (failures == 0) std::printf("test_annexb: all checks passed\n");
    return failures == 0 ? 0 : 1;
}
