// sceUtilitySavedata (core/src/hle/savedata.cpp): the hardware status sequence
// (1, 2 -> Update -> 3 -> Shutdown -> 4 -> 0, pspautotests utility/savedata/*.expected),
// a LISTSAVE / LISTLOAD round trip through the list dialog with the parameter
// block P3P uses (gameName ULUS10512, saveNameList DATA00.., P3PSAVE.BIN),
// cancel (result 1), "no data" (0x80110307) and SIZES; failed and interrupted
// saves keep the previous one (#101).
#include "p3p3ds/hle/hle_modules.hpp"
#include "p3p3ds/kernel_state.hpp"
#include "psprecomp/runtime.hpp"

#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <mutex>
#include <thread>
#include <string>
#include <vector>

namespace {
int failures = 0;
#define CHECK(x) do { if (!(x)) { std::cerr << __LINE__ << ": " << #x << "\n"; ++failures; } } while (0)

constexpr std::uint32_t kParam = 0x08900000u, kList = 0x08901000u, kData = 0x08910000u, kFree = 0x08902000u, kNeed = 0x08902100u;
constexpr std::uint32_t kDataSize = 0x159B4u; // P3P's P3PSAVE.BIN buffer

struct Env {
    psprecomp::Runtime rt;
    p3p3ds::KernelState k;
    Env() {
        p3p3ds::hle::register_all_hle_modules(rt, k);
        k.threads().init_root_thread("root", 0x08804000u, 0x09FFFF00u, 0u);
    }
    std::uint32_t call(std::uint32_t nid, std::initializer_list<std::uint32_t> args = {}) {
        auto &ctx = rt.cpu();
        std::uint32_t reg = 4u;
        for (auto v : args) ctx.gpr[reg++] = v;
        ctx.gpr[31] = 0x08A00100u;
        ctx.pc = 0x08A00000u;
        rt.invoke_import("sceUtility", nid, ctx);
        return ctx.gpr[2];
    }
};

void put_string(psprecomp::GuestMemory &m, std::uint32_t at, const std::string &s, std::uint32_t n) {
    for (std::uint32_t i = 0; i < n; ++i) m.store8(at + i, i < s.size() ? static_cast<std::uint8_t>(s[i]) : 0u);
}
std::string get_string(psprecomp::GuestMemory &m, std::uint32_t at, std::uint32_t n) {
    std::string s;
    for (std::uint32_t i = 0; i < n && m.load8(at + i); ++i) s += static_cast<char>(m.load8(at + i));
    return s;
}

void make_param(psprecomp::GuestMemory &m, std::uint32_t mode) {
    m.zero(kParam, 0x600);
    m.store32(kParam, 0x600);
    m.store32(kParam + 0x30, mode);
    put_string(m, kParam + 0x3C, "ULUS10512", 13);
    put_string(m, kParam + 0x4C, "DATA00", 20);
    m.store32(kParam + 0x60, kList);
    for (int i = 0; i < 3; ++i) put_string(m, kList + static_cast<std::uint32_t>(i) * 20u, "DATA0" + std::to_string(i), 20);
    put_string(m, kList + 3u * 20u, "", 20);
    put_string(m, kParam + 0x64, "P3PSAVE.BIN", 13);
    m.store32(kParam + 0x74, kData);
    m.store32(kParam + 0x78, kDataSize);
    m.store32(kParam + 0x7C, kDataSize);
    put_string(m, kParam + 0x80, "Persona 3 Portable", 0x80);
    put_string(m, kParam + 0x100, "Test save", 0x80);
    put_string(m, kParam + 0x180, "Dorm, 4/7", 0x400);
}

// Runs one utility session the way games do; returns the result word.
std::uint32_t run_params(Env &e, int choice) {
    CHECK(e.call(0x50C4CD57u, {kParam}) == 0u);                 // InitStart
    CHECK(e.call(0x8874DBE0u) == 1u);                            // INIT
    CHECK(e.call(0x8874DBE0u) == 2u);                            // VISIBLE
    for (int i = 0; i < 10 && e.call(0x8874DBE0u) == 2u; ++i) {
        CHECK(e.call(0xD4B95FFBu, {1u}) == 0u);                  // Update
        if (const auto *dialog = e.k.savedata().pending_dialog()) {
            CHECK(dialog->slots.size() == 3u);
            e.k.savedata().resolve(choice);
        }
    }
    CHECK(e.call(0x8874DBE0u) == 3u);                            // QUIT
    CHECK(e.call(0x9790B33Cu) == 0u);                            // ShutdownStart
    CHECK(e.call(0x8874DBE0u) == 4u);                            // FINISHED
    CHECK(e.call(0x8874DBE0u) == 0u);                            // NONE
    return e.rt.memory().load32(kParam + 0x1C);
}

// The same session with the file work on a host worker thread: Update keeps
// returning with the utility VISIBLE until the job is done.
std::mutex g_lock;
std::condition_variable g_cv;
bool g_wake = false;
std::thread g_thread;
void w_signal() { { std::lock_guard l(g_lock); g_wake = true; } g_cv.notify_one(); }
void w_idle() { std::unique_lock l(g_lock); g_cv.wait_for(l, std::chrono::milliseconds(5), [] { return g_wake; }); g_wake = false; }
void w_retry() { std::this_thread::sleep_for(std::chrono::microseconds(100)); }
std::uint32_t run_threaded(Env &e, int choice, int &updates) {
    CHECK(e.call(0x50C4CD57u, {kParam}) == 0u);
    CHECK(e.call(0x8874DBE0u) == 1u);
    CHECK(e.call(0x8874DBE0u) == 2u);
    updates = 0;
    // A wall-clock limit, not an iteration count: sleep_for(50 us) may return
    // at once (MinGW), which left the worker about 1 ms for the file work.
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (std::chrono::steady_clock::now() < deadline && e.call(0x8874DBE0u) == 2u) {
        CHECK(e.call(0xD4B95FFBu, {1u}) == 0u);
        ++updates;
        if (e.k.savedata().pending_dialog()) e.k.savedata().resolve(choice);
        std::this_thread::sleep_for(std::chrono::microseconds(50));
    }
    CHECK(e.call(0x8874DBE0u) == 3u);
    CHECK(e.call(0x9790B33Cu) == 0u);
    CHECK(e.call(0x8874DBE0u) == 4u);
    CHECK(e.call(0x8874DBE0u) == 0u);
    return e.rt.memory().load32(kParam + 0x1C);
}

std::uint32_t run(Env &e, std::uint32_t mode, int choice) {
    make_param(e.rt.memory(), mode);
    return run_params(e, choice);
}

void fill(psprecomp::GuestMemory &m, std::uint8_t value) {
    for (std::uint32_t i = 0; i < kDataSize; ++i) m.store8(kData + i, value);
}
std::uint32_t save(Env &e, std::uint8_t value) {
    fill(e.rt.memory(), value);
    return run(e, 5, 1);
}
// Loads slot 1 and returns its byte value; -1 if it fails or the data is mixed.
int load(Env &e) {
    auto &m = e.rt.memory();
    fill(m, 0u);
    if (run(e, 4, 1) != 0u || m.load32(kParam + 0x7C) != kDataSize) return -1;
    const auto value = m.load8(kData);
    for (std::uint32_t i = 0; i < kDataSize; ++i) if (m.load8(kData + i) != value) return -1;
    return value;
}

// The old save survives a save that fails or stops at any step.
void old_save_survives(const std::filesystem::path &root) {
    namespace fs = std::filesystem;
    constexpr std::uint32_t kWriteFailed = 0x80110385u;
    Env e;
    e.k.savedata().root = root;
    const auto dir = root / "ULUS10512DATA01", data = dir / "P3PSAVE.BIN", sfo = dir / "PARAM.SFO";
    const auto with = [](fs::path path, const char *suffix) { return path += suffix; };
    const auto tmp = with(data, ".tmp"), bak = with(data, ".bak");
    const auto files = [&] { return std::distance(fs::directory_iterator(dir), fs::directory_iterator()); };
    const auto partial = [](const fs::path &path) { std::ofstream(path, std::ios::binary) << "partial"; };

    CHECK(save(e, 1u) == 0u && load(e) == 1);
    CHECK(save(e, 2u) == 0u && load(e) == 2);
    CHECK(files() == 2);                                         // data and PARAM.SFO, nothing left over

    // The new file cannot be written, or the old one cannot be moved away.
    for (const auto &blocked : {tmp, bak}) {
        fs::create_directories(blocked / "x");
        CHECK(save(e, 3u) == kWriteFailed);
        CHECK(load(e) == 2);
        fs::remove_all(blocked);
    }

    // Stopped while the new file was being written.
    partial(tmp);
    CHECK(load(e) == 2);
    CHECK(save(e, 4u) == 0u && load(e) == 4 && files() == 2);

    // Stopped between the two renames: only the old file is known to be good.
    fs::rename(data, bak);
    partial(tmp);
    fs::rename(sfo, with(sfo, ".bak"));
    CHECK(load(e) == 4);
    CHECK(e.k.savedata().pending_dialog() == nullptr && fs::exists(data) && fs::exists(sfo));
    CHECK(save(e, 5u) == 0u && load(e) == 5 && files() == 2);

    // The same, and the next access is a save that fails.
    fs::rename(data, bak);
    fs::create_directories(tmp / "x");
    CHECK(save(e, 6u) == kWriteFailed);
    fs::remove_all(tmp);
    CHECK(load(e) == 5);

    // Stopped before the old file was removed: the new one counts.
    partial(bak);
    CHECK(load(e) == 5);
    CHECK(save(e, 7u) == 0u && load(e) == 7 && files() == 2);
}
} // namespace

