// sceUtilitySavedata (see savedata.hpp). Offsets: SceUtilitySavedataParam in
// psp/pspsdk/src/utility/psputility_savedata.h; NIDs: psp/pspsdk/src/utility/sceUtility.S.
#include "p3p3ds/hle/savedata.hpp"

#include "p3p3ds/hle/hle_modules.hpp"
#include "p3p3ds/kernel_state.hpp"
#include "p3p3ds/sfo.hpp"
#include "psprecomp/runtime.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <optional>
#include <string_view>
#include <unordered_set>

namespace fs = std::filesystem;

namespace p3p3ds::hle {
namespace {

// SceUtilitySavedataParam field offsets.
constexpr std::uint32_t kResult = 0x1C, kMode = 0x30, kGameName = 0x3C, kSaveName = 0x4C, kSaveNameList = 0x60,
                        kFileName = 0x64, kDataBuf = 0x74, kDataBufSize = 0x78, kDataSize = 0x7C, kSfoTitle = 0x80,
                        kSfoSavedataTitle = 0x100, kSfoDetail = 0x180, kSfoParental = 0x580, kIcon0 = 0x584, kIcon1 = 0x594,
                        kPic1 = 0x5A4, kSnd0 = 0x5B4, kMsFree = 0x5D0, kMsData = 0x5D4,
                        kUtilityData = 0x5D8;
// Results (hardware transcripts, pspautotests utility/savedata/*.expected).
constexpr std::uint32_t kResultCancel = 1u;              // list dialog closed without a choice
constexpr std::uint32_t kErrorLoadNoData = 0x80110307u;  // autoload.expected / loaddata.expected
constexpr std::uint32_t kErrorDeleteAccess = 0x80110345u; // DELETE_ACCESS_ERROR, uOFW utility_savedata.h
// [INFERRED] busy / wrong-state code for Init/Shutdown out of sequence.
constexpr std::uint32_t kErrorBadState = 0x80110001u;

enum Mode : std::uint32_t {
    AutoLoad = 0, AutoSave = 1, Load = 2, Save = 3, ListLoad = 4, ListSave = 5, ListDelete = 6, Sizes = 8, AutoDelete = 9, Delete = 10,
};

bool valid_path_component(std::string_view name) {
    // Keep separators, drive/stream syntax and host-normalized dot segments
    // out of paths built from the fixed-size guest fields.
    return name.empty() || (name.back() != '.' && name.back() != ' ' &&
        name.find_first_of("/\\:<>|\"?*") == std::string_view::npos &&
        std::none_of(name.begin(), name.end(), [](unsigned char c) { return c < 32u; }));
}

std::uint32_t bad_name_result(std::uint32_t mode) {
    // BAD_PARAMS values from uOFW include/utility/utility_savedata.h.
    switch (mode) {
    case AutoSave: case Save: case ListSave: return 0x80110388u;
    case ListDelete: case AutoDelete: case Delete: return 0x80110348u;
    case Sizes: return 0x801103C8u;
    default: return 0x80110308u;
    }
}

std::string guest_string(psprecomp::GuestMemory &m, std::uint32_t at, std::uint32_t max) {
    std::string s;
    for (std::uint32_t i = 0; i < max && m.contains(at + i, 1); ++i) {
        const auto c = m.load8(at + i);
        if (c == 0) break;
        s += static_cast<char>(c);
    }
    return s;
}
void put_guest_string(psprecomp::GuestMemory &m, std::uint32_t at, const std::string &s, std::uint32_t max) {
    for (std::uint32_t i = 0; i < max; ++i) m.store8(at + i, i < s.size() ? static_cast<std::uint8_t>(s[i]) : 0u);
}

// One sized read: an istreambuf_iterator pulled the file in small buffered
// pieces, each an SD request on the New 3DS (two ~110 ms frames when a save
// was loaded, longer than the sound buffer).
std::optional<std::vector<std::uint8_t>> read_whole_file(const fs::path &path) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) return std::nullopt;
    const std::streamoff size = in.tellg();
    if (size < 0) return std::nullopt;
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
    in.seekg(0);
    if (size > 0 && !in.read(reinterpret_cast<char *>(bytes.data()), size)) bytes.resize(static_cast<std::size_t>(std::max<std::streamsize>(in.gcount(), 0)));
    return bytes;
}

