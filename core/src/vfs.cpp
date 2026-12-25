#include "p3p3ds/vfs.hpp"

#include "p3p3ds/profile.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <new>
#include <stdexcept>

namespace p3p3ds::vfs {
struct IsoCache {
    static constexpr std::size_t kCacheBytes = 64u * 1024u;
    static constexpr std::size_t kRecentReadMax = 256u * 1024u;
    struct RecentRead {
        std::unique_ptr<std::uint8_t[]> bytes;
        std::uint64_t pos{};
        std::size_t len{};
    };
    std::vector<std::uint8_t> buf;
    std::uint64_t pos{0};
    std::size_t len{0};
    std::uint64_t stream_pos{~0ull};
    // Demand-read blocks, newest first. Keep large reloads across the smaller
    // read-ahead and streaming requests without growing past 1.25 MiB.
    std::array<RecentRead, 5> recent_reads;
    IsoCache() : buf(kCacheBytes) {}
};

namespace {
constexpr std::uint32_t kSector = 2048u;

std::string upper(std::string_view text) {
    std::string out(text);
    for (auto &c : out) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return out;
}

std::uint32_t le32(const std::uint8_t *p) {
    return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8u) |
           (static_cast<std::uint32_t>(p[2]) << 16u) | (static_cast<std::uint32_t>(p[3]) << 24u);
}

class IsoSource final : public Source {
public:
    IsoSource(std::shared_ptr<std::ifstream> stream, std::shared_ptr<std::mutex> lock,
              std::shared_ptr<IsoCache> cache, std::uint64_t offset, std::uint64_t size)
        : stream_(std::move(stream)), lock_(std::move(lock)), cache_(std::move(cache)), offset_(offset), size_(size) {}
    [[nodiscard]] std::uint64_t size() const override { return size_; }
    std::size_t read(std::uint64_t offset, void *destination, std::size_t length) const override {
        if (offset >= size_ || length == 0u) return 0u;
        length = static_cast<std::size_t>(std::min<std::uint64_t>(length, size_ - offset));
        const ProfileScope timer(host_profile().io_ns, host_profile().io_calls);
        if (host_profile().enabled && !on_host_worker_thread()) host_profile().io_bytes += length;
        std::lock_guard guard(*lock_);

        std::uint64_t abs_pos = offset_ + offset;
        auto *dst = static_cast<std::uint8_t *>(destination);
        std::size_t remaining = length;
        std::size_t total = 0u;

        if (cache_ != nullptr && cache_->len != 0u &&
            abs_pos >= cache_->pos && abs_pos < cache_->pos + cache_->len) {
            const std::size_t off = static_cast<std::size_t>(abs_pos - cache_->pos);
            const std::size_t avail = cache_->len - off;
            const std::size_t copy = std::min(remaining, avail);
            std::memcpy(dst, cache_->buf.data() + off, copy);
            dst += copy;
            abs_pos += copy;
            remaining -= copy;
            total += copy;
            if (remaining == 0u) return total;
        }

        auto read_stream = [&](std::uint64_t at, std::uint8_t *out, std::size_t want) -> std::size_t {
            if (cache_ == nullptr || cache_->stream_pos != at) {
                stream_->clear();
                stream_->seekg(static_cast<std::streamoff>(at));
            } else if (stream_->eof() || stream_->fail()) {
                stream_->clear();
            }
            stream_->read(reinterpret_cast<char *>(out), static_cast<std::streamsize>(want));
            const auto got = static_cast<std::size_t>(stream_->gcount());
            if (cache_ != nullptr) {
                cache_->stream_pos = (stream_->good() || stream_->eof()) ? (at + got) : ~0ull;
            }
            return got;
        };

        if (cache_ != nullptr && remaining <= IsoCache::kCacheBytes / 2u) {
            const std::size_t got = read_stream(abs_pos, cache_->buf.data(), IsoCache::kCacheBytes);
            cache_->pos = abs_pos;
            cache_->len = got;
            const std::size_t copy = std::min(remaining, got);
            if (copy != 0u) std::memcpy(dst, cache_->buf.data(), copy);
            total += copy;
            return total;
        }

        if (cache_ == nullptr || remaining <= IsoCache::kCacheBytes || remaining > IsoCache::kRecentReadMax)
            return total + read_stream(abs_pos, dst, remaining);

        auto &recent = cache_->recent_reads;
        const auto hit = std::find_if(recent.begin(), recent.end(), [&](const IsoCache::RecentRead &entry) {
            return entry.pos == abs_pos && entry.len == remaining;
        });
        if (hit != recent.end()) {
            std::memcpy(dst, hit->bytes.get(), remaining);
            std::rotate(recent.begin(), hit, hit + 1);
            return total + remaining;
        }

        const auto got = read_stream(abs_pos, dst, remaining);
        if (got == remaining) {
            auto &entry = recent.back();
            if (!entry.bytes) entry.bytes.reset(new (std::nothrow) std::uint8_t[IsoCache::kRecentReadMax]);
            if (entry.bytes) {
                std::memcpy(entry.bytes.get(), dst, got);
                entry.pos = abs_pos;
                entry.len = got;
                std::rotate(recent.begin(), recent.end() - 1, recent.end());
            }
        }
        return total + got;
    }

private:
    std::shared_ptr<std::ifstream> stream_;
    std::shared_ptr<std::mutex> lock_;
    std::shared_ptr<IsoCache> cache_;
    std::uint64_t offset_, size_;
};

class HostSource final : public Source {
public:
    explicit HostSource(const std::filesystem::path &path)
        : stream_(path, std::ios::binary), size_(std::filesystem::file_size(path)) {}
    [[nodiscard]] std::uint64_t size() const override { return size_; }
    std::size_t read(std::uint64_t offset, void *destination, std::size_t length) const override {
        if (offset >= size_) return 0u;
        length = static_cast<std::size_t>(std::min<std::uint64_t>(length, size_ - offset));
        const ProfileScope timer(host_profile().io_ns, host_profile().io_calls);
        if (host_profile().enabled && !on_host_worker_thread()) host_profile().io_bytes += length;
        std::lock_guard guard(lock_);
        stream_.clear();
        stream_.seekg(static_cast<std::streamoff>(offset));
        stream_.read(static_cast<char *>(destination), static_cast<std::streamsize>(length));
        return static_cast<std::size_t>(stream_.gcount());
    }

private:
    mutable std::ifstream stream_;
    mutable std::mutex lock_;
    std::uint64_t size_;
};
} // namespace