int main() {
    Env env;
    auto &m = env.rt.memory();
    const auto root = std::filesystem::temp_directory_path() / "p3p3ds_test_savedata";
    std::filesystem::remove_all(root);
    env.k.savedata().root = root;

    // Nothing saved yet: LISTLOAD reports "no data" without asking.
    CHECK(run(env, 4, 0) == 0x80110307u);

    // LISTSAVE into the second slot.
    for (std::uint32_t i = 0; i < kDataSize; ++i) m.store8(kData + i, static_cast<std::uint8_t>(i * 7u + 3u));
    CHECK(run(env, 5, 1) == 0u);
    CHECK(get_string(m, kParam + 0x4C, 20) == "DATA01");        // the chosen slot is written back
    CHECK(std::filesystem::file_size(root / "ULUS10512DATA01" / "P3PSAVE.BIN") == kDataSize);
    CHECK(std::filesystem::exists(root / "ULUS10512DATA01" / "PARAM.SFO"));

    // LISTLOAD: the dialog lists it with its PARAM.SFO texts; loading restores the bytes.
    make_param(m, 4);
    std::filesystem::create_directories(root / "ULUS10512DATA02"); // directory without save data
    for (std::uint32_t i = 3; i < 20u; ++i)
        put_string(m, kList + i * 20u, "DATA" + std::to_string(i), 20);
    put_string(m, kList + 20u * 20u, "", 20);
    m.zero(kData, kDataSize);
    CHECK(env.call(0x50C4CD57u, {kParam}) == 0u);
    env.call(0x8874DBE0u);
    env.call(0x8874DBE0u);
    CHECK(env.call(0xD4B95FFBu, {1u}) == 0u);
    const auto *dialog = env.k.savedata().pending_dialog();
    CHECK(dialog != nullptr);
    if (dialog) {
        CHECK(dialog->slots.size() == 20u);
        CHECK(!dialog->slots[0].exists && dialog->slots[1].exists && !dialog->slots[2].exists);
        for (std::size_t i = 3; i < dialog->slots.size(); ++i)
            CHECK(!dialog->slots[i].exists && dialog->slots[i].name == "DATA" + std::to_string(i));
        CHECK(dialog->slots[1].savedata_title == "Test save" && dialog->slots[1].detail == "Dorm, 4/7");
        env.k.savedata().resolve(1);
    }
    CHECK(env.call(0xD4B95FFBu, {1u}) == 0u);
    CHECK(env.call(0x8874DBE0u) == 3u);
    CHECK(m.load32(kParam + 0x1C) == 0u);
    CHECK(m.load32(kParam + 0x7C) == kDataSize);
    bool same = true;
    for (std::uint32_t i = 0; i < kDataSize; ++i) same &= m.load8(kData + i) == static_cast<std::uint8_t>(i * 7u + 3u);
    CHECK(same);
    CHECK(env.call(0x9790B33Cu) == 0u);
    env.call(0x8874DBE0u);
    env.call(0x8874DBE0u);

    // Cancel: result 1, nothing loaded.
    CHECK(run(env, 4, -1) == 1u);

    // SIZES: free space and the size the save would need (sizes.expected field layout).
    make_param(m, 8);
    m.store32(kParam + 0x5D0, kFree);
    m.store32(kParam + 0x5D8, kNeed);
    CHECK(env.call(0x50C4CD57u, {kParam}) == 0u);
    env.call(0x8874DBE0u);
    env.call(0x8874DBE0u);
    CHECK(env.call(0xD4B95FFBu, {1u}) == 0u);
    CHECK(m.load32(kParam + 0x1C) == 0u);
    CHECK(m.load32(kFree) == 0x8000u && m.load32(kFree + 4) > 0u);
    CHECK(m.load32(kNeed) == (kDataSize + 0x1000u + 0x7FFFu) / 0x8000u);
    CHECK(env.call(0x9790B33Cu) == 0u);
    env.call(0x8874DBE0u);
    env.call(0x8874DBE0u);

    // Out of sequence calls.
    CHECK(env.call(0x9790B33Cu) == 0x80110001u);

    // Invalid paths must fail before accessing a save or publishing a list dialog.
    make_param(m, 10);
    put_string(m, kParam + 0x3C, "", 13);
    put_string(m, kParam + 0x4C, "", 20);
    CHECK(run_params(env, 0) == 0x80110348u);
    CHECK(std::filesystem::exists(root / "ULUS10512DATA01" / "P3PSAVE.BIN"));

    make_param(m, 9);
    put_string(m, kParam + 0x4C, "", 20);
    CHECK(run_params(env, 0) == 0x80110348u);

    make_param(m, 0);
    put_string(m, kParam + 0x3C, "A/B", 13);
    CHECK(run_params(env, 0) == 0x80110308u);

    make_param(m, 3);
    put_string(m, kParam + 0x64, "..\\ESCAPE", 13);
    CHECK(run_params(env, 0) == 0x80110388u);

    make_param(m, 6);
    put_string(m, kList, "..", 20);
    CHECK(run_params(env, 0) == 0x80110348u);

    make_param(m, 6);
    m.store32(kParam + 0x60, 0);
    put_string(m, kParam + 0x4C, "", 20);
    CHECK(run_params(env, 0) == 0x80110348u);

    make_param(m, 8);
    m.store32(kParam + 0x5D4, kNeed);
    put_string(m, kNeed, "C:", 13);
    put_string(m, kNeed + 16, "DATA01", 20);
    CHECK(run_params(env, 0) == 0x801103C8u);

    // #284: a load that cannot store its data reports LOAD_BAD_PARAMS and no size.
    make_param(m, 0);
    put_string(m, kParam + 0x4C, "DATA01", 20);
    m.store32(kParam + 0x74, 0x0BFFFFF0u);
    m.store32(kParam + 0x7C, 0u);
    CHECK(run_params(env, 0) == 0x80110308u);
    CHECK(m.load32(kParam + 0x7C) == 0u);

    // A subdirectory in the save does not count in Sizes (its file_size() fails with a huge value).
    const auto used_clusters = [&] {
        make_param(m, 8);
        m.store32(kParam + 0x5D4, kNeed);
        m.store32(kNeed + 36, 0u);
        put_string(m, kNeed, "ULUS10512", 13);
        put_string(m, kNeed + 16, "DATA01", 20);
        CHECK(run_params(env, 0) == 0u);
        return m.load32(kNeed + 36);
    };
    const auto clusters = used_clusters();
    CHECK(clusters > 0u);
    std::filesystem::create_directories(root / "ULUS10512DATA01" / "subdirectory");
    CHECK(used_clusters() == clusters);
    std::filesystem::remove(root / "ULUS10512DATA01" / "subdirectory");

    // A delete the host refuses reports DELETE_ACCESS_ERROR, not success.
    {
        const auto kept = root / "ULUS10512DATA01" / "P3PSAVE.BIN";
#ifdef _WIN32
        std::ifstream open_file(kept, std::ios::binary); // an open file cannot be deleted
        const bool refused = open_file.is_open();
#else
        namespace fs = std::filesystem;
        fs::permissions(root / "ULUS10512DATA01", fs::perms::owner_write, fs::perm_options::remove);
        const bool refused = !std::ofstream(root / "ULUS10512DATA01" / "probe"); // root ignores permissions
        if (!refused) fs::remove(root / "ULUS10512DATA01" / "probe");
#endif
        for (const std::uint32_t mode : {9u, 10u}) {
            if (!refused) break;
            make_param(m, mode);
            put_string(m, kParam + 0x4C, "DATA01", 20);
            CHECK(run_params(env, 0) == 0x80110345u);
            CHECK(std::filesystem::exists(kept));
        }
#ifndef _WIN32
        fs::permissions(root / "ULUS10512DATA01", fs::perms::owner_write, fs::perm_options::add);
#endif
    }

    make_param(m, 10);
    put_string(m, kParam + 0x4C, "DATA01", 20);
    CHECK(run_params(env, 0) == 0u);
    CHECK(!std::filesystem::exists(root / "ULUS10512DATA01"));

    // File work on a host worker thread (New 3DS): same files and bytes.
    {
        Env tenv;
        auto &tm = tenv.rt.memory();
        tenv.k.savedata().root = root;
        p3p3ds::HostWorkerHooks hooks;
        hooks.start = [](void (*entry)(void *), void *arg) { g_thread = std::thread(entry, arg); return true; };
        hooks.join = [] { g_thread.join(); };
        hooks.signal = w_signal;
        hooks.idle_wait = w_idle;
        hooks.retry_wait = w_retry;
        CHECK(tenv.k.io().worker().start(std::move(hooks)));
        int updates = 0;
        make_param(tm, 5);
        for (std::uint32_t i = 0; i < kDataSize; ++i) tm.store8(kData + i, static_cast<std::uint8_t>(i * 11u + 5u));
        CHECK(run_threaded(tenv, 2, updates) == 0u);
        CHECK(std::filesystem::file_size(root / "ULUS10512DATA02" / "P3PSAVE.BIN") == kDataSize);
        CHECK(std::filesystem::exists(root / "ULUS10512DATA02" / "PARAM.SFO"));
        make_param(tm, 4);
        tm.zero(kData, kDataSize);
        CHECK(run_threaded(tenv, 2, updates) == 0u);
        CHECK(tm.load32(kParam + 0x7C) == kDataSize);
        bool tsame = true;
        for (std::uint32_t i = 0; i < kDataSize; ++i) tsame &= tm.load8(kData + i) == static_cast<std::uint8_t>(i * 11u + 5u);
        CHECK(tsame);
        CHECK(tenv.k.io().worker().stats().jobs >= 4u && tenv.k.io().worker().stats().inline_jobs == 0u);
        tenv.k.io().worker().stop();
    }

    old_save_survives(root);

    std::filesystem::remove_all(root);
    if (failures == 0) std::cout << "test_savedata: all checks passed\n";
    return failures == 0 ? 0 : 1;
}
