#pragma once
// SPDX-License-Identifier: GPL-3.0-or-later
// Bounds checks for the named CPKs consumed by ULUS-10512. See also
// tools/cpk/src/cpk.rs. No payload reads, extraction or guest pointers here.
#include "p3p3ds/vfs.hpp"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <string_view>

namespace p3p3ds::profile::mods::cpk {
using Byte = std::uint8_t;
using Size = std::uint64_t;

inline Size be(const Byte *p, unsigned width = 4) {
    Size n = 0;
    while (width--) n = (n << 8) | *p++;
    return n;
}

struct Field {
    const Byte *value{};
    unsigned stride{};
    unsigned width{};
    Size at(Size row = 0) const { return value ? be(value + row * stride, width) : 0; }
};

struct Table {
    Field toc, toc_size, content, content_size, files, offset, packed, extracted, name;
    Size rows{};

    bool parse(Byte *chunk, Size available, const char *magic) {
        if (available < 48 || std::memcmp(chunk, magic, 4)) return false;
        Size length = 0;
        for (int i = 15; i >= 8; --i) length = (length << 8) | chunk[i];
        if (length < 32 || length > available - 16) return false;
        Byte *p = chunk + 16;
        const bool masked = std::memcmp(p, "@UTF", 4) != 0;
        if (chunk[4] != (masked ? 0 : 0xff)) return false;
        if (masked) {
            Byte key = 0x5f;
            for (Size i = 0; i < length; ++i) {
                p[i] ^= key;
                key = static_cast<Byte>(key * 0x15);
            }
        }
        const Size end = 8 + be(p + 4);
        const Size start = 8 + be(p + 10, 2);
        const Size strings = 8 + be(p + 12), data = 8 + be(p + 16);
        const auto columns = be(p + 24, 2);
        const auto stride = static_cast<unsigned>(be(p + 26, 2));
        rows = be(p + 28);
        if (std::memcmp(p, "@UTF", 4) || start < 32 || start > strings || strings >= data ||
            data > end || end > length || !stride || !rows || rows > (strings - start) / stride ||
            columns > 128 || p[data - 1] || be(p + 20) >= data - strings) return false;

        Size cursor = 32, used = 0;
        for (Size i = 0; i < columns; ++i) {
            if (start - cursor < 5) return false;
            const unsigned flags = p[cursor], type = flags & 15, storage = flags & 0xf0;
            const Size key = be(p + cursor + 1);
            cursor += 5;
            constexpr unsigned widths[] = {1,1,2,2,4,4,8,8,4,8,4,8};
            if (key >= data - strings || type >= std::size(widths)) return false;
            const auto *label = reinterpret_cast<const char *>(p + strings + key);
            if (!std::memchr(label, 0, std::min<Size>(128, data - strings - key))) return false;
            const std::string_view column(label);
            const unsigned width = widths[type];
            Field f{nullptr, 0, width};
            if (storage == 0x30) {
                if (width > start - cursor) return false;
                f.value = p + cursor;
                cursor += width;
            } else if (storage == 0x50) {
                if (width > stride - used) return false;
                f = {p + start + used, stride, width};
                used += width;
            } else if (storage != 0x10) return false;

            // Every string index has a terminator by the end of the pool.
            if (type == 10 || type == 11) {
                for (Size r = 0; r < (f.stride ? rows : 1); ++r) {
                    const Size v = f.at(r);
                    if (type == 10 && v >= data - strings) return false;
                    if (type == 11 && (v >> 32) + (v & 0xffffffffu) > end - data) return false;
                }
            }
            auto set = [&](Field &field, unsigned kind) {
                if (field.width || type != kind) return false;
                field = f;
                return true;
            };
            if ((column == "TocOffset" && !set(toc, 6)) ||
                (column == "TocSize" && !set(toc_size, 6)) ||
                (column == "ContentOffset" && !set(content, 6)) ||
                (column == "ContentSize" && !set(content_size, 6)) ||
                (column == "Files" && !set(files, 4)) ||
                (column == "FileOffset" && !set(offset, 6)) ||
                (column == "FileSize" && !set(packed, magic[0] == 'T' ? 4 : 6)) ||
                (column == "ExtractSize" && !set(extracted, 4)) ||
                (column == "FileName" && !set(name, 10)) ||
                (column == "DirName" && type != 10)) return false;
        }
        return used == stride;
    }
};

// Reuse the prospective guest work area as scratch before the binder runs.
// All on-disk arithmetic stays wide until the index fits the remaining arena.
inline unsigned work_bytes(const vfs::Source &file, Byte *scratch, unsigned capacity) {
    constexpr unsigned sector = 2048;
    const Size size = file.size();
    Table head;
    if (!scratch || capacity < sector || size < sector || size > UINT32_MAX ||
        file.read(0, scratch, sector) != sector || !head.parse(scratch, sector, "CPK ") ||
        head.rows != 1) return 0;
    const Size toc = head.toc.at(), bytes = head.toc_size.at(), start = head.content.at();
    const Size count = head.files.at(), content = head.content_size.at();
    if (toc < sector || toc > size || bytes < 48 || bytes > size - toc ||
        start < sector || start >= size || content > size - start || !count) return 0;
    const Size limit = toc > start ? toc : size;
    if ((toc <= start && bytes > start - toc) || content > limit - start) return 0;
    // Original umd0 asks for 0x398e1 bytes for a 234464-byte TOC.
    const Size work = (bytes + 4096 + 63) & ~Size{63};
    if (work > capacity) return 0;
    Table index;
    if (file.read(toc, scratch, bytes) != bytes || !index.parse(scratch, bytes, "TOC ") ||
        index.rows != count || !index.name.value || !index.offset.value ||
        !index.packed.value || !index.extracted.value) return 0;
    const Size base = std::min(toc, start);
    const Size end = content ? start + content : limit;
    for (Size i = 0; i < count; ++i) {
        const Size off = index.offset.at(i);
        if (off < start - base || off > end - base || index.packed.at(i) > end - base - off ||
            index.packed.at(i) > INT32_MAX || index.extracted.at(i) > INT32_MAX) return 0;
    }
    return static_cast<unsigned>(work);
}
} // namespace p3p3ds::profile::mods::cpk