std::optional<std::string> normalize(std::string_view path) {
    std::vector<std::string> parts;
    std::string current;
    auto flush = [&]() -> bool {
        if (current.empty() || current == ".") { current.clear(); return true; }
        if (current == "..") {
            if (parts.empty()) return false;
            parts.pop_back();
        } else {
            parts.push_back(current);
        }
        current.clear();
        return true;
    };
    for (const char c : path) {
        if (c == '/' || c == '\\') { if (!flush()) return std::nullopt; }
        else current += c;
    }
    if (!flush()) return std::nullopt;
    std::string out;
    for (const auto &part : parts) { if (!out.empty()) out += '/'; out += part; }
    return out;
}

std::size_t MemorySource::read(std::uint64_t offset, void *destination, std::size_t length) const {
    if (offset >= bytes_.size()) return 0u;
    length = static_cast<std::size_t>(std::min<std::uint64_t>(length, bytes_.size() - offset));
    std::memcpy(destination, bytes_.data() + offset, length);
    return length;
}

// ---------------------------------------------------------------------------
// ISO9660: primary volume descriptor at sector 16, root record at byte 156;
// directory records: +2 extent LBA, +10 data length, +25 flags (bit 1 dir),
// +32 name length, +33 name (";1" version suffix stripped).
// ---------------------------------------------------------------------------

IsoFileSystem::IsoFileSystem(std::filesystem::path image)
    : stream_(std::make_shared<std::ifstream>(image, std::ios::binary)), lock_(std::make_shared<std::mutex>()),
      cache_(std::make_shared<IsoCache>()) {
    if (!*stream_) throw std::runtime_error("cannot open UMD image: " + image.string());
    stream_->seekg(0, std::ios::end);
    image_size_ = static_cast<std::uint64_t>(std::max<std::streamoff>(stream_->tellg(), 0));
    std::uint8_t pvd[kSector];
    stream_->seekg(16 * kSector);
    stream_->read(reinterpret_cast<char *>(pvd), kSector);
    if (stream_->gcount() != kSector || std::memcmp(pvd + 1, "CD001", 5) != 0)
        throw std::runtime_error("not an ISO9660 image: " + image.string());
    const std::uint8_t *root = pvd + 156;
    nodes_[""] = Node{"", true, le32(root + 2), le32(root + 10), {}};
    load_directory("", le32(root + 2), le32(root + 10), 0);
}

