// IoFileMgr + VFS through the registered HLE entry points.
// Contracts: references/uofw/src/kd/iofilemgr/iofilemgr.c (async model),
// references/uofw/include/common/errors.h.
#include "p3p3ds/hle/hle_modules.hpp"
#include "p3p3ds/kernel_state.hpp"
#include "p3p3ds/vfs.hpp"
#include "../profiles/p3p/config/mod_support.hpp"
#include "psprecomp/runtime.hpp"

#include <atomic>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <thread>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iostream>
#include <string>
#include <vector>

using namespace p3p3ds::hle;

namespace {
int failures = 0;
#define CHECK(x) do { if (!(x)) { std::cerr << __LINE__ << ": " << #x << "\n"; ++failures; } } while (0)

constexpr std::uint32_t kStub = 0x08A00000u, kRet = 0x08A00100u;
constexpr std::uint32_t kStr = 0x08900000u, kBuf = 0x08910000u, kRes = 0x08920000u;

// Minimal ISO9660 image: root with PSP_GAME/USRDIR/DATA.BIN (4000 bytes) and README.TXT.
std::vector<std::uint8_t> make_iso() {
    std::vector<std::uint8_t> iso(40 * 2048, 0);
    auto record = [&](std::size_t at, std::uint32_t lba, std::uint32_t size, bool dir, const std::string &name) {
        const auto length = static_cast<std::uint8_t>(33 + name.size() + (name.size() % 2 == 0 ? 1 : 0));
        iso[at] = length;
        for (int i = 0; i < 4; ++i) { iso[at + 2 + i] = static_cast<std::uint8_t>(lba >> (8 * i)); iso[at + 10 + i] = static_cast<std::uint8_t>(size >> (8 * i)); }
        iso[at + 25] = dir ? 2 : 0;
        iso[at + 32] = static_cast<std::uint8_t>(name.size());
        std::memcpy(iso.data() + at + 33, name.data(), name.size());
        return at + length;
    };
    const std::size_t pvd = 16 * 2048;
    iso[pvd] = 1; std::memcpy(iso.data() + pvd + 1, "CD001", 5);
    record(pvd + 156, 20, 2048, true, std::string(1, '\0'));
    auto at = record(20 * 2048, 20, 2048, true, std::string(1, '\0'));
    at = record(at, 20, 2048, true, std::string(1, '\1'));
    at = record(at, 21, 2048, true, "PSP_GAME");
    record(at, 24, 11, false, "README.TXT;1");
    at = record(21 * 2048, 21, 2048, true, std::string(1, '\0'));
    at = record(at, 20, 2048, true, std::string(1, '\1'));
    record(at, 22, 2048, true, "USRDIR");
    at = record(22 * 2048, 22, 2048, true, std::string(1, '\0'));
    at = record(at, 21, 2048, true, std::string(1, '\1'));
    record(at, 25, 4000, false, "DATA.BIN;1");
    std::memcpy(iso.data() + 24 * 2048, "hello world", 11);
    for (std::uint32_t i = 0; i < 4000; ++i) iso[25 * 2048 + i] = static_cast<std::uint8_t>(i * 7u);
    return iso;
}

// #285: damaged directories are refused or skipped without reading outside them.
void damaged_iso(const std::filesystem::path &dir) {
    const auto path = dir / "damaged.iso";
    const auto open = [&](const std::vector<std::uint8_t> &image) {
        std::ofstream(path, std::ios::binary | std::ios::trunc).write(reinterpret_cast<const char *>(image.data()), static_cast<std::streamsize>(image.size()));
        return p3p3ds::vfs::IsoFileSystem(path);
    };
    const auto refused = [&](const std::vector<std::uint8_t> &image) {
        try { (void)open(image); } catch (const std::runtime_error &) { return true; }
        return false;
    };
    const std::size_t root = 20 * 2048, root_size = 16 * 2048 + 156 + 10;
    CHECK(open(make_iso()).file_count() == 2u);

    auto name = make_iso(); // README.TXT;1 is the fourth record; its name would run past the record
    std::size_t at = root;
    for (int i = 0; i < 3; ++i) at += name[at];
    name[at + 32] = 255;
    CHECK(open(name).file_count() == 1u);

    auto size = make_iso(); // a root of 512 MiB in an 80 KiB image
    size[root_size + 1] = 0; size[root_size + 3] = 0x20;
    CHECK(refused(size));
    auto place = make_iso(); // USRDIR starts after the end of the image
    std::size_t usrdir = 21 * 2048;
    for (int i = 0; i < 2; ++i) usrdir += place[usrdir];
    place[usrdir + 4] = 1;
    CHECK(refused(place));

    auto cycle = make_iso(); // PSP_GAME leads back to the root
    cycle[root + cycle[root] + cycle[root + cycle[root]] + 2] = 20;
    CHECK(open(cycle).file_count() == 1u);
}

struct Env {
    psprecomp::Runtime rt;
    p3p3ds::KernelState k;
    Env(const std::filesystem::path &dir) {
        register_all_hle_modules(rt, k);
        k.threads().set_import_stubs({kStub});
        k.threads().init_root_thread("A", 0x08804000u, 0x09FFFF00u, 0u);
        const auto iso = dir / "umd.iso";
        const auto bytes = make_iso();
        std::ofstream(iso, std::ios::binary).write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        k.io().mount("disc0:", std::make_shared<p3p3ds::vfs::IsoFileSystem>(iso));
        std::filesystem::create_directories(dir / "ms0/PSP/P3P");
        std::filesystem::create_directories(dir / "mods/bind");
        std::ofstream(dir / "ms0/PSP/P3P/mod.cpk") << "ms0-copy";
        std::ofstream(dir / "mods/mod.cpk") << "mods-copy";
        k.io().mount("ms0:", std::make_shared<p3p3ds::vfs::HostFileSystem>(dir / "ms0"), true);
        k.io().alias("ms0:/PSP/P3P", std::make_shared<p3p3ds::vfs::HostFileSystem>(dir / "mods", true)); // as the runners
    }
    std::uint32_t call(std::uint32_t nid, std::initializer_list<std::uint32_t> args, const char *library = "IoFileMgrForUser") {
        auto &ctx = rt.cpu();
        std::uint32_t reg = 4u;
        for (auto v : args) ctx.gpr[reg++] = v;
        ctx.gpr[31] = kRet;
        ctx.pc = kStub;
        const auto token = psprecomp::capture_runtime_execution_context();
        rt.invoke_import(library, nid, ctx);
        if (!rt.stopped() && psprecomp::runtime_execution_context_matches(token) && ctx.pc == kStub) ctx.pc = kRet;
        return ctx.gpr[2];
    }
    // Retry waits resume at the stub: run the call again until it returns.
    std::uint32_t call_until_done(std::uint32_t nid, std::initializer_list<std::uint32_t> args) {
        auto r = call(nid, args);
        while (rt.cpu().pc == kStub && !rt.stopped()) r = call(nid, args);
        return r;
    }
    std::uint32_t str(const std::string &s) {
        for (std::size_t i = 0; i <= s.size(); ++i) rt.memory().store8(kStr + static_cast<std::uint32_t>(i), i < s.size() ? static_cast<std::uint8_t>(s[i]) : 0u);
        return kStr;
    }
    std::uint64_t res() { return rt.memory().load32(kRes) | (static_cast<std::uint64_t>(rt.memory().load32(kRes + 4u)) << 32u); }
};
// Host worker on a std::thread (the New 3DS uses a core-2 thread).
std::mutex g_wake_lock;
std::condition_variable g_wake_cv;
bool g_wake = false;
std::thread g_worker_thread;
void worker_signal() {
    { std::lock_guard guard(g_wake_lock); g_wake = true; }
    g_wake_cv.notify_one();
}
void worker_idle_wait() {
    std::unique_lock guard(g_wake_lock);
    g_wake_cv.wait_for(guard, std::chrono::milliseconds(5), [] { return g_wake; });
    g_wake = false;
}
void worker_retry_wait() { std::this_thread::sleep_for(std::chrono::microseconds(100)); }
p3p3ds::HostWorkerHooks worker_hooks() {
    p3p3ds::HostWorkerHooks hooks;
    hooks.start = [](void (*entry)(void *), void *arg) { g_worker_thread = std::thread(entry, arg); return true; };
    hooks.join = [] { g_worker_thread.join(); };
    hooks.signal = worker_signal;
    hooks.idle_wait = worker_idle_wait;
    hooks.retry_wait = worker_retry_wait;
    return hooks;
}
// A 600000-byte file whose reads wait until the test opens the gate.
std::atomic<bool> g_gate{false}, g_read_started{false};
struct GatedSource final : p3p3ds::vfs::Source {
    std::uint64_t size() const override { return 600000u; }
    std::size_t read(std::uint64_t, void *destination, std::size_t length) const override {
        g_read_started = true;
        while (!g_gate) std::this_thread::sleep_for(std::chrono::microseconds(100));
        std::memset(destination, 0x5A, length);
        return length;
    }
};
struct GatedFileSystem final : p3p3ds::vfs::FileSystem {
    std::shared_ptr<const p3p3ds::vfs::Source> open(std::string_view) const override { return std::make_shared<GatedSource>(); }
    std::optional<p3p3ds::vfs::Entry> stat(std::string_view) const override { return std::nullopt; }
    std::optional<std::vector<p3p3ds::vfs::Entry>> list(std::string_view) const override { return std::nullopt; }
};

// #280: a descriptor cannot be closed while another thread's sceIoRead is on the host worker.
void close_during_another_threads_read(const std::filesystem::path &dir) {
    Env e(dir);
    auto &threads = e.k.threads();
    e.k.io().mount("disc1:", std::make_shared<GatedFileSystem>());
    CHECK(e.k.io().worker().start(worker_hooks()));
    const auto a = threads.current_thread_id();
    const auto fd = e.call(0x109F50BCu, {e.str("disc1:/x"), 1u, 0u});
    const auto b = e.call(0x446D8DE6u, {e.str("B"), 0x08810000u, 40u, 0x1000u, 0u, 0u}, "ThreadManForUser");
    e.call(0xF475845Du, {b, 0u, 0u}, "ThreadManForUser");
    constexpr std::uint32_t kBig = 0x08B10000u;
    e.call(0x6A638D83u, {fd, kBig, 100000u}); // A waits in sceIoRead
    CHECK(threads.current_thread_id() == static_cast<std::int32_t>(b));
    while (!g_read_started) std::this_thread::yield();
    CHECK(e.call(0x810C4BC3u, {fd}) == SCE_ERROR_KERNEL_ASYNC_BUSY); // sceIoClose
    CHECK(e.call(0xFF5940B6u, {fd}) == SCE_ERROR_KERNEL_ASYNC_BUSY); // sceIoCloseAsync
    CHECK(e.call(0x27EB27B8u, {fd, 0u, 7u, 0u, 0u}) == 7u);          // a seek does not move the running read
    CHECK(e.k.io().get(static_cast<std::int32_t>(fd)) != nullptr);
    g_gate = true;
    // Let the job finish first: a retry before that would switch from A back to B.
    while (e.k.io().worker().completed_jobs() < 1u) std::this_thread::yield();
    for (int i = 0; i < 100000 && threads.current_thread_id() != a; ++i) e.call(0xCEADEB47u, {1000u}, "ThreadManForUser");
    CHECK(threads.current_thread_id() == a);
    CHECK(e.call_until_done(0x6A638D83u, {fd, kBig, 100000u}) == 100000u);
    CHECK(e.rt.memory().load8(kBig) == 0x5Au && e.rt.memory().load8(kBig + 99999u) == 0x5Au);
    CHECK(e.call(0xFF5940B6u, {fd}) == 0u);
    CHECK(e.call_until_done(0xE23EEC33u, {fd, kRes}) == 0u && e.res() == 0u);
    CHECK(e.k.io().get(static_cast<std::int32_t>(fd)) == nullptr);
    e.k.io().worker().stop();
}
} // namespace