// PARAM.SFO of a save folder (p3p3ds/sfo.hpp): its string entries, nothing when unreadable.
std::map<std::string, std::string> read_sfo_strings(const fs::path &path) {
    return sfo::strings(read_whole_file(path).value_or(std::vector<std::uint8_t>{}));
}

fs::path with_suffix(fs::path path, const char *suffix) { return path += suffix; }

// Save files are replaced in steps, so that a save that fails or is cut off
// (battery, full card) leaves the old file: write <file>.tmp, move the old file
// to <file>.bak, move .tmp into place, remove .bak. One rename over the old file
// is not enough: libctru's archive_rename deletes the target first.
//
// If that stopped between the two moves, the old file is put back here. Call it
// before a save file is used.
const fs::path &restore_interrupted(const fs::path &path) {
    std::error_code ec;
    const auto backup = with_suffix(path, ".bak");
    if (!fs::exists(path, ec) && fs::is_regular_file(backup, ec)) fs::rename(backup, path, ec);
    return path;
}

bool replace_file(const fs::path &path, const std::vector<std::uint8_t> &bytes) {
    std::error_code ec;
    restore_interrupted(path);
    const auto fresh = with_suffix(path, ".tmp"), backup = with_suffix(path, ".bak");
    std::ofstream out(fresh, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    out.close(); // reports errors of the last flush
    if (!out || fs::file_size(fresh, ec) != bytes.size() || ec) { fs::remove(fresh, ec); return false; }
    const bool had_old = fs::exists(path, ec);
    if (had_old) {
        fs::remove(backup, ec); // left by a save that stopped at its last step
        fs::rename(path, backup, ec);
        if (ec) { fs::remove(fresh, ec); return false; }
    }
    fs::rename(fresh, path, ec);
    if (ec) { restore_interrupted(path); fs::remove(fresh, ec); return false; }
    if (had_old) fs::remove(backup, ec);
    return true;
}

void fold_ascii(std::string &name) {
    for (auto &c : name)
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
}

std::optional<std::unordered_set<std::string>> savedata_entries(const fs::path &root) {
    std::unordered_set<std::string> entries;
    std::error_code ec;
    for (fs::directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        const auto native = it->path().filename().native();
        if (native.empty() || native.back() == '.' || native.back() == ' ' ||
            std::any_of(native.begin(), native.end(), [](auto c) { return static_cast<unsigned int>(c) > 127u; }))
            return std::nullopt; // use normal filesystem lookup for unusual names
        std::string name(native.begin(), native.end());
        fold_ascii(name);
        entries.insert(std::move(name));
    }
    if (ec) return std::nullopt; // an incomplete listing cannot prove absence
    return entries;
}

SavedataSlot describe(const fs::path &root, const std::string &game, const std::string &name, const std::string &file) {
    SavedataSlot slot;
    slot.name = name;
    const fs::path dir = root / (game + name);
    std::error_code ec;
    slot.exists = fs::exists(restore_interrupted(dir / file), ec);
    if (slot.exists) {
        const auto sfo = read_sfo_strings(restore_interrupted(dir / "PARAM.SFO"));
        auto get = [&](const char *k) { const auto it = sfo.find(k); return it == sfo.end() ? std::string() : it->second; };
        slot.title = get("TITLE");
        slot.savedata_title = get("SAVEDATA_TITLE");
        slot.detail = get("SAVEDATA_DETAIL");
        slot.modified = fs::last_write_time(dir / file, ec);
    }
    return slot;
}

} // namespace

