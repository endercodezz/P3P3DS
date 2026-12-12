// PARAM.SFO reader and writer: see sfo.hpp.
#include "p3p3ds/sfo.hpp"

#include <algorithm>
#include <cstring>

namespace p3p3ds::sfo {
namespace {

constexpr std::size_t kHeaderBytes = 20;
constexpr std::size_t kIndexBytes = 16;

std::uint32_t le16(std::span<const std::uint8_t> d, std::size_t o) { return d[o] | (d[o + 1] << 8); }
std::uint32_t le32(std::span<const std::uint8_t> d, std::size_t o) {
    return d[o] | (d[o + 1] << 8) | (d[o + 2] << 16) | (static_cast<std::uint32_t>(d[o + 3]) << 24);
}

// base + offset as a position inside d, in 64 bits so that nothing wraps.
std::optional<std::size_t> position(std::span<const std::uint8_t> d, std::uint32_t base, std::uint32_t offset) {
    const std::uint64_t at = std::uint64_t{base} + offset;
    if (at >= d.size()) return std::nullopt;
    return static_cast<std::size_t>(at);
}

} // namespace

std::vector<Entry> parse(std::span<const std::uint8_t> d) {
    std::vector<Entry> out;
    if (d.size() < kHeaderBytes || std::memcmp(d.data(), "\0PSF", 4) != 0) return out;
    const std::uint32_t keys = le32(d, 8), values = le32(d, 12), count = le32(d, 16);
    const std::size_t indexed = (d.size() - kHeaderBytes) / kIndexBytes;
    const std::size_t n = std::min<std::size_t>(count, indexed);
    out.reserve(n);
    for (std::size_t i = 0; i < n; ++i) {
        const std::size_t e = kHeaderBytes + i * kIndexBytes;
        const auto key_at = position(d, keys, le16(d, e));
        if (!key_at) continue;
        const std::uint32_t size = le32(d, e + 4);
        const std::uint64_t value_at = std::uint64_t{values} + le32(d, e + 12);
        if (value_at > d.size() || size > d.size() - value_at) continue;
        const auto *key = reinterpret_cast<const char *>(d.data() + *key_at);
        Entry entry;
        entry.key.assign(key, strnlen(key, d.size() - *key_at));
        entry.format = static_cast<std::uint16_t>(le16(d, e + 2));
        entry.at = static_cast<std::size_t>(value_at);
        entry.size = size;
        out.push_back(std::move(entry));
    }
    return out;
}

std::optional<Entry> find(std::span<const std::uint8_t> sfo, std::string_view key) {
    for (auto &entry : parse(sfo))
        if (entry.key == key) return std::move(entry);
    return std::nullopt;
}

std::string text(std::span<const std::uint8_t> sfo, const Entry &entry) {
    if (entry.at > sfo.size() || entry.size > sfo.size() - entry.at) return {};
    const auto *s = reinterpret_cast<const char *>(sfo.data() + entry.at);
    return std::string(s, strnlen(s, entry.size));
}

std::map<std::string, std::string> strings(std::span<const std::uint8_t> sfo) {
    std::map<std::string, std::string> out;
    for (const auto &entry : parse(sfo))
        if (entry.format == kFormatString) out[entry.key] = text(sfo, entry);
    return out;
}

std::vector<std::uint8_t> write(const std::map<std::string, std::string> &strings, const std::map<std::string, std::uint32_t> &ints,
                                const std::map<std::string, std::vector<std::uint8_t>> &binaries) {
    enum Kind { String, Int, Binary };
    struct Item { std::string key; Kind kind; std::string s; std::uint32_t v; std::vector<std::uint8_t> b; };
    std::vector<Item> items;
    for (const auto &[k, v] : strings) items.push_back({k, String, v, 0, {}});
    for (const auto &[k, v] : ints) items.push_back({k, Int, {}, v, {}});
    for (const auto &[k, v] : binaries) items.push_back({k, Binary, {}, 0, v});
    std::sort(items.begin(), items.end(), [](const Item &a, const Item &b) { return a.key < b.key; });
    std::vector<std::uint8_t> keys, data, index;
    auto put16 = [](std::vector<std::uint8_t> &b, std::uint32_t v) { b.push_back(v & 0xFF); b.push_back((v >> 8) & 0xFF); };
    auto put32 = [](std::vector<std::uint8_t> &b, std::uint32_t v) { for (int i = 0; i < 4; ++i) b.push_back((v >> (8 * i)) & 0xFF); };
    for (const auto &e : items) {
        put16(index, static_cast<std::uint32_t>(keys.size()));
        keys.insert(keys.end(), e.key.begin(), e.key.end());
        keys.push_back(0);
        const auto data_at = static_cast<std::uint32_t>(data.size());
        if (e.kind == Int) {
            put16(index, kFormatInt32); put32(index, 4); put32(index, 4); put32(index, data_at);
            put32(data, e.v);
        } else if (e.kind == Binary) {
            const auto len = static_cast<std::uint32_t>(e.b.size());
            put16(index, kFormatBinary); put32(index, len); put32(index, len); put32(index, data_at);
            data.insert(data.end(), e.b.begin(), e.b.end());
            data.resize(data_at + ((len + 3u) & ~3u), 0);
        } else {
            const auto len = static_cast<std::uint32_t>(e.s.size() + 1);
            const auto max = (len + 3u) & ~3u;
            put16(index, kFormatString); put32(index, len); put32(index, max); put32(index, data_at);
            data.insert(data.end(), e.s.begin(), e.s.end());
            data.resize(data_at + max, 0);
        }
    }
    while (keys.size() % 4) keys.push_back(0);
    std::vector<std::uint8_t> out = {0, 'P', 'S', 'F'};
    put32(out, 0x0101);
    const auto key_start = static_cast<std::uint32_t>(kHeaderBytes + index.size());
    put32(out, key_start);
    put32(out, key_start + static_cast<std::uint32_t>(keys.size()));
    put32(out, static_cast<std::uint32_t>(items.size()));
    out.insert(out.end(), index.begin(), index.end());
    out.insert(out.end(), keys.begin(), keys.end());
    out.insert(out.end(), data.begin(), data.end());
    return out;
}

} // namespace p3p3ds::sfo
