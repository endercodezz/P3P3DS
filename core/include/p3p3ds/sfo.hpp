#pragma once
// PARAM.SFO (PSF) reader and writer, shared by the savedata HLE and the
// P3P3DS Builder (disc identity, save import).
//
// Layout: "\0PSF", version 0x0101, key table offset, data table offset, entry
// count, then 16-byte index entries (key offset u16, format u16: 0x0204 UTF-8
// string / 0x0404 int32 / 0x0004 binary, length u32, max length u32, data offset u32).
//
// The files come from outside (SD card, imported saves, disc images): every
// offset is checked against the buffer without overflow, also where size_t is
// 32 bits (New 3DS). Entries that point outside the buffer are left out.
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace p3p3ds::sfo {

inline constexpr std::uint16_t kFormatBinary = 0x0004;
inline constexpr std::uint16_t kFormatString = 0x0204;
inline constexpr std::uint16_t kFormatInt32 = 0x0404;

struct Entry {
    std::string key;         // up to its NUL, or to the end of the buffer
    std::uint16_t format = 0;
    std::size_t at = 0;      // value bytes: [at, at + size) lies inside the buffer
    std::size_t size = 0;
};

// Entries in file order; empty when the buffer is not a PSF.
std::vector<Entry> parse(std::span<const std::uint8_t> sfo);

// First entry named `key`.
std::optional<Entry> find(std::span<const std::uint8_t> sfo, std::string_view key);

// The value of an entry as text: its bytes up to the first NUL.
std::string text(std::span<const std::uint8_t> sfo, const Entry &entry);

// String entries (format 0x0204) of a PSF, by key.
std::map<std::string, std::string> strings(std::span<const std::uint8_t> sfo);

// A PSF with these entries, sorted by key; strings and binary values (format
// 0x0004, e.g. SAVEDATA_PARAMS) padded to 4 bytes.
std::vector<std::uint8_t> write(const std::map<std::string, std::string> &strings,
                                const std::map<std::string, std::uint32_t> &ints,
                                const std::map<std::string, std::vector<std::uint8_t>> &binaries = {});

} // namespace p3p3ds::sfo