void register_savedata_module(psprecomp::Runtime &runtime, KernelState &kernel) {
    auto &sd = kernel.savedata();

    runtime.register_hle("sceUtility", 0x50C4CD57u, [&sd](psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) { // InitStart
        const auto p = ctx.gpr[4];
        if (sd.status_ != 0) { ctx.set_gpr(2, kErrorBadState); return; }
        if (!rt.memory().contains(p, 0x600)) { ctx.set_gpr(2, 0x80000023u); return; }
        sd.param_ = p;
        sd.mode_ = rt.memory().load32(p + kMode);
        sd.status_ = 1;
        sd.init_reported_ = sd.shutdown_reported_ = false;
        sd.waiting_ = false;
        sd.choice_ = -2;
        sd.dialog_.reset();
        sd.job_ticket_ = 0;
        sd.job_dialog_.reset();
        sd.job_load_.reset();
        sd.job_save_ = false;
        rt.event("savedata_init", {{"mode", sd.mode_}, {"param", p}});
        ctx.set_gpr(2, 0u);
    });

    runtime.register_hle("sceUtility", 0x8874DBE0u, [&sd](psprecomp::Runtime &, psprecomp::AllegrexContext &ctx) { // GetStatus
        // Hardware reports INIT and FINISHED once each before moving on.
        if (sd.status_ == 1) {
            if (sd.init_reported_) sd.status_ = 2;
            sd.init_reported_ = true;
        } else if (sd.status_ == 4) {
            if (sd.shutdown_reported_) sd.status_ = 0;
            else { sd.shutdown_reported_ = true; ctx.set_gpr(2, 4u); return; }
        }
        ctx.set_gpr(2, static_cast<std::uint32_t>(sd.status_));
    });

    runtime.register_hle("sceUtility", 0xD4B95FFBu, [&sd, &kernel](psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) { // Update
        ctx.set_gpr(2, 0u);
        if (sd.status_ != 2) return;
        auto &worker = kernel.io().worker();
        // A request's file work in flight: nothing changes until it is done.
        if (sd.job_ticket_ != 0u) {
            if (!worker.done(sd.job_ticket_)) return;
            sd.job_result_ = worker.take_result(sd.job_ticket_);
            sd.job_ticket_ = 0u;
        }
        auto &m = rt.memory();
        const auto p = sd.param_;
        const std::string game = guest_string(m, p + kGameName, 13);
        const std::string file = guest_string(m, p + kFileName, 13);
        std::string save = guest_string(m, p + kSaveName, 20);
        const bool list = sd.mode_ == ListLoad || sd.mode_ == ListSave || sd.mode_ == ListDelete;
        const bool deleting = sd.mode_ == ListDelete || sd.mode_ == AutoDelete || sd.mode_ == Delete;
        auto finish = [&](std::uint32_t result) {
            sd.job_dialog_.reset();
            sd.job_load_.reset();
            sd.job_save_ = false;
            m.store32(p + kResult, result);
            ++sd.operations_;
            rt.event("savedata_done", {{"mode", sd.mode_}, {"result", result}}, game + save);
            sd.status_ = 3;
            sd.waiting_ = false;
        };
        if (sd.mode_ != Sizes && (game.empty() || !valid_path_component(game) ||
            !valid_path_component(file) || (!list && (!valid_path_component(save) || (deleting && save.empty()))))) {
            finish(bad_name_result(sd.mode_));
            return;
        }

        if (list && !sd.dialog_) {
            SavedataDialog dialog;
            dialog.kind = sd.mode_ == ListLoad ? SavedataDialog::Kind::Load
                        : sd.mode_ == ListSave ? SavedataDialog::Kind::Save : SavedataDialog::Kind::Delete;
            dialog.game = game;
            std::vector<std::string> slot_names;
            const auto names = m.load32(p + kSaveNameList);
            for (std::uint32_t i = 0; names && i < 100 && m.contains(names + i * 20u, 20); ++i) {
                const auto name = guest_string(m, names + i * 20u, 20);
                if (name.empty()) break;
                if (!valid_path_component(name)) {
                    finish(bad_name_result(sd.mode_));
                    return;
                }
                slot_names.push_back(name);
            }
            if (slot_names.empty()) {
                if (!valid_path_component(save) || (deleting && save.empty())) {
                    finish(bad_name_result(sd.mode_));
                    return;
                }
                slot_names.push_back(save);
            }
            // Describing the slots reads the memory stick (a directory listing,
            // PARAM.SFO and the timestamps of each save): about 110 ms on the
            // New 3DS, so it runs on the host worker (inline without a thread).
            if (!sd.job_dialog_) {
                auto out = std::make_shared<SavedataDialog>(std::move(dialog));
                sd.job_ticket_ = worker.submit([out, slot_names, root = sd.root, game, file]() -> std::int64_t {
                    // The SD backend batches readdir. Use one listing for sparse
                    // slot lists and probe files only for possible matches. Long
                    // alphanumeric names cannot be filesystem 8.3 aliases.
                    const auto entries = slot_names.size() >= 3u ? savedata_entries(root) : std::nullopt;
                    out->slots.reserve(slot_names.size());
                    for (const auto &name : slot_names) {
                        std::string directory = game + name;
                        fold_ascii(directory);
                        if (entries && directory.size() > 12u &&
                            directory.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789") == std::string::npos &&
                            !entries->contains(directory)) {
                            SavedataSlot empty;
                            empty.name = name;
                            out->slots.push_back(std::move(empty));
                        } else {
                            out->slots.push_back(describe(root, game, name, file));
                        }
                    }
                    return 0;
                });
                sd.job_dialog_ = std::move(out);
                if (!worker.done(sd.job_ticket_)) return;
                (void)worker.take_result(sd.job_ticket_);
                sd.job_ticket_ = 0u;
            }
            dialog = std::move(*sd.job_dialog_);
            sd.job_dialog_.reset();
            dialog.focus = 0;
            sd.dialog_ = std::move(dialog);
            const bool nothing_to_load = sd.dialog_->kind != SavedataDialog::Kind::Save &&
                std::none_of(sd.dialog_->slots.begin(), sd.dialog_->slots.end(), [](const SavedataSlot &s) { return s.exists; });
            if (nothing_to_load) sd.choice_ = -3; // the system UI only reports that there is no data
            else if (sd.auto_choice) sd.choice_ = sd.auto_choice(*sd.dialog_);
            else sd.waiting_ = true;
            rt.event("savedata_dialog", {{"mode", sd.mode_}, {"slots", sd.dialog_->slots.size()}, {"waiting", sd.waiting_ ? 1u : 0u}});
        }
        if (sd.waiting_) return;

        std::uint32_t result = 0;
        if (list) {
            if (sd.choice_ == -3) result = kErrorLoadNoData;
            else if (sd.choice_ < 0 || sd.choice_ >= static_cast<int>(sd.dialog_->slots.size())) result = kResultCancel;
            else { save = sd.dialog_->slots[static_cast<std::size_t>(sd.choice_)].name; put_guest_string(m, p + kSaveName, save, 20); }
        }
        const fs::path dir = sd.root / (game + save);
        std::error_code ec;
        if (result == 0) {
            switch (sd.mode_) {
            case AutoLoad: case Load: case ListLoad: {
                if (!sd.job_load_) { // the file is read on the host worker
                    auto out = std::make_shared<std::optional<std::vector<std::uint8_t>>>();
                    sd.job_ticket_ = worker.submit([out, path = dir / file]() -> std::int64_t {
                        *out = read_whole_file(restore_interrupted(path));
                        return 0;
                    });
                    sd.job_load_ = out;
                    if (!worker.done(sd.job_ticket_)) return;
                    (void)worker.take_result(sd.job_ticket_);
                    sd.job_ticket_ = 0u;
                }
                const auto loaded = std::move(*sd.job_load_);
                sd.job_load_.reset();
                if (!loaded) { result = kErrorLoadNoData; break; }
                const std::vector<std::uint8_t> &bytes = *loaded;
                const auto cap = m.load32(p + kDataBufSize), buf = m.load32(p + kDataBuf);
                const auto n = static_cast<std::uint32_t>(std::min<std::size_t>(bytes.size(), cap));
                if (n && !m.contains(buf, n)) { result = bad_name_result(sd.mode_); break; } // LOAD_BAD_PARAMS: nothing was loaded
                if (n) m.copy_in(buf, std::span<const std::uint8_t>(bytes.data(), n));
                m.store32(p + kDataSize, n);
                break;
            }
            case AutoSave: case Save: case ListSave: {
                if (!sd.job_save_) {
                    // Guest data is copied here; the files are written on the
                    // host worker (about 250 KiB of save, icon and picture).
                    struct Out { fs::path path; std::vector<std::uint8_t> bytes; bool required; };
                    std::vector<Out> files;
                    auto grab = [&](const fs::path &path, std::uint32_t address, std::uint32_t size, bool required) {
                        if (size == 0 || !m.contains(address, size)) {
                            if (required) files.push_back({path, {}, true}); // reported as a write failure
                            return;
                        }
                        std::vector<std::uint8_t> bytes(size);
                        m.copy_out(address, bytes);
                        files.push_back({path, std::move(bytes), required});
                    };
                    grab(dir / file, m.load32(p + kDataBuf), m.load32(p + kDataSize), true);
                    const struct { std::uint32_t at; const char *name; } extras[] = {
                        {kIcon0, "ICON0.PNG"}, {kIcon1, "ICON1.PMF"}, {kPic1, "PIC1.PNG"}, {kSnd0, "SND0.AT3"}};
                    for (const auto &x : extras) grab(dir / x.name, m.load32(p + x.at), m.load32(p + x.at + 8), false);
                    const auto param = sfo::write({{"CATEGORY", "MS"}, {"SAVEDATA_DIRECTORY", game + save},
                                                   {"TITLE", guest_string(m, p + kSfoTitle, 0x80)},
                                                   {"SAVEDATA_TITLE", guest_string(m, p + kSfoSavedataTitle, 0x80)},
                                                   {"SAVEDATA_DETAIL", guest_string(m, p + kSfoDetail, 0x400)}},
                                                  {{"PARENTAL_LEVEL", m.load8(p + kSfoParental)}});
                    files.push_back({dir / "PARAM.SFO", param, false});
                    sd.job_ticket_ = worker.submit([dir, files = std::move(files)]() -> std::int64_t {
                        std::error_code ec;
                        fs::create_directories(dir, ec);
                        for (const auto &f : files) {
                            if (f.required && f.bytes.empty()) return 0x80110385; // [INFERRED] write failure
                            if (!replace_file(f.path, f.bytes) && f.required) return 0x80110385;
                        }
                        return 0;
                    });
                    sd.job_save_ = true;
                    if (!worker.done(sd.job_ticket_)) return;
                    result = static_cast<std::uint32_t>(worker.take_result(sd.job_ticket_));
                    sd.job_ticket_ = 0u;
                    break;
                }
                // Finished in an earlier Update: the ticket was taken above.
                result = static_cast<std::uint32_t>(sd.job_result_);
                break;
            }
            case Sizes: {
                // sizes.expected: clusterSize 0x8000, freeClusters capped at 0x7FFFF
                // ([INFERRED] cap), sizes in KB and as "N KB"/"N MB"/"N GB" strings.
                constexpr std::uint32_t kCluster = 0x8000;
                auto size_string = [](std::uint64_t kb) {
                    char s[8];
                    if (kb >= 1024u * 1024u) std::snprintf(s, sizeof s, "%u GB", static_cast<unsigned>(kb / (1024u * 1024u)));
                    else if (kb >= 1024u) std::snprintf(s, sizeof s, "%u MB", static_cast<unsigned>(kb / 1024u));
                    else std::snprintf(s, sizeof s, "%u KB", static_cast<unsigned>(kb));
                    return std::string(s);
                };
                auto clusters_of = [&](std::uint64_t bytes) { return static_cast<std::uint32_t>((bytes + kCluster - 1) / kCluster); };
                if (const auto free_info = m.load32(p + kMsFree); free_info && m.contains(free_info, 20)) {
                    fs::create_directories(sd.root, ec);
                    const auto avail = fs::space(sd.root, ec).available;
                    const auto clusters = static_cast<std::uint32_t>(std::min<std::uint64_t>(ec ? 0x7FFFFu : avail / kCluster, 0x7FFFFu));
                    m.store32(free_info, kCluster);
                    m.store32(free_info + 4, clusters);
                    m.store32(free_info + 8, clusters * (kCluster / 1024u));
                    put_guest_string(m, free_info + 12, size_string(static_cast<std::uint64_t>(clusters) * (kCluster / 1024u)), 8);
                }
                auto put_used = [&](std::uint32_t at, std::uint64_t bytes) { // SceUtilitySavedataUsedDataInfo
                    const auto clusters = clusters_of(bytes);
                    m.store32(at, clusters);
                    m.store32(at + 4, clusters * (kCluster / 1024u));
                    put_guest_string(m, at + 8, size_string(clusters * (kCluster / 1024u)), 8);
                    m.store32(at + 16, clusters * (kCluster / 1024u));
                    put_guest_string(m, at + 20, size_string(clusters * (kCluster / 1024u)), 8);
                };
                if (const auto need = m.load32(p + kUtilityData); need && m.contains(need, 28)) {
                    std::uint64_t bytes = m.load32(p + kDataSize);
                    for (const auto at : {kIcon0, kIcon1, kPic1, kSnd0}) bytes += m.load32(p + at + 8);
                    put_used(need, bytes + 0x1000); // + PARAM.SFO
                }
                if (const auto data = m.load32(p + kMsData); data && m.contains(data, 36 + 28)) {
                    const auto used_game = guest_string(m, data, 13);
                    const auto used_save = guest_string(m, data + 16, 20);
                    if (used_game.empty() || !valid_path_component(used_game) || !valid_path_component(used_save)) {
                        result = bad_name_result(sd.mode_);
                        break;
                    }
                    const fs::path existing = sd.root / (used_game + used_save);
                    std::uint64_t bytes = 0;
                    // Files only: file_size() reports a failure (a subdirectory, a file that vanished) as a huge number.
                    for (fs::directory_iterator it(existing, ec), end; !ec && it != end; it.increment(ec)) {
                        std::error_code size_ec;
                        if (!it->is_regular_file(size_ec)) continue;
                        const auto size = it->file_size(size_ec);
                        if (!size_ec) bytes += size;
                    }
                    if (bytes) put_used(data + 36, bytes);
                    else { result = kErrorLoadNoData; }
                }
                break;
            }
            case ListDelete: case AutoDelete: case Delete:
                if (!fs::exists(dir, ec)) { result = kErrorLoadNoData; break; }
                fs::remove_all(dir, ec);
                if (ec) result = kErrorDeleteAccess;
                break;
            default:
                rt.stop("sceUtilitySavedata mode " + std::to_string(sd.mode_) + " not implemented");
                return;
            }
        }
        finish(result);
        (void)kernel;
    });

    runtime.register_hle("sceUtility", 0x9790B33Cu, [&sd](psprecomp::Runtime &, psprecomp::AllegrexContext &ctx) { // ShutdownStart
        if (sd.status_ != 3) { ctx.set_gpr(2, kErrorBadState); return; }
        sd.status_ = 4;
        sd.shutdown_reported_ = false;
        ctx.set_gpr(2, 0u);
    });
}

} // namespace p3p3ds::hle
