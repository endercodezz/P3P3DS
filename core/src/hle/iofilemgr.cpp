// IoFileMgrForUser / StdioForUser over p3p3ds::vfs.
// Contract source: references/uofw/src/kd/iofilemgr/iofilemgr.c (do_open,
// do_read, do_lseek, do_close, do_get_async_stat): one pending async operation
// per descriptor, PollAsync returns 1 while pending, WaitAsync blocks and
// stores the 64-bit result, ASYNC_BUSY / NO_ASYNC_OP otherwise.
#include "p3p3ds/hle/iofilemgr.hpp"

#include "p3p3ds/kernel_state.hpp"
#include "psprecomp/runtime.hpp"

#include <algorithm>
#include <cctype>
#include <iostream>
#include <limits>

namespace p3p3ds::hle {
namespace {
constexpr std::uint32_t kOpenWriteMask = 0x0002u | 0x0100u | 0x0200u | 0x0400u; // WRONLY|APPEND|CREAT|TRUNC
constexpr std::uint32_t kOpenDirectory = 0x0008u;

std::uint32_t u(std::int32_t v) { return static_cast<std::uint32_t>(v); }

std::optional<std::string> guest_path(const psprecomp::GuestMemory &memory, std::uint32_t address) {
    if (address == 0u || !memory.contains(address, 1u)) return std::nullopt;
    std::string path;
    for (std::uint32_t i = 0; i < 1024u && memory.contains(address + i, 1u); ++i) {
        const char c = static_cast<char>(memory.load8(address + i));
        if (c == '\0') return path;
        path += c;
    }
    return std::nullopt;
}

// SceIoStat (PSPSDK pspiofilemgr_stat.h): mode, attr, size(64), 3 x ScePspDateTime, private[6].
void write_stat(psprecomp::GuestMemory &memory, std::uint32_t address, const vfs::Entry &entry) {
    for (std::uint32_t i = 0; i < 88u; i += 4u) memory.store32(address + i, 0u);
    // [INFERRED] mode/attr values: FIO_S_IFDIR 0x1000 / FIO_S_IFREG 0x2000 with
    // 0x16D permissions; FIO_SO_IFDIR 0x10 / FIO_SO_IFREG 0x20.
    memory.store32(address + 0u, (entry.directory ? 0x1000u : 0x2000u) | 0x16Du);
    memory.store32(address + 4u, entry.directory ? 0x10u : 0x20u);
    memory.store32(address + 8u, static_cast<std::uint32_t>(entry.size));
    memory.store32(address + 12u, static_cast<std::uint32_t>(entry.size >> 32u));
}
} // namespace

void IoManager::mount(std::string device, std::shared_ptr<vfs::FileSystem> fs, bool writable) {
    devices_[std::move(device)] = Device{std::move(fs), writable};
}

namespace {
std::string lower(std::string text) {
    for (auto &c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}
} // namespace

void IoManager::alias(const std::string &prefix, std::shared_ptr<vfs::FileSystem> fs, bool writable) {
    const auto colon = prefix.find(':');
    const auto path = vfs::normalize(std::string_view(prefix).substr(colon + 1)).value_or("");
    aliases_[lower(prefix.substr(0, colon + 1) + path)] = Device{std::move(fs), writable};
}

std::optional<IoManager::Resolved> IoManager::resolve(const std::string &psp_path) const {
    const auto colon = psp_path.find(':');
    if (colon == std::string::npos) return std::nullopt;
    const std::string device = lower(psp_path.substr(0, colon + 1));
    const auto path = vfs::normalize(std::string_view(psp_path).substr(colon + 1));
    if (!path) return std::nullopt;
    const std::string key = device + lower(*path);
    const Device *best = nullptr;
    std::size_t best_length = 0;
    for (const auto &[prefix, target] : aliases_) {
        const auto rest = prefix.size() - device.size();
        if (key.starts_with(prefix) && (key.size() == prefix.size() || rest == 0u || key[prefix.size()] == '/') &&
            prefix.size() >= best_length) {
            best = &target;
            best_length = prefix.size();
        }
    }
    if (best != nullptr) {
        const auto skip = best_length - device.size();
        std::string rest = path->size() > skip ? path->substr(skip) : std::string{};
        if (!rest.empty() && rest.front() == '/') rest.erase(0, 1);
        return Resolved{best->fs, rest, best->writable};
    }
    const auto it = devices_.find(device);
    if (it == devices_.end()) return std::nullopt;
    return Resolved{it->second.fs, *path, it->second.writable};
}

IoManager::Fd *IoManager::get(std::int32_t fd) {
    const auto it = fds_.find(fd);
    return it == fds_.end() ? nullptr : &it->second;
}

std::int32_t IoManager::open(const std::string &path, std::uint32_t flags, std::int32_t *async_result) {
    std::int32_t result = 0;
    const auto resolved = resolve(path);
    std::shared_ptr<const vfs::Source> source;
    if (!resolved) result = static_cast<std::int32_t>(SCE_ERROR_KERNEL_NO_SUCH_DEVICE);
    else if ((flags & kOpenWriteMask) != 0u && !resolved->writable) result = static_cast<std::int32_t>(SCE_ERROR_ERRNO_READ_ONLY);
    else if (!(source = resolved->fs->open(resolved->path))) result = static_cast<std::int32_t>(SCE_ERROR_ERRNO_FILE_NOT_FOUND);
    // uOFW open_iob resolves the device before scheduling open_main.
    if (result == 0 || (async_result && resolved)) {
        std::int32_t fd = kFirstFd;
        while (fds_.contains(fd)) ++fd;
        if (fd >= kMaxFds) result = static_cast<std::int32_t>(SCE_ERROR_KERNEL_TOO_MANY_OPEN_FILES);
        else {
            fds_[fd] = Fd{path, std::move(source), 0u, false, {}, 0u, flags, -1, {}, std::nullopt};
            if (async_result) *async_result = result < 0 ? result : fd;
            result = fd;
        }
    }
    if (open_log.size() < 4096u) open_log.push_back({path, result, 0u});
    return result;
}

std::int32_t IoManager::open_directory(const std::string &path) {
    const auto resolved = resolve(path);
    if (!resolved) return static_cast<std::int32_t>(SCE_ERROR_KERNEL_NO_SUCH_DEVICE);
    auto entries = resolved->fs->list(resolved->path);
    if (!entries) {
        return resolved->fs->stat(resolved->path) ? static_cast<std::int32_t>(SCE_ERROR_ERRNO_NOT_A_DIRECTORY)
                                                  : static_cast<std::int32_t>(SCE_ERROR_ERRNO_FILE_NOT_FOUND);
    }
    std::int32_t fd = kFirstFd;
    while (fds_.contains(fd)) ++fd;
    if (fd >= kMaxFds) return static_cast<std::int32_t>(SCE_ERROR_KERNEL_TOO_MANY_OPEN_FILES);
    // Directory reads list "." and ".." first, like the PSP ISO driver.
    std::vector<vfs::Entry> list{{".", true, 0u}, {"..", true, 0u}};
    list.insert(list.end(), entries->begin(), entries->end());
    fds_[fd] = Fd{path, nullptr, 0u, true, std::move(list), 0u, kOpenDirectory, -1, {}, std::nullopt};
    return fd;
}

std::int32_t IoManager::close(std::int32_t fd) {
    return fds_.erase(fd) != 0u ? 0 : static_cast<std::int32_t>(SCE_ERROR_KERNEL_BAD_FILE_DESCRIPTOR);
}

std::uint64_t IoManager::read_latency_us(std::string_view path, std::uint64_t bytes) const noexcept {
    if (!fast_io_) return transfer_us(bytes);
    if (path.size() >= 4u &&
        (path[0] == 'm' || path[0] == 'M') &&
        (path[1] == 's' || path[1] == 'S') &&
        path[2] == '0' && path[3] == ':') {
        return kCommandLatencyUs;
    }
    return kCommandLatencyUs + bytes / 16u;
}

void register_iofilemgr_module(psprecomp::Runtime &runtime, KernelState &kernel) {
    const auto reg = [&runtime](std::uint32_t nid, psprecomp::Runtime::HleFunction fn) {
        runtime.register_hle("IoFileMgrForUser", nid, std::move(fn));
    };
    auto &io = kernel.io();
    auto &tm = kernel.threads();

    // Synchronous calls complete immediately but hold the caller for the
    // modelled device time, so other PSP threads run meanwhile.
    const auto finish_sync = [&tm](psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx, std::uint32_t result,
                                   std::uint64_t cost_us, std::optional<std::uint32_t> high = std::nullopt) {
        ctx.set_gpr(2, result);
        if (high) ctx.set_gpr(3, *high);
        WaitInfo wait{WaitType::Io, 0, tm.now() + cost_us};
        tm.block_current(rt, ctx, wait);
    };
    // Starts an async operation whose 64-bit result is published at complete_at.
    const auto start_async = [&tm](IoManager::Fd &fd, std::int64_t result, std::uint64_t cost_us) {
        fd.async = IoManager::Async{true, tm.now() + cost_us, result, false};
    };

    reg(0x109F50BCu, [&io, &tm, finish_sync](psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) { // sceIoOpen
        const auto path = guest_path(rt.memory(), ctx.gpr[4]);
        if (!path) { ctx.set_gpr(2, 0x800200D3u); return; }
        const auto result = (ctx.gpr[5] & kOpenDirectory) != 0u ? io.open_directory(*path) : io.open(*path, ctx.gpr[5]);
        if (!io.open_log.empty()) io.open_log.back().time = tm.now();
        rt.event("io_open", {{"result", u(result)}, {"flags", ctx.gpr[5]}, {"async", 0u}}, *path);
        finish_sync(rt, ctx, u(result), IoManager::kCommandLatencyUs);
    });
    reg(0x89AA9906u, [&io, &tm, start_async](psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) { // sceIoOpenAsync
        const auto path = guest_path(rt.memory(), ctx.gpr[4]);
        if (!path) { ctx.set_gpr(2, 0x800200D3u); return; }
        std::int32_t async_result = 0;
        const auto result = io.open(*path, ctx.gpr[5], &async_result);
        if (!io.open_log.empty()) io.open_log.back().time = tm.now();
        rt.event("io_open", {{"result", u(result)}, {"flags", ctx.gpr[5]}, {"async", 1u}}, *path);
        if (result < 0) { ctx.set_gpr(2, u(result)); return; }
        auto &fd = *io.get(result);
        start_async(fd, async_result, IoManager::kCommandLatencyUs);
        // The failed open stays collectable until WaitAsync or PollAsync returns its result.
        fd.async.close_after = async_result < 0;
        ctx.set_gpr(2, u(result));
    });
    reg(0x810C4BC3u, [&io](psprecomp::Runtime &, psprecomp::AllegrexContext &ctx) { // sceIoClose
        const auto fd = static_cast<std::int32_t>(ctx.gpr[4]);
        auto *f = io.get(fd);
        if (f == nullptr || f->directory) { ctx.set_gpr(2, SCE_ERROR_KERNEL_BAD_FILE_DESCRIPTOR); return; }
        if (f->async.pending || f->host_read) { ctx.set_gpr(2, SCE_ERROR_KERNEL_ASYNC_BUSY); return; }
        ctx.set_gpr(2, u(io.close(fd)));
    });
    reg(0xFF5940B6u, [&io, start_async](psprecomp::Runtime &, psprecomp::AllegrexContext &ctx) { // sceIoCloseAsync
        auto *f = io.get(static_cast<std::int32_t>(ctx.gpr[4]));
        if (f == nullptr || f->directory) { ctx.set_gpr(2, SCE_ERROR_KERNEL_BAD_FILE_DESCRIPTOR); return; }
        // As sceIoClose: another thread's read on the host worker still needs the descriptor.
        if (f->async.pending || f->host_read) { ctx.set_gpr(2, SCE_ERROR_KERNEL_ASYNC_BUSY); return; }
        start_async(*f, 0, IoManager::kCommandLatencyUs);
        f->async.close_after = true;
        ctx.set_gpr(2, 0u);
    });

    auto read_scratch = std::make_shared<std::vector<std::uint8_t>>();
    const auto do_read = [&io, &tm, read_scratch](psprecomp::Runtime &rt, IoManager::Fd &f, std::uint32_t buffer, std::uint32_t size) -> std::int64_t {
        auto &memory = rt.memory();
        if (size != 0u && !memory.contains(buffer, size)) return static_cast<std::int32_t>(0x800200D3u);

        std::uint8_t *ram = nullptr;
#if defined(PSPRECOMP_AOT_ASSUME_NO_WRITE_WATCH)
        // Only direct RAM reads can skip copy_in. EDRAM writes must still
        // update the write accounting and notify the renderer.
        if (size != 0u && !io.trace_reads && psprecomp::GuestMemory::canonical(buffer) >= psprecomp::GuestMemory::kPhysicalBase)
            ram = memory.raw_pointer(buffer, size);
#endif
        // Keep staging bounded for EDRAM and traced reads, and retain the
        // same source request sizes for both paths.
        constexpr std::size_t kChunk = 256u * 1024u;
        if (ram == nullptr) {
            const std::size_t need = std::min<std::size_t>(size, kChunk);
            if (read_scratch->size() < need) read_scratch->resize(need);
        }
        std::size_t n = 0;
        std::uint64_t hash = 0xCBF29CE484222325ull;
        while (n < size) {
            const std::size_t want = std::min<std::size_t>(size - n, kChunk);
            auto *destination = ram != nullptr ? ram + n : read_scratch->data();
            const auto got = f.source->read(f.position + n, destination, want);
            if (ram == nullptr && got != 0u)
                memory.copy_in(buffer + static_cast<std::uint32_t>(n), std::span<const std::uint8_t>(destination, got));
            if (io.trace_reads)
                for (std::size_t i = 0; i < got; ++i) { hash ^= destination[i]; hash *= 0x100000001B3ull; }
            n += got;
            if (got < want) break;
        }
        if (io.trace_reads && io.read_log.size() < 200000u) io.read_log.push_back({f.path, f.position, n, hash, tm.now()});
        f.position += n;
        return static_cast<std::int64_t>(n);
    };
    // Large reads into RAM on the host worker (see IoManager::kHostReadMin):
    // returns the ticket, or 0 when the read stays synchronous. The file
    // position advances at issue by the bytes the source holds, as do_read does.
    const auto start_host_read = [&io](psprecomp::Runtime &rt, IoManager::Fd &f, std::uint32_t buffer,
                                       std::uint32_t size, std::uint64_t &expected) -> std::uint64_t {
        // Only a worker thread started by the host takes reads (New 3DS:
        // production build, no write watch); the worker writes guest RAM
        // directly, never EDRAM or the scratchpad.
        if (!io.worker().threaded() || io.trace_reads || size < IoManager::kHostReadMin || f.source == nullptr) return 0u;
        auto &memory = rt.memory();
        if (!memory.contains(buffer, size) ||
            psprecomp::GuestMemory::canonical(buffer) < psprecomp::GuestMemory::kPhysicalBase)
            return 0u;
        std::uint8_t *ram = memory.raw_pointer(buffer, size);
        if (ram == nullptr) return 0u;
        const std::uint64_t at = f.position;
        const std::uint64_t total = f.source->size();
        expected = at >= total ? 0u : std::min<std::uint64_t>(size, total - at);
        if (expected == 0u) return 0u;
        f.position += expected;
        auto source = f.source;
        const std::size_t want = static_cast<std::size_t>(expected);
        if (want < 64u * 1024u) ++io.small_host_reads;
        return io.worker().submit([source, at, ram, want]() -> std::int64_t {
            // 64 KiB pieces: the source's lock is free between them, so the
            // game's thread never waits long behind this read.
            constexpr std::size_t kPiece = 64u * 1024u;
            std::size_t n = 0;
            while (n < want) {
                const std::size_t piece = std::min(want - n, kPiece);
                const std::size_t got = source->read(at + n, ram + n, piece);
                n += got;
                if (got < piece) break;
            }
            return static_cast<std::int64_t>(n);
        });
    };
    reg(0x6A638D83u, [&io, &tm, do_read, finish_sync, start_host_read](psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) { // sceIoRead
        const auto fd = static_cast<std::int32_t>(ctx.gpr[4]);
        auto *f = io.get(fd);
        if (f == nullptr || f->directory) { ctx.set_gpr(2, SCE_ERROR_KERNEL_BAD_FILE_DESCRIPTOR); return; }
        if (f->host_read) {
            // A read handed to the host worker: this thread's retry, or another
            // thread's read of the same descriptor, which waits its turn.
            const auto ticket = f->host_read->ticket;
            if (f->host_read->thread != tm.current_thread_id() || !io.worker().done(ticket)) {
                io.worker().retry_pause(tm.other_thread_ready());
                WaitInfo wait{WaitType::Io, fd, tm.now() + IoManager::kHostRetryUs};
                wait.retry = true;
                tm.block_current(rt, ctx, wait);
                return;
            }
            const auto n = io.worker().take_result(ticket);
            f->host_read.reset();
            ctx.set_gpr(2, static_cast<std::uint32_t>(n));
            return;
        }
        if (f->async.pending) { ctx.set_gpr(2, SCE_ERROR_KERNEL_ASYNC_BUSY); return; }
        std::uint64_t expected = 0;
        if (const auto ticket = start_host_read(rt, *f, ctx.gpr[5], ctx.gpr[6], expected); ticket != 0u) {
            f->host_read = IoManager::HostRead{ticket, tm.current_thread_id(), ctx.gpr[5], ctx.gpr[6]};
            // The modelled device time first; then retries until the data is in.
            WaitInfo wait{WaitType::Io, fd, tm.now() + io.read_latency_us(f->path, expected)};
            wait.retry = true;
            tm.block_current(rt, ctx, wait);
            return;
        }
        const auto n = do_read(rt, *f, ctx.gpr[5], ctx.gpr[6]);
        finish_sync(rt, ctx, static_cast<std::uint32_t>(n), io.read_latency_us(f->path, n > 0 ? static_cast<std::uint64_t>(n) : 0u));
    });
    reg(0xA0B5A7C2u, [&io, do_read, start_async, start_host_read](psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) { // sceIoReadAsync
        auto *f = io.get(static_cast<std::int32_t>(ctx.gpr[4]));
        if (f == nullptr || f->directory) { ctx.set_gpr(2, SCE_ERROR_KERNEL_BAD_FILE_DESCRIPTOR); return; }
        if (f->async.pending || f->host_read) { ctx.set_gpr(2, SCE_ERROR_KERNEL_ASYNC_BUSY); return; }
        std::uint64_t expected = 0;
        if (const auto ticket = start_host_read(rt, *f, ctx.gpr[5], ctx.gpr[6], expected); ticket != 0u) {
            start_async(*f, static_cast<std::int64_t>(expected), io.read_latency_us(f->path, expected));
            f->async.host_ticket = ticket;
            rt.event("io_read_async", {{"fd", ctx.gpr[4]}, {"size", ctx.gpr[6]}, {"result", expected},
                {"position", f->position}});
            ctx.set_gpr(2, 0u);
            return;
        }
        // [INFERRED] data lands in guest memory at issue time; only the
        // completion is deferred.
        const auto n = do_read(rt, *f, ctx.gpr[5], ctx.gpr[6]);
        start_async(*f, n, io.read_latency_us(f->path, n > 0 ? static_cast<std::uint64_t>(n) : 0u));
        rt.event("io_read_async", {{"fd", ctx.gpr[4]}, {"size", ctx.gpr[6]}, {"result", static_cast<std::uint64_t>(n)},
            {"position", f->position}});
        ctx.set_gpr(2, 0u);
    });

    // SceOff offset arrives aligned in $a2:$a3 (PSP EABI 64-bit argument pair),
    // whence in $t0; the 64-bit result is returned in $v0:$v1.
    // Seeks do not check host_read: uOFW do_lseek reports ASYNC_BUSY only for an async operation,
    // and a read on the host worker took its position when it was issued.
    const auto do_seek = [](IoManager::Fd &f, std::int64_t offset, std::uint32_t whence) -> std::int64_t {
        std::int64_t base = 0;
        if (whence == 1u) base = static_cast<std::int64_t>(f.position);
        else if (whence == 2u) base = static_cast<std::int64_t>(f.source->size());
        else if (whence != 0u) return static_cast<std::int32_t>(SCE_ERROR_KERNEL_INVALID_ARGUMENT_IO);
        if (offset > std::numeric_limits<std::int64_t>::max() - base) // base >= 0: only this side can overflow
            return static_cast<std::int32_t>(SCE_ERROR_ERRNO_INVALID_ARGUMENT);
        const auto target = base + offset;
        if (target < 0) return static_cast<std::int32_t>(SCE_ERROR_ERRNO_INVALID_ARGUMENT);
        f.position = static_cast<std::uint64_t>(target);
        return target;
    };
    reg(0x27EB27B8u, [&io, do_seek](psprecomp::Runtime &, psprecomp::AllegrexContext &ctx) { // sceIoLseek
        auto *f = io.get(static_cast<std::int32_t>(ctx.gpr[4]));
        if (f == nullptr || f->directory) { ctx.set_gpr(2, SCE_ERROR_KERNEL_BAD_FILE_DESCRIPTOR); ctx.set_gpr(3, 0xFFFFFFFFu); return; }
        if (f->async.pending) { ctx.set_gpr(2, SCE_ERROR_KERNEL_ASYNC_BUSY); ctx.set_gpr(3, 0xFFFFFFFFu); return; }
        const auto offset = static_cast<std::int64_t>((static_cast<std::uint64_t>(ctx.gpr[7]) << 32u) | ctx.gpr[6]);
        const auto r = do_seek(*f, offset, ctx.gpr[8]);
        ctx.set_gpr(2, static_cast<std::uint32_t>(r));
        ctx.set_gpr(3, static_cast<std::uint32_t>(static_cast<std::uint64_t>(r) >> 32u));
    });
    reg(0x71B19E77u, [&io, do_seek, start_async](psprecomp::Runtime &, psprecomp::AllegrexContext &ctx) { // sceIoLseekAsync
        auto *f = io.get(static_cast<std::int32_t>(ctx.gpr[4]));
        if (f == nullptr || f->directory) { ctx.set_gpr(2, SCE_ERROR_KERNEL_BAD_FILE_DESCRIPTOR); return; }
        if (f->async.pending) { ctx.set_gpr(2, SCE_ERROR_KERNEL_ASYNC_BUSY); return; }
        const auto offset = static_cast<std::int64_t>((static_cast<std::uint64_t>(ctx.gpr[7]) << 32u) | ctx.gpr[6]);
        start_async(*f, do_seek(*f, offset, ctx.gpr[8]), IoManager::kCommandLatencyUs);
        ctx.set_gpr(2, 0u);
    });

    // Async completion (uOFW do_get_async_stat).
    const auto async_stat = [&io, &tm](psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx, bool poll, bool callbacks) {
        const auto fd = static_cast<std::int32_t>(ctx.gpr[4]);
        const auto res = ctx.gpr[5];
        if (res == 0u || !rt.memory().contains(res, 8u)) { ctx.set_gpr(2, 0x800200D3u); return; }
        auto *f = io.get(fd);
        if (f == nullptr) { ctx.set_gpr(2, SCE_ERROR_KERNEL_BAD_FILE_DESCRIPTOR); return; }
        if (!f->async.pending) { ctx.set_gpr(2, SCE_ERROR_KERNEL_NO_ASYNC_OP); return; }
        if (f->async.host_ticket != 0u && tm.now() >= f->async.complete_at && !io.worker().done(f->async.host_ticket)) {
            // Modelled time is over but the host worker still reads.
            if (poll) { ctx.set_gpr(2, 1u); return; }
            io.worker().retry_pause(tm.other_thread_ready());
            WaitInfo wait{WaitType::Io, fd, tm.now() + IoManager::kHostRetryUs, 0u, callbacks};
            wait.retry = true;
            tm.block_current(rt, ctx, wait);
            return;
        }
        if (f->async.host_ticket != 0u && tm.now() >= f->async.complete_at) {
            f->async.result = io.worker().take_result(f->async.host_ticket);
            f->async.host_ticket = 0u;
        }
        if (tm.now() < f->async.complete_at) {
            if (poll) { ctx.set_gpr(2, 1u); return; }
            // Retry at the stub once the operation completes.
            WaitInfo wait{WaitType::Io, fd, f->async.complete_at, 0u, callbacks};
            wait.retry = true;
            tm.block_current(rt, ctx, wait);
            return;
        }
        const auto value = static_cast<std::uint64_t>(f->async.result);
        rt.memory().store32(res, static_cast<std::uint32_t>(value));
        rt.memory().store32(res + 4u, static_cast<std::uint32_t>(value >> 32u));
        f->async.pending = false;
        if (f->async.close_after) (void)io.close(fd);
        ctx.set_gpr(2, 0u);
    };
    reg(0x3251EA56u, [async_stat](psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) { async_stat(rt, ctx, true, false); });  // sceIoPollAsync
    reg(0xE23EEC33u, [async_stat](psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) { async_stat(rt, ctx, false, false); }); // sceIoWaitAsync
    reg(0x35DBD746u, [async_stat](psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) { async_stat(rt, ctx, false, true); });  // sceIoWaitAsyncCB
    reg(0xB293727Fu, [&io](psprecomp::Runtime &, psprecomp::AllegrexContext &ctx) { // sceIoChangeAsyncPriority
        auto *f = io.get(static_cast<std::int32_t>(ctx.gpr[4]));
        const auto priority = static_cast<std::int32_t>(ctx.gpr[5]);
        if (f == nullptr) { ctx.set_gpr(2, SCE_ERROR_KERNEL_BAD_FILE_DESCRIPTOR); return; }
        if (priority != -1 && (priority < 8 || priority > 119)) { ctx.set_gpr(2, 0x80020193u); return; }
        f->async_priority = priority;
        ctx.set_gpr(2, 0u);
    });

    reg(0xACE946E8u, [&io](psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) { // sceIoGetstat
        const auto path = guest_path(rt.memory(), ctx.gpr[4]);
        if (!path || !rt.memory().contains(ctx.gpr[5], 88u)) { ctx.set_gpr(2, 0x800200D3u); return; }
        const auto resolved = io.resolve(*path);
        const auto entry = resolved ? resolved->fs->stat(resolved->path) : std::nullopt;
        rt.event("io_getstat", {{"found", entry ? 1u : 0u}}, *path);
        if (!resolved) { ctx.set_gpr(2, SCE_ERROR_KERNEL_NO_SUCH_DEVICE); return; }
        if (!entry) { ctx.set_gpr(2, SCE_ERROR_ERRNO_FILE_NOT_FOUND); return; }
        write_stat(rt.memory(), ctx.gpr[5], *entry);
        ctx.set_gpr(2, 0u);
    });
    reg(0xB29DDF9Cu, [&io](psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) { // sceIoDopen
        const auto path = guest_path(rt.memory(), ctx.gpr[4]);
        if (!path) { ctx.set_gpr(2, 0x800200D3u); return; }
        const auto result = io.open_directory(*path);
        rt.event("io_dopen", {{"result", u(result)}}, *path);
        ctx.set_gpr(2, u(result));
    });
    reg(0xE3EB004Cu, [&io](psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) { // sceIoDread
        auto *f = io.get(static_cast<std::int32_t>(ctx.gpr[4]));
        const auto dirent = ctx.gpr[5];
        if (f == nullptr || !f->directory) { ctx.set_gpr(2, SCE_ERROR_KERNEL_BAD_FILE_DESCRIPTOR); return; }
        if (!rt.memory().contains(dirent, 352u)) { ctx.set_gpr(2, 0x800200D3u); return; }
        if (f->entry_index >= f->entries.size()) { ctx.set_gpr(2, 0u); return; }
        const auto &entry = f->entries[f->entry_index++];
        // SceIoDirent: SceIoStat (88) + d_name[256]; d_private at 344 is left untouched.
        write_stat(rt.memory(), dirent, entry);
        for (std::uint32_t i = 0; i < 256u; ++i)
            rt.memory().store8(dirent + 88u + i, i < entry.name.size() ? static_cast<std::uint8_t>(entry.name[i]) : 0u);
        ctx.set_gpr(2, 1u);
    });
    reg(0xEB092469u, [&io](psprecomp::Runtime &, psprecomp::AllegrexContext &ctx) { // sceIoDclose
        const auto fd = static_cast<std::int32_t>(ctx.gpr[4]);
        auto *f = io.get(fd);
        if (f == nullptr || !f->directory) { ctx.set_gpr(2, SCE_ERROR_KERNEL_BAD_FILE_DESCRIPTOR); return; }
        ctx.set_gpr(2, u(io.close(fd)));
    });
    reg(0x42EC03ACu, [&io](psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) { // sceIoWrite
        const auto fd = ctx.gpr[4], buffer = ctx.gpr[5], size = ctx.gpr[6];
        if ((fd == 1u || fd == 2u) && rt.memory().contains(buffer, size)) {
            std::string text(size, '\0');
            for (std::uint32_t i = 0; i < size; ++i) text[i] = static_cast<char>(rt.memory().load8(buffer + i));
            if (io.console_sink) io.console_sink(fd, text);
            else std::cout << "[PSP STDOUT] " << text << (text.ends_with('\n') ? "" : "\n");
            ctx.set_gpr(2, size);
            return;
        }
        ctx.set_gpr(2, SCE_ERROR_KERNEL_BAD_FILE_DESCRIPTOR); // no writable devices mounted yet
    });

    const auto stdio = [&runtime](std::uint32_t nid, std::uint32_t fd) {
        runtime.register_hle("StdioForUser", nid, [fd](psprecomp::Runtime &, psprecomp::AllegrexContext &ctx) { ctx.set_gpr(2, fd); });
    };
    stdio(0x172D316Eu, 0u); // sceKernelStdin
    stdio(0xA6BAB2E9u, 1u); // sceKernelStdout
    stdio(0xF78BA90Au, 2u); // sceKernelStderr
}

} // namespace p3p3ds::hle