int main() {
    const auto dir = std::filesystem::path(".tmp") / "test_iofilemgr";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    damaged_iso(dir);
    Env env(dir);
    auto &m = env.rt.memory();

    // VFS normalization rejects escaping the root.
    CHECK(!p3p3ds::vfs::normalize("../x"));
    CHECK(p3p3ds::vfs::normalize("/a//b/./c/../d") == std::string("a/b/d"));

    // Sync open/read/lseek/close (case-insensitive UMD paths).
    const auto t0 = env.k.threads().now();
    const auto fd = env.call(0x109F50BCu, {env.str("disc0:/psp_game/usrdir/data.bin"), 1u, 0u});
    CHECK(fd == 3u);
    CHECK(env.k.threads().now() >= t0 + IoManager::kCommandLatencyUs); // sync calls hold the caller
    CHECK(env.call(0x6A638D83u, {fd, kBuf, 16u}) == 16u);
    CHECK(m.load8(kBuf + 3u) == 21u);
    // 64-bit offset in $a2:$a3, whence in $t0; result in $v0:$v1.
    CHECK(env.call(0x27EB27B8u, {fd, 0u, 0xFFFFFFF0u, 0xFFFFFFFFu, 2u}) == 3984u && env.rt.cpu().gpr[3] == 0u);
    m.store8(kBuf + 16u, 0xA5u);
    CHECK(env.call(0x6A638D83u, {fd, kBuf | 0x40000000u, 64u}) == 16u); // short read into a RAM alias
    CHECK(m.load8(kBuf) == static_cast<std::uint8_t>(3984u * 7u));
    CHECK(m.load8(kBuf + 16u) == 0xA5u);
    CHECK(env.k.io().get(static_cast<std::int32_t>(fd))->position == 4000u);
    CHECK(env.call(0x27EB27B8u, {fd, 0u, 0u, 0u, 3u}) == SCE_ERROR_KERNEL_INVALID_ARGUMENT_IO);
    // An offset past the 64-bit range is an error, not a wrapped position.
    CHECK(env.call(0x27EB27B8u, {fd, 0u, 0xFFFFFFFFu, 0x7FFFFFFFu, 1u}) == SCE_ERROR_ERRNO_INVALID_ARGUMENT);
    CHECK(env.call(0x27EB27B8u, {fd, 0u, 0u, 0u, 1u}) == 4000u);
    CHECK(env.call(0x27EB27B8u, {fd, 0u, 0u, 0u, 0u}) == 0u);
    constexpr std::uint32_t vram = psprecomp::GuestMemory::kVramPhysicalBase;
    std::size_t observed_bytes = 0u;
    m.vram_write_observer = [&](std::uint32_t address, std::size_t size) {
        CHECK(address == vram);
        CHECK(m.load8(vram + 3u) == 21u);
        observed_bytes += size;
    };
    CHECK(env.call(0x6A638D83u, {fd, vram, 16u}) == 16u);
    CHECK(observed_bytes == 16u);
    m.vram_write_observer = {};
    CHECK(env.call(0x810C4BC3u, {fd}) == 0u);
    CHECK(env.call(0x810C4BC3u, {fd}) == SCE_ERROR_KERNEL_BAD_FILE_DESCRIPTOR);

    // Errors.
    CHECK(env.call(0x109F50BCu, {env.str("disc0:/nope.bin"), 1u, 0u}) == SCE_ERROR_ERRNO_FILE_NOT_FOUND);
    CHECK(env.call(0x109F50BCu, {env.str("flash9:/x"), 1u, 0u}) == SCE_ERROR_KERNEL_NO_SUCH_DEVICE);
    CHECK(env.call(0x109F50BCu, {env.str("disc0:/README.TXT"), 0x0602u, 0u}) == SCE_ERROR_ERRNO_READ_ONLY);
    CHECK(env.call(0x109F50BCu, {env.str("disc0:/../README.TXT"), 1u, 0u}) == SCE_ERROR_KERNEL_NO_SUCH_DEVICE);

    // Async open/read/poll/wait (uOFW do_get_async_stat).
    CHECK(env.call(0x89AA9906u, {env.str("flash9:/x"), 1u, 0u}) == SCE_ERROR_KERNEL_NO_SUCH_DEVICE);
    const auto failed_fd = env.call(0x89AA9906u, {env.str("disc0:/nope.bin"), 1u, 0u});
    CHECK(failed_fd == 3u);
    CHECK(env.call(0x3251EA56u, {failed_fd, kRes}) == 1u);
    CHECK(env.call(0x6A638D83u, {failed_fd, kBuf, 1u}) == SCE_ERROR_KERNEL_ASYNC_BUSY);
    CHECK(env.call_until_done(0xE23EEC33u, {failed_fd, kRes}) == 0u);
    CHECK(env.res() == 0xFFFFFFFF80010002ull);
    CHECK(env.call(0x3251EA56u, {failed_fd, kRes}) == SCE_ERROR_KERNEL_BAD_FILE_DESCRIPTOR);
    const auto afd = env.call(0x89AA9906u, {env.str("disc0:/PSP_GAME/USRDIR/DATA.BIN"), 1u, 0u});
    CHECK(afd == 3u);
    CHECK(env.call(0x3251EA56u, {afd, kRes}) == 1u);                    // pending
    CHECK(env.call(0xA0B5A7C2u, {afd, kBuf, 100u}) == SCE_ERROR_KERNEL_ASYNC_BUSY);
    CHECK(env.call_until_done(0xE23EEC33u, {afd, kRes}) == 0u && env.res() == afd);
    CHECK(env.call(0xE23EEC33u, {afd, kRes}) == SCE_ERROR_KERNEL_NO_ASYNC_OP);
    CHECK(env.call(0xA0B5A7C2u, {afd, kBuf, 1000u}) == 0u);
    CHECK(env.call_until_done(0x35DBD746u, {afd, kRes}) == 0u && env.res() == 1000u);
    CHECK(env.call(0x71B19E77u, {afd, 0u, 5u, 0u, 0u}) == 0u);
    CHECK(env.call_until_done(0xE23EEC33u, {afd, kRes}) == 0u && env.res() == 5u);
    CHECK(env.call(0xFF5940B6u, {afd}) == 0u);
    CHECK(env.call_until_done(0xE23EEC33u, {afd, kRes}) == 0u);
    CHECK(env.k.io().get(static_cast<std::int32_t>(afd)) == nullptr);  // freed after the wait

    // Getstat and directories.
    CHECK(env.call(0xACE946E8u, {env.str("disc0:/PSP_GAME/USRDIR/DATA.BIN"), kBuf}) == 0u);
    CHECK(m.load32(kBuf) == 0x216Du && m.load32(kBuf + 8u) == 4000u);
    CHECK(env.call(0xACE946E8u, {env.str("disc0:/PSP_GAME"), kBuf}) == 0u && m.load32(kBuf) == 0x116Du);
    const auto dfd = env.call(0xB29DDF9Cu, {env.str("disc0:/PSP_GAME/USRDIR")});
    std::vector<std::string> names;
    while (env.call(0xE3EB004Cu, {dfd, kBuf}) == 1u) names.push_back(m.read_c_string(kBuf + 88u));
    CHECK((names == std::vector<std::string>{".", "..", "DATA.BIN"}));
    CHECK(env.call(0xEB092469u, {dfd}) == 0u);
    CHECK(env.call(0xB29DDF9Cu, {env.str("disc0:/README.TXT")}) == SCE_ERROR_ERRNO_NOT_A_DIRECTORY);

    // Mod alias: ms0:/PSP/P3P resolves to the mods directory, not ms0 itself.
    const auto mfd = env.call(0x109F50BCu, {env.str("ms0:/PSP/P3P/MOD.CPK"), 1u, 0u});
    m.store8(kBuf + 9u, 0u);
    CHECK(env.call(0x6A638D83u, {mfd, kBuf, 9u}) == 9u && m.read_c_string(kBuf, 16u) == "mods-copy");
    CHECK(env.call(0x109F50BCu, {env.str("ms0:/PSP/P3P/mod1.cpk"), 1u, 0u}) == SCE_ERROR_ERRNO_FILE_NOT_FOUND);
    // Empty bind/ and a nine-byte placeholder must not install any hooks.
    const auto plan = p3p3ds::profile::mods::discover(env.k.io(), m);
    CHECK(plan.size == 0);
    CHECK(p3p3ds::profile::mods::discover(IoManager{}, m).size == 0);
    // Missing loose file falls through to the archives.
    CHECK(env.call(0xACE946E8u, {env.str("ms0:/PSP/P3P/bind/data/sound/voice/v450001.afs"), kBuf}) == SCE_ERROR_ERRNO_FILE_NOT_FOUND);

    // Cached host lookups (fixed_contents) answer like uncached ones.
    {
        const auto tree = dir / "tree";
        std::filesystem::create_directories(tree / "Bind/Data/Sound");
        std::ofstream(tree / "Bind/Data/Sound/V450001.AFS") << "voice!";
        const p3p3ds::vfs::HostFileSystem plain(tree), cached(tree, true);
        for (const char *path : {"", "bind", "BIND/data", "bind/data/sound/v450001.afs", "./bind//data/sound/V450001.afs",
                                 "bind/data/sound/missing.afs", "bind/missing/x", "bind/data/sound/v450001.afs/x", "../tree"}) {
            const auto a = plain.stat(path), b = cached.stat(path);
            CHECK(a.has_value() == b.has_value());
            // Names compare case-insensitively: on Windows the uncached lookup keeps the
            // requested spelling (the host filesystem matches any case), the cached one
            // returns the name on disk.
            auto same_name = [](std::string x, std::string y) {
                for (auto *s : {&x, &y}) for (auto &c : *s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
                return x == y;
            };
            if (a && b) CHECK(same_name(a->name, b->name) && a->directory == b->directory && a->size == b->size);
            CHECK((plain.open(path) != nullptr) == (cached.open(path) != nullptr));
        }
        const auto voice = cached.stat("bind/data/sound/v450001.afs");
        CHECK(voice && voice->name == "V450001.AFS" && !voice->directory && voice->size == 6u);
        const auto src = cached.open("BIND/DATA/SOUND/v450001.afs");
        char text[7] = {};
        CHECK(src && src->read(0, text, 6) == 6u && std::string(text) == "voice!");
        const auto listed = cached.list("bind/data/sound");
        CHECK(listed && listed->size() == 1u && (*listed)[0].name == "V450001.AFS");
        CHECK(!p3p3ds::vfs::HostFileSystem(dir / "no_such_root", true).stat("x"));
        // A file added after its directory was listed stays invisible (contents are fixed by contract).
        std::ofstream(tree / "Bind/Data/Sound/late.afs") << "x";
        CHECK(!cached.stat("bind/data/sound/late.afs") && plain.stat("bind/data/sound/late.afs"));
    }

    CHECK(!env.rt.stopped());

    // Fast IO latency policy (ms0: instant after command latency, disc0: 16 MB/s).
    {
        CHECK(!env.k.io().fast_io());
        CHECK(env.k.io().read_latency_us("disc0:/x", 1024u) == IoManager::kCommandLatencyUs + 512u);
        env.k.io().set_fast_io(true);
        CHECK(env.k.io().fast_io());
        CHECK(env.k.io().read_latency_us("ms0:/PSP/SAVEDATA/DATA00/P3PSAVE.BIN", 102400u) == IoManager::kCommandLatencyUs);
        CHECK(env.k.io().read_latency_us("disc0:/PSP_GAME/USRDIR/DATA.BIN", 16384u) == IoManager::kCommandLatencyUs + 1024u);
        env.k.io().set_fast_io(false);
    }

    // IsoFileSystem read-ahead and recent reads, including repeated large
    // reads of different lengths at the same offset.
    {
        constexpr std::uint32_t kBigSize = 600000u;
        std::vector<std::uint8_t> big_iso(320 * 2048, 0);
        auto record = [&](std::size_t at, std::uint32_t lba, std::uint32_t size, bool dir, const std::string &name) {
            const auto length = static_cast<std::uint8_t>(33 + name.size() + (name.size() % 2 == 0 ? 1 : 0));
            big_iso[at] = length;
            for (int i = 0; i < 4; ++i) {
                big_iso[at + 2 + i] = static_cast<std::uint8_t>(lba >> (8 * i));
                big_iso[at + 10 + i] = static_cast<std::uint8_t>(size >> (8 * i));
            }
            big_iso[at + 25] = dir ? 2 : 0;
            big_iso[at + 32] = static_cast<std::uint8_t>(name.size());
            std::memcpy(big_iso.data() + at + 33, name.data(), name.size());
            return at + length;
        };
        const std::size_t pvd = 16 * 2048;
        big_iso[pvd] = 1;
        std::memcpy(big_iso.data() + pvd + 1, "CD001", 5);
        record(pvd + 156, 20, 2048, true, std::string(1, '\0'));
        auto at = record(20 * 2048, 20, 2048, true, std::string(1, '\0'));
        at = record(at, 20, 2048, true, std::string(1, '\1'));
        record(at, 24, kBigSize, false, "BIG.BIN;1");
        std::vector<std::uint8_t> expected(kBigSize);
        for (std::uint32_t i = 0; i < kBigSize; ++i) {
            expected[i] = static_cast<std::uint8_t>((i * 13u) ^ (i >> 8));
            big_iso[24 * 2048 + i] = expected[i];
        }
        const auto iso_path = dir / "big.iso";
        std::ofstream(iso_path, std::ios::binary).write(reinterpret_cast<const char *>(big_iso.data()),
                                                          static_cast<std::streamsize>(big_iso.size()));
        p3p3ds::vfs::IsoFileSystem iso_fs(iso_path);
        const auto src = iso_fs.open("BIG.BIN");
        CHECK(src != nullptr && src->size() == kBigSize);
        if (src != nullptr) {
            auto check_span = [&](std::uint64_t off, std::size_t req, std::size_t want_got) {
                std::vector<std::uint8_t> got_buf(req, 0xAAu);
                const std::size_t got = src->read(off, got_buf.data(), req);
                CHECK(got == want_got);
                for (std::size_t i = 0; i < got; ++i) {
                    if (got_buf[i] != expected[off + i]) {
                        CHECK(false);
                        break;
                    }
                }
            };
            check_span(0u, 100u, 100u);        // populates 64 KiB cache
            check_span(100u, 4096u, 4096u);    // cache hit
            check_span(65500u, 200u, 200u);    // crosses 64 KiB boundary (prefix hit + refill)
            check_span(50u, 128u, 128u);       // backward seek
            check_span(12345u, 40000u, 40000u);// large >32 KiB direct read
            check_span(kBigSize - 100u, 200u, 100u); // short read at EOF
            check_span(87000u, 262144u, 262144u);
            check_span(355000u, 110000u, 110000u);
            check_span(470000u, 40960u, 40960u);
            check_span(87000u, 262144u, 262144u);
            check_span(355000u, 110000u, 110000u);
            check_span(87000u, 160000u, 160000u);
            check_span(87000u, 262144u, 262144u);
        }
    }

    // Large reads on the host worker thread: same bytes, results and file
    // positions as the synchronous path; the reading thread waits with
    // retries (resumes at the stub) until the worker is done.
    {
        constexpr std::uint32_t kBigSize = 600000u;
        const auto wdir = dir / "worker";
        std::filesystem::create_directories(wdir);
        Env wenv(wdir);
        wenv.k.io().mount("disc1:", std::make_shared<p3p3ds::vfs::IsoFileSystem>(dir / "big.iso"));
        CHECK(wenv.k.io().worker().start(worker_hooks()));
        CHECK(wenv.k.io().worker().threaded());
        auto &wm = wenv.rt.memory();
        auto expect_at = [](std::uint32_t i) { return static_cast<std::uint8_t>((i * 13u) ^ (i >> 8)); };
        auto same = [&](std::uint32_t guest, std::uint32_t file_off, std::uint32_t n) {
            for (std::uint32_t i = 0; i < n; ++i)
                if (wm.load8(guest + i) != expect_at(file_off + i)) return false;
            return true;
        };
        const auto fd = wenv.call(0x109F50BCu, {wenv.str("disc1:/BIG.BIN"), 1u, 0u});
        CHECK(static_cast<std::int32_t>(fd) >= 3);
        constexpr std::uint32_t kBig = 0x08A10000u;
        // 300000 bytes: worker; the first call blocks (pc stays at the stub).
        CHECK(wenv.call(0x6A638D83u, {fd, kBig, 300000u}) == 0u || wenv.rt.cpu().pc == kStub);
        CHECK(wenv.k.io().worker().stats().jobs == 1u);
        CHECK(wenv.call_until_done(0x6A638D83u, {fd, kBig, 300000u}) == 300000u);
        CHECK(same(kBig, 0u, 300000u));
        // A small read stays synchronous and continues at the right position.
        CHECK(wenv.call(0x6A638D83u, {fd, kBuf, 1000u}) == 1000u && same(kBuf, 300000u, 1000u));
        CHECK(wenv.k.io().worker().stats().jobs == 1u);
        // Short read at the end of the file through the worker.
        CHECK(wenv.call_until_done(0x6A638D83u, {fd, kBig, 400000u}) == kBigSize - 301000u);
        CHECK(same(kBig, 301000u, kBigSize - 301000u));
        CHECK(wenv.call(0x6A638D83u, {fd, kBig, 400000u}) == 0u); // at EOF: synchronous, nothing read
        // Async: the result arrives through sceIoWaitAsync once the worker is done.
        CHECK(wenv.call(0x27EB27B8u, {fd, 0u, 1000u, 0u, 0u}) == 1000u);
        CHECK(wenv.call(0xA0B5A7C2u, {fd, kBig, 200000u}) == 0u);
        CHECK(wenv.call(0x6A638D83u, {fd, kBuf, 10u}) == SCE_ERROR_KERNEL_ASYNC_BUSY);
        CHECK(wenv.call(0x810C4BC3u, {fd}) == SCE_ERROR_KERNEL_ASYNC_BUSY);
        CHECK(wenv.call_until_done(0xE23EEC33u, {fd, kRes}) == 0u && wenv.res() == 200000u);
        CHECK(same(kBig, 1000u, 200000u));
        CHECK(wenv.call(0x6A638D83u, {fd, kBuf, 16u}) == 16u && same(kBuf, 201000u, 16u));
        CHECK(wenv.k.io().worker().stats().jobs == 3u);
        CHECK(wenv.call(0x810C4BC3u, {fd}) == 0u);
        wenv.k.io().worker().stop();
        CHECK(!wenv.k.io().worker().threaded());
    }

    close_during_another_threads_read(dir);

    std::cout << "iofilemgr failures=" << failures << "\n";
    return failures == 0 ? 0 : 1;
}