void IsoFileSystem::load_directory(const std::string &key, std::uint32_t lba, std::uint32_t size, int depth) {
    if (depth > 32 || !loaded_directories_.insert(lba).second) return;
    // Checked before the buffer is allocated: the size comes from the image.
    if (static_cast<std::uint64_t>(lba) * kSector + size > image_size_)
        throw std::runtime_error("damaged ISO9660 image: directory /" + key + " lies outside it");
    std::vector<std::uint8_t> data(size);
    stream_->clear();
    stream_->seekg(static_cast<std::streamoff>(lba) * kSector);
    stream_->read(reinterpret_cast<char *>(data.data()), static_cast<std::streamsize>(size));
    if (stream_->gcount() != static_cast<std::streamsize>(size))
        throw std::runtime_error("cannot read directory /" + key + " of the UMD image");
    std::uint32_t offset = 0;
    while (offset < data.size()) {
        const std::uint8_t length = data[offset];
        if (length == 0u) { offset = (offset / kSector + 1u) * kSector; continue; }
        if (offset + length > data.size() || length < 34u) break;
        const std::uint8_t *record = data.data() + offset;
        offset += length;
        const std::uint8_t name_length = record[32];
        if (33u + name_length > length) break; // the name must lie inside its record
        if (name_length == 1u && (record[33] == 0u || record[33] == 1u)) continue;
        std::string name(reinterpret_cast<const char *>(record + 33), name_length);
        if (auto semicolon = name.find(';'); semicolon != std::string::npos) name.resize(semicolon);
        const bool directory = (record[25] & 2u) != 0u;
        const std::string child = key.empty() ? upper(name) : key + "/" + upper(name);
        nodes_[key].children.push_back(child);
        nodes_[child] = Node{name, directory, le32(record + 2), le32(record + 10), {}};
        if (directory) load_directory(child, le32(record + 2), le32(record + 10), depth + 1);
        else ++files_;
    }
}

std::shared_ptr<const Source> IsoFileSystem::open(std::string_view path) const {
    const auto it = nodes_.find(upper(path));
    if (it == nodes_.end() || it->second.directory) return nullptr;
    return std::make_shared<IsoSource>(stream_, lock_, cache_, static_cast<std::uint64_t>(it->second.lba) * kSector, it->second.size);
}

std::optional<Entry> IsoFileSystem::stat(std::string_view path) const {
    const auto it = nodes_.find(upper(path));
    if (it == nodes_.end()) return std::nullopt;
    return Entry{it->second.name, it->second.directory, it->second.directory ? 0u : it->second.size};
}

std::optional<std::vector<Entry>> IsoFileSystem::list(std::string_view path) const {
    const auto it = nodes_.find(upper(path));
    if (it == nodes_.end() || !it->second.directory) return std::nullopt;
    std::vector<Entry> entries;
    for (const auto &child : it->second.children) {
        const auto &node = nodes_.at(child);
        entries.push_back(Entry{node.name, node.directory, node.directory ? 0u : node.size});
    }
    return entries;
}

// ---------------------------------------------------------------------------
// Host directory
// ---------------------------------------------------------------------------

HostFileSystem::HostFileSystem(std::filesystem::path root, bool fixed_contents)
    : root_(std::move(root)), fixed_contents_(fixed_contents) {}

std::shared_ptr<const HostFileSystem::Listing> HostFileSystem::listing(const std::string &key, const std::filesystem::path &directory) const {
    std::lock_guard guard(cache_lock_);
    if (const auto it = listings_.find(key); it != listings_.end()) return it->second;
    std::shared_ptr<Listing> result;
    std::error_code ec;
    std::filesystem::directory_iterator it(directory, ec);
    if (!ec) {
        result = std::make_shared<Listing>();
        // Names and kinds only: sizes are read for the entries actually found.
        for (; it != std::filesystem::directory_iterator(); it.increment(ec)) {
            if (ec) break;
            std::error_code kind_ec;
            const auto name = it->path().filename().string();
            (*result)[upper(name)] = Listed{name, it->is_directory(kind_ec)};
        }
    }
    listings_[key] = result;
    return result;
}

