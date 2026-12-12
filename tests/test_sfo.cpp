// PARAM.SFO reader (p3p3ds/sfo.hpp): round trip of what P3P3DS writes, and
// damaged files from outside (#130): a key table without a NUL, values past
// the end and offsets that wrap a 32-bit size_t must never read outside the
// buffer. Each damaged PSF is a view into a larger buffer whose following
// bytes are 'X': a reader that runs past the view returns them.
#include "p3p3ds/sfo.hpp"

#include <cstdint>
#include <iostream>
#include <span>
#include <string>
#include <vector>

namespace {
int failures = 0;
#define CHECK(x) do { if (!(x)) { std::cerr << __LINE__ << ": " << #x << "\n"; ++failures; } } while (0)

using Bytes = std::vector<std::uint8_t>;
namespace sfo = p3p3ds::sfo;

void put32(Bytes &b, std::size_t at, std::uint32_t v) { for (int i = 0; i < 4; ++i) b[at + i] = static_cast<std::uint8_t>(v >> (8 * i)); }
void put16(Bytes &b, std::size_t at, std::uint32_t v) { b[at] = static_cast<std::uint8_t>(v); b[at + 1] = static_cast<std::uint8_t>(v >> 8); }

// One-entry PSF: header, index, then `tail` (key and value tables).
Bytes one_entry(std::uint32_t keys, std::uint32_t values, std::uint16_t key_offset, std::uint32_t size,
                std::uint32_t value_offset, const std::string &tail) {
    Bytes b(36, 0);
    b[1] = 'P'; b[2] = 'S'; b[3] = 'F';
    put32(b, 4, 0x0101);
    put32(b, 8, keys);
    put32(b, 12, values);
    put32(b, 16, 1);
    put16(b, 20, key_offset);
    put16(b, 22, sfo::kFormatString);
    put32(b, 24, size);
    put32(b, 28, size);
    put32(b, 32, value_offset);
    b.insert(b.end(), tail.begin(), tail.end());
    return b;
}

// `psf` followed by guard bytes; returns the view of the PSF alone.
std::span<const std::uint8_t> guarded(Bytes &storage, const Bytes &psf) {
    storage = psf;
    storage.insert(storage.end(), 64, 'X');
    return std::span<const std::uint8_t>(storage.data(), psf.size());
}

bool clean(const std::string &s) { return s.find('X') == std::string::npos; }
} // namespace

int main() {
    // Round trip of a save's PARAM.SFO as savedata.cpp writes it.
    const auto written = sfo::write({{"CATEGORY", "MS"}, {"SAVEDATA_DIRECTORY", "ULUS10512DATA00"}, {"TITLE", "Persona 3 Portable"}},
                                    {{"PARENTAL_LEVEL", 3}});
    const auto entries = sfo::parse(written);
    CHECK(entries.size() == 4u);
    const auto strings = sfo::strings(written);
    CHECK(strings.size() == 3u);
    CHECK(strings.at("CATEGORY") == "MS" && strings.at("SAVEDATA_DIRECTORY") == "ULUS10512DATA00" && strings.at("TITLE") == "Persona 3 Portable");
    const auto level = sfo::find(written, "PARENTAL_LEVEL");
    CHECK(level && level->format == sfo::kFormatInt32 && level->size == 4u && written[level->at] == 3u);
    CHECK(!sfo::find(written, "DISC_ID"));
    // Every entry lies inside the buffer.
    for (const auto &e : entries) CHECK(e.at <= written.size() && e.size <= written.size() - e.at);

    // Binary entries, as a PSP save's PARAM.SFO has (SAVEDATA_PARAMS, SAVEDATA_FILE_LIST).
    {
        const Bytes params = {0x41, 1, 2, 3, 4, 5};
        const auto psf = sfo::write({{"TITLE", "P3P"}}, {}, {{"SAVEDATA_PARAMS", params}});
        const auto e = sfo::find(psf, "SAVEDATA_PARAMS");
        CHECK(e && e->format == sfo::kFormatBinary && e->size == params.size());
        CHECK(e && Bytes(psf.begin() + static_cast<std::ptrdiff_t>(e->at), psf.begin() + static_cast<std::ptrdiff_t>(e->at + e->size)) == params);
        CHECK(sfo::strings(psf).size() == 1u && sfo::strings(psf).at("TITLE") == "P3P");
    }

    Bytes storage;
    // Key table cut off without a NUL: the key ends with the buffer.
    {
        const auto view = guarded(storage, one_entry(36, 36, 0, 0, 0, "TITL"));
        const auto e = sfo::parse(view);
        CHECK(e.size() == 1u && e[0].key == "TITL");
        for (const auto &[k, v] : sfo::strings(view)) CHECK(clean(k) && clean(v));
    }
    // A value that runs past the end is left out.
    {
        const auto view = guarded(storage, one_entry(36, 41, 0, 8, 0, std::string("KEY\0VAL", 7)));
        CHECK(sfo::parse(view).empty());
        CHECK(sfo::strings(view).empty());
    }
    // A value that ends exactly at the end is kept, its text stops at the buffer.
    {
        Bytes psf = one_entry(36, 40, 0, 4, 0, std::string("KEY\0ABCD", 8));
        const auto view = guarded(storage, psf);
        const auto s = sfo::strings(view);
        CHECK(s.size() == 1u && s.count("KEY") && s.at("KEY") == "ABCD");
    }
    // Offsets near 2^32: values + offset and at + size wrap in 32 bits.
    {
        const auto view = guarded(storage, one_entry(36, 0xFFFFFFF0u, 0, 0x20, 0x10, std::string("KEY\0", 4)));
        CHECK(sfo::parse(view).empty());
        const auto view2 = guarded(storage, one_entry(36, 40, 0, 0xFFFFFFF0u, 0, std::string("KEY\0", 4)));
        CHECK(sfo::parse(view2).empty());
        const auto view3 = guarded(storage, one_entry(0xFFFFFFFFu, 36, 2, 0, 0, std::string("KEY\0", 4)));
        CHECK(sfo::parse(view3).empty());
    }
    // An entry count far beyond the index: only whole entries are read.
    {
        Bytes psf = one_entry(36, 40, 0, 0, 0, std::string("KEY\0", 4));
        put32(psf, 16, 0xFFFFFFFFu);
        const auto view = guarded(storage, psf);
        for (const auto &e : sfo::parse(view)) CHECK(clean(e.key) && e.at <= view.size() && e.size <= view.size() - e.at);
    }
    // Not a PSF, or shorter than the header.
    CHECK(sfo::parse(Bytes{0, 'P', 'S', 'X', 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}).empty());
    CHECK(sfo::parse(Bytes{0, 'P', 'S', 'F'}).empty());
    CHECK(sfo::parse({}).empty());

    if (failures == 0) std::cout << "test_sfo: all checks passed\n";
    return failures == 0 ? 0 : 1;
}