std::optional<std::pair<std::filesystem::path, bool>> HostFileSystem::resolve_cached(std::string_view path) const {
    const auto clean = normalize(path);
    if (!clean) return std::nullopt;
    std::filesystem::path current = root_;
    std::string key;
    if (!listing(key, current)) return std::nullopt; // the root itself is missing
    bool directory = true;
    std::size_t start = 0;
    while (start < clean->size()) {
        if (!directory) return std::nullopt;
        const auto end = clean->find('/', start);
        const auto part = upper(clean->substr(start, end == std::string::npos ? std::string::npos : end - start));
        const auto dir = listing(key, current);
        if (!dir) return std::nullopt;
        const auto found = dir->find(part);
        if (found == dir->end()) return std::nullopt;
        current /= found->second.name;
        directory = found->second.directory;
        key = key.empty() ? part : key + "/" + part;
        if (end == std::string::npos) break;
        start = end + 1;
    }
    return std::pair{current, directory};
}

std::optional<std::filesystem::path> HostFileSystem::resolve(std::string_view path) const {
    if (fixed_contents_) {
        const auto cached = resolve_cached(path);
        if (!cached) return std::nullopt;
        return cached->first;
    }
    const auto clean = normalize(path);
    if (!clean) return std::nullopt;
    // Case-insensitive component match, as on the PSP.
    std::filesystem::path current = root_;
    std::size_t start = 0;
    while (start < clean->size()) {
        const auto end = clean->find('/', start);
        const auto part = clean->substr(start, end == std::string::npos ? std::string::npos : end - start);
        std::error_code ec;
        if (std::filesystem::exists(current / part, ec)) {
            current /= part;
        } else {
            bool found = false;
            if (std::filesystem::is_directory(current, ec)) {
                for (const auto &entry : std::filesystem::directory_iterator(current, ec)) {
                    if (upper(entry.path().filename().string()) == upper(part)) { current = entry.path(); found = true; break; }
                }
            }
            if (!found) return std::nullopt;
        }
        if (end == std::string::npos) break;
        start = end + 1;
    }
    return current;
}

std::shared_ptr<const Source> HostFileSystem::open(std::string_view path) const {
    const auto resolved = resolve(path);
    std::error_code ec;
    if (!resolved || !std::filesystem::is_regular_file(*resolved, ec)) return nullptr;
    return std::make_shared<HostSource>(*resolved);
}

std::optional<Entry> HostFileSystem::stat(std::string_view path) const {
    std::error_code ec;
    if (fixed_contents_) {
        const auto cached = resolve_cached(path);
        if (!cached) return std::nullopt;
        const auto &[host, directory] = *cached;
        return Entry{host.filename().string(), directory, directory ? 0u : std::filesystem::file_size(host, ec)};
    }
    const auto resolved = resolve(path);
    if (!resolved || !std::filesystem::exists(*resolved, ec)) return std::nullopt;
    const bool directory = std::filesystem::is_directory(*resolved, ec);
    return Entry{resolved->filename().string(), directory, directory ? 0u : std::filesystem::file_size(*resolved, ec)};
}

std::optional<std::vector<Entry>> HostFileSystem::list(std::string_view path) const {
    const auto resolved = resolve(path);
    std::error_code ec;
    if (!resolved || !std::filesystem::is_directory(*resolved, ec)) return std::nullopt;
    std::vector<Entry> entries;
    for (const auto &entry : std::filesystem::directory_iterator(*resolved, ec)) {
        const bool directory = entry.is_directory(ec);
        entries.push_back(Entry{entry.path().filename().string(), directory, directory ? 0u : entry.file_size(ec)});
    }
    std::sort(entries.begin(), entries.end(), [](const Entry &a, const Entry &b) { return a.name < b.name; });
    return entries;
}

} // namespace p3p3ds::vfs
