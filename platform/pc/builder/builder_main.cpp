// P3P3DS Builder around pipeline.cpp. Portable: sdk/, work/ and output/ live
// next to the executable.
// Windows: a wizard (Win32, no external UI library);
// `P3P3DS-Builder.exe --cli --iso <iso> [--devkitpro <dir>] [--out <file>]
// [--jobs <n>] [--work <dir>]` runs the same build in a console.
// Linux and other POSIX hosts: console only, same options (`--cli` optional).
// `--import-save <save folder> --sd <SD card> [--replace]` brings a PSP or
// PPSSPP save to P3P3DS instead of building; `--export-save <P3P3DS save
// folder> --to <memory stick or SAVEDATA folder> [--replace]` takes one back
// (#20). The window's Saves tab does both.
// `--install-texture-pack <pack> --sd <SD card or folder>` and `--install-mod
// <mod> --iso <iso> --sd <SD card or folder>` run the mod tools in tools/ (Mods
// tab, mod_tools.hpp); the result goes to <SD card or folder>/p3p3ds/. Several mods
// go together: `--list-mods --sd <SD card or folder>` prints them, the lowest first,
// and `--arrange-mods <id,id,...|none> --iso <iso> --sd <SD card or folder>` keeps
// exactly the named ones in that order (#274).
// `--translation <id> --translation-package <unpacked folder> [--sd <SD card or
// folder>]` builds with a fan translation (translation.hpp); `--list-translations`
// prints the known ones.
// Update notice (update_check.hpp): the window shows a banner; the Linux
// console prints one line at the end of a run (#171). `--check-update` prints
// the check alone; `--no-update-check` / P3P3DS_NO_UPDATE_CHECK turn it off.
// `--progress-json` (any console mode, #173): JSON Lines on stdout for a
// launcher, human text on stderr (progress_json.hpp).
#include "mod_tools.hpp"
#include "pipeline.hpp"
#include "progress_json.hpp"
#include "save_import.hpp"
#include "update_check.hpp"

#ifdef _WIN32
#include "fun_facts.hpp"
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>
#include <winhttp.h>

#include "post_owned.hpp"
#else
#include <cerrno>
#include <fcntl.h>
#include <mutex>
#include <optional>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
extern char **environ;
#endif

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

namespace fs = std::filesystem;
using namespace p3p3ds::builder;

namespace {

Settings default_settings(const fs::path &exe_dir) {
    Settings s;
    s.sdk = exe_dir / "sdk";
    s.tools = exe_dir / "tools";
    s.work = exe_dir / "work";
    s.output = exe_dir / "output" / "p3p3ds.3dsx";
    s.devkitpro = Pipeline::find_devkitpro();
    return s;
}

// Where a console run writes (#173). Human text goes to stdout, or to stderr
// with --progress-json, where stdout carries only JSON Lines events.
class Console {
public:
    void set_json(bool json) { json_ = json; }
    [[nodiscard]] bool json() const { return json_; }
    [[nodiscard]] std::FILE *text() const { return json_ ? stderr : stdout; }
    void event(const JsonObject &e) {
        if (!json_) return;
        const std::lock_guard lock(mutex_);
        std::fprintf(stdout, "%s\n", e.str().c_str());
        std::fflush(stdout);
    }
    void start(const char *mode) {
        event(json_event("start").add("protocol", kProgressProtocol)
                  .add("builder", version_string(builder_version())).add("mode", mode));
    }
    void update(const Update &u) { event(json_event("update").add("version", version_string(u.version)).add("page", u.page)); }

private:
    bool json_{};
    std::mutex mutex_;
};
Console con;

// A path for JSON: UTF-8 on every host (path::string() is the ANSI code page on Windows).
std::string utf8(const fs::path &p) {
    const auto s = p.u8string();
    return {s.begin(), s.end()};
}

// The result of one console mode; main() turns it into the `done` event.
struct Outcome {
    int code{};
    std::string error;                                     // user-facing, when code != 0
    std::string reason;                                    // short machine-readable cause, or ""
    std::vector<std::pair<std::string, std::variant<std::string, bool>>> fields; // added to `done` on success
};

void done(const Outcome &o) {
    auto e = json_event("done").add("ok", o.code == 0);
    if (o.code == 0) {
        for (const auto &[k, v] : o.fields) std::visit([&e, &k](const auto &value) { e.add(k, value); }, v);
    } else {
        e.add("error", o.error);
        if (!o.reason.empty()) e.add("reason", o.reason);
    }
    con.event(e);
}

Outcome failed(int code, std::string error, std::string reason = {}) {
    std::fprintf(con.text(), "FAILED: %s\n", error.c_str());
    return {code, std::move(error), std::move(reason), {}};
}

Outcome run_console(const Settings &s) {
    if (s.translation.empty() != s.translation_package.empty()) {
        const char *usage = "usage: --translation <id> --translation-package <unpacked folder> [--sd <SD card or folder>] [--replace]";
        std::fprintf(con.text(), "%s\n", usage);
        return {2, usage, "usage", {}};
    }
    const auto start = std::chrono::steady_clock::now();
    std::string last;
    Pipeline p(s, [&](const Progress &pr) {
        con.event(json_event("progress").add("step", pr.step).add("fraction", pr.fraction)
                      .add("eta_seconds", pr.eta_seconds < 0 ? -1.0 : std::round(pr.eta_seconds))
                      .add("done", pr.units_done).add("total", pr.units_total));
        if (pr.step != last || pr.units_done % 20 == 0) {
            std::fprintf(con.text(), "[%5.1f%%] %s %u/%u eta=%.0fs\n", pr.fraction * 100, pr.step.c_str(), pr.units_done,
                         pr.units_total, pr.eta_seconds);
            std::fflush(con.text());
            last = pr.step;
        }
    }, [](const std::string &l) {
        con.event(json_event("log").add("line", l));
        std::fprintf(con.text(), "%s\n", l.c_str());
        std::fflush(con.text());
    });
    try {
        p.run();
    } catch (const TargetOccupied &e) {
        return failed(1, std::string(e.what()) + " Add --replace to replace it; the old one is kept in a folder ending in .old.",
                      "occupied");
    } catch (const NoDevkitPro &e) {
        return failed(1, e.what(), "devkitpro");
    } catch (const std::exception &e) {
        return failed(1, e.what());
    }
    std::fprintf(con.text(), "OK in %.0f s: %s\n", std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count(),
                 s.output.string().c_str());
    return {0, {}, {}, {{"output", utf8(s.output)}}};
}

Outcome run_import(const fs::path &source, const fs::path &sd, bool replace) {
    if (source.empty() || sd.empty()) {
        std::fprintf(con.text(), "usage: --import-save <save folder> --sd <SD card> [--replace]\n");
        return {2, "usage: --import-save <save folder> --sd <SD card> [--replace]", "usage", {}};
    }
    try {
        const auto save = import_save(source, sd, replace);
        std::fprintf(con.text(), "Imported %s: %s\n%s\n", save.slot.c_str(), save.title.c_str(), save.detail.c_str());
        if (save.replaced) std::fprintf(con.text(), "The old save of this slot is in %s.old.\n", save.slot.c_str());
        return {0, {}, {}, {{"slot", save.slot}, {"title", save.title}, {"replaced", save.replaced}}};
    } catch (const SlotOccupied &e) {
        return failed(1, std::string(e.what()) + " Add --replace to replace it; the old save is kept in a folder ending in .old.",
                      "occupied");
    } catch (const std::exception &e) {
        return failed(1, e.what());
    }
}

Outcome run_export(const fs::path &source, const fs::path &to, bool replace) {
    if (source.empty() || to.empty()) {
        std::fprintf(con.text(), "usage: --export-save <P3P3DS save folder> --to <memory stick or SAVEDATA folder> [--replace]\n");
        return {2, "usage: --export-save <P3P3DS save folder> --to <memory stick or SAVEDATA folder> [--replace]", "usage", {}};
    }
    try {
        const auto save = export_save(source, to, replace);
        std::fprintf(con.text(), "Exported %s: %s\n%s\nto %s\n", save.slot.c_str(), save.title.c_str(), save.detail.c_str(),
                     utf8(save.folder).c_str());
        if (save.replaced) std::fprintf(con.text(), "The old save of this slot is in %s.old.\n", save.slot.c_str());
        return {0, {}, {}, {{"slot", save.slot}, {"title", save.title}, {"folder", utf8(save.folder)}, {"replaced", save.replaced}}};
    } catch (const SlotOccupied &e) {
        return failed(1, std::string(e.what()) + " Add --replace to replace it; the old save is kept in a folder ending in .old.",
                      "occupied");
    } catch (const std::exception &e) {
        return failed(1, e.what());
    }
}

// Console options of the Mods tab (#125).
struct ModRequest {
    fs::path texture_pack, mod, iso, sd, work;
    bool replace = false;
    unsigned max_size = 512;
    bool any() const { return !texture_pack.empty() || !mod.empty(); }
};

Outcome run_mod_install(const fs::path &exe_dir, const ModRequest &r) {
    if (r.sd.empty() || r.texture_pack.empty() == r.mod.empty() || (!r.mod.empty() && r.iso.empty())) {
        std::fprintf(con.text(),
                     "usage: --install-texture-pack <pack folder> --sd <SD card or folder> [--max-size <n>] [--replace]\n"
                     "       --install-mod <mod folder|mod.cpk> --iso <ULUS-10512.iso> --sd <SD card or folder> [--replace]\n"
                     "The result goes to <SD card or folder>/p3p3ds/ (made when missing).\n");
        return {2, "usage: --install-texture-pack or --install-mod needs --sd (and --iso for a mod)", "usage", {}};
    }
    const std::atomic<bool> never{false};
    try {
        // An installed launcher may live on a read-only AppImage mount.
        const fs::path tools = exe_dir / "tools";
        const fs::path work = (r.work.empty() ? exe_dir / "work" : r.work) / "mods";
        InstallOptions options;
        options.replace = r.replace;
        options.create_folder = true; // named on the command line: no question to ask
        options.max_size = r.max_size;
        const auto done = r.mod.empty() ? install_texture_pack(tools, r.texture_pack, r.sd, work, options, never)
                                        : install_mod(tools, r.mod, r.iso, r.sd, work, options, never);
        for (const auto &n : done.notes) {
            con.event(json_event("log").add("line", n));
            std::fprintf(con.text(), "%s\n", n.c_str());
        }
        if (done.created_folder) std::fprintf(con.text(), "Made the folder %s.\n", (r.sd / "p3p3ds").string().c_str());
        std::fprintf(con.text(), "%s\nInstalled in %s\n", done.summary.c_str(), done.target.string().c_str());
        if (done.replaced) std::fprintf(con.text(), "The previous one is in %s.old.\n", done.target.string().c_str());
        return {0, {}, {}, {{"output", utf8(done.target)}, {"summary", done.summary}, {"replaced", done.replaced}}};
    } catch (const TargetOccupied &e) {
        return failed(1, std::string(e.what()) + " Add --replace to replace it; the old one is kept in a folder ending in .old.",
                      "occupied");
    } catch (const std::exception &e) {
        return failed(1, e.what());
    }
}

// --list-mods and --arrange-mods <id,id,...|none> (#274).
Outcome run_mod_list(const fs::path &sd) {
    if (sd.empty()) return failed(2, "usage: --list-mods --sd <SD card or folder>", "usage");
    try {
        for (const auto &m : installed_mods(sd)) {
            con.event(json_event("mod").add("id", m.id).add("name", m.name).add("translation", m.translation));
            std::fprintf(con.text(), "%s  %s\n", m.id.empty() ? "-" : m.id.c_str(), m.name.c_str());
        }
        return {};
    } catch (const std::exception &e) {
        return failed(1, e.what());
    }
}

Outcome run_mod_arrange(const fs::path &exe_dir, const std::string &order, const ModRequest &r) {
    if (r.sd.empty() || order.empty() || (order != "none" && r.iso.empty()))
        return failed(2, "usage: --arrange-mods <id,id,...|none> --iso <ULUS-10512.iso> --sd <SD card or folder>", "usage");
    std::vector<std::string> ids;
    if (order != "none")
        for (std::size_t from = 0, to; from <= order.size(); from = to + 1) {
            to = std::min(order.find(',', from), order.size());
            ids.push_back(order.substr(from, to - from));
        }
    const std::atomic<bool> never{false};
    try {
        const auto done = arrange_mods(exe_dir / "tools", ids, r.iso, r.sd, (r.work.empty() ? exe_dir / "work" : r.work) / "mods", never);
        std::fprintf(con.text(), "%s\n", done.summary.c_str());
        return {0, {}, {}, {{"output", utf8(done.target)}, {"summary", done.summary}}};
    } catch (const std::exception &e) {
        return failed(1, e.what());
    }
}

// --check-update for a releases/latest response (`body`, "" when the request failed).
Outcome run_check_update(const std::string &body) {
    std::fprintf(con.text(), "%s\n", check_update_line(body, builder_version()).c_str());
    if (auto u = newer_release(body, builder_version())) con.update(*u);
    std::optional<std::string> latest = latest_release_tag(body);
    if (latest && !parse_version(*latest)) latest.reset();
    Outcome o;
    if (latest) o.fields.emplace_back("latest", *latest);
    return o;
}

// --list-translations: the catalog, for the launcher's choice (#180).
Outcome run_list_translations() {
    for (const auto &t : p3p3ds::profile::kTranslations) {
        con.event(json_event("translation").add("id", t.id).add("language", t.language).add("team", t.team)
                      .add("version", t.version).add("page", t.page));
        std::fprintf(con.text(), "%s  %s %s, %s  %s\n", t.id, t.language, t.version, t.team, t.page);
    }
    return {};
}

// Runs one console mode between the `start` and `done` events; `before_done`
// may add events of its own (the update notice).
template <class Run, class BeforeDone>
int run_mode(const char *mode, Run &&run, BeforeDone &&before_done) {
    con.start(mode);
    const Outcome o = run();
    before_done();
    done(o);
    return o.code;
}
template <class Run>
int run_mode(const char *mode, Run &&run) {
    return run_mode(mode, std::forward<Run>(run), [] {});
}

} // namespace

#ifdef _WIN32
namespace {

constexpr int kWidth = 620, kHeight = 500, kHeader = 64, kTop = kHeader + 30; // kTop: below the tabs
constexpr UINT WM_BUILD_PROGRESS = WM_APP + 1, WM_BUILD_LOG = WM_APP + 2, WM_BUILD_DONE = WM_APP + 3, WM_UPDATE_FOUND = WM_APP + 4,
               WM_MOD_DONE = WM_APP + 5;
constexpr UINT_PTR kFactTimer = 1;
enum Id : int {
    IdBack = 100, IdNext, IdCancel,
    IdIso, IdIsoBrowse, IdIsoStatus, IdDkp, IdDkpBrowse, IdDkpStatus, IdDkpLink, IdOut, IdOutBrowse, IdSdCheck, IdSdDrive,
    IdStep, IdBar, IdTime, IdFact, IdNextFact, IdLog, IdOpenFolder, IdUpdate, IdUpdateClose,
    IdTabs, IdSave, IdSaveBrowse, IdSaveSd, IdSaveSdBrowse, IdSaveImport, IdSaveExport,
    IdModSd, IdModSdBrowse, IdPack, IdPackBrowse, IdPackInstall, IdMod, IdModFolder, IdModCpk, IdModIso, IdModIsoBrowse,
    IdModInstall, IdOpenTools, IdModStatus,
};
enum Page { Welcome, Setup, Build, Finish, Import, Mods }; // Import, Mods: the second and third tab, the others: the first

// What a Mods tab worker posts back (WM_MOD_DONE).
struct ModOutcome {
    bool texture_pack{}, occupied{}, no_folder{};
    std::string error; // empty: done
    InstalledMod result;
};

struct App {
    HINSTANCE inst{};
    HWND wnd{};
    HFONT font{}, bold{}, title{};
    Page page{Welcome}, build_page{Welcome}; // build_page: where the first tab was left
    std::vector<std::pair<Page, HWND>> controls;
    HWND back{}, next{}, cancel{};
    HWND iso{}, iso_status{}, dkp{}, dkp_status{}, out{}, sd_check{}, sd_drive{};
    HWND step{}, bar{}, time{}, fact{}, log{}, finish_text{}, open_folder{};
    HWND update{}, update_close{};
    HWND tabs{}, save{}, save_sd{}, save_label{}, save_sd_label{}, save_export{}; // save_sd: export destination too
    HWND mod_sd{}, pack{}, pack_install{}, mod{}, mod_iso{}, mod_install{}, mod_status{};
    std::thread mod_worker;
    std::atomic<bool> mod_cancel{false};
    InstallOptions mod_options; // of the running install, for the follow-up questions
    bool mod_busy{};
    std::wstring update_page;
    fs::path exe_dir;
    std::unique_ptr<Pipeline> pipeline;
    std::thread worker;
    bool building{}, success{};
    std::string error;
    std::chrono::steady_clock::time_point started;
    unsigned fact_index{};
} app;

std::wstring widen(const std::string &s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<std::size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}
std::wstring text_of(HWND h) {
    std::wstring s(static_cast<std::size_t>(GetWindowTextLengthW(h)) + 1, L'\0');
    GetWindowTextW(h, s.data(), static_cast<int>(s.size()));
    s.resize(wcslen(s.c_str()));
    return s;
}

HWND add(Page page, const wchar_t *cls, const wchar_t *text, DWORD style, int x, int y, int w, int h, int id = 0, HFONT f = nullptr) {
    HWND c = CreateWindowExW(0, cls, text, WS_CHILD | style, x, y, w, h, app.wnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), app.inst, nullptr);
    SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(f ? f : app.font), TRUE);
    app.controls.emplace_back(page, c);
    return c;
}

bool exporting() { return SendMessageW(app.save_export, BM_GETCHECK, 0, 0) == BST_CHECKED; }

void show_page(Page p) {
    app.page = p;
    for (auto &[page, c] : app.controls) ShowWindow(c, page == p ? SW_SHOW : SW_HIDE);
    EnableWindow(app.back, p == Setup);
    ShowWindow(app.back, p == Mods ? SW_HIDE : SW_SHOW); // the Mods tab has its own buttons
    ShowWindow(app.next, p == Mods ? SW_HIDE : SW_SHOW);
    SetWindowTextW(app.next, p == Setup ? L"Build" : p == Finish ? L"Close" : p == Import ? (exporting() ? L"Export" : L"Import") : L"Next >");
    EnableWindow(app.next, p != Build);
    EnableWindow(app.tabs, p != Build && !app.mod_busy); // Cancel belongs to the running build or mod install
    SetWindowTextW(app.cancel, p == Build ? L"Cancel" : L"Exit");
    EnableWindow(app.cancel, p != Finish);
    InvalidateRect(app.wnd, nullptr, TRUE);
}

void validate() {
    const auto iso = fs::path(text_of(app.iso));
    const auto iso_problem = iso.empty() ? std::string("Choose your Persona 3 Portable ISO.") : Pipeline::check_iso(iso);
    SetWindowTextW(app.iso_status, iso_problem.empty() ? L"✔ Persona 3 Portable (ULUS-10512)" : widen(iso_problem).c_str());
    const auto dkp_problem = Pipeline::check_devkitpro(fs::path(text_of(app.dkp)));
    SetWindowTextW(app.dkp_status, dkp_problem.empty() ? L"✔ devkitPro with 3DS development tools" : widen(dkp_problem).c_str());
    EnableWindow(app.next, iso_problem.empty() && dkp_problem.empty() && !text_of(app.out).empty());
}

void fill_drives() {
    SendMessageW(app.sd_drive, CB_RESETCONTENT, 0, 0);
    const DWORD mask = GetLogicalDrives();
    for (int i = 0; i < 26; ++i) {
        if (!(mask & (1u << i))) continue;
        const wchar_t root[4] = {static_cast<wchar_t>(L'A' + i), L':', L'\\', 0};
        if (GetDriveTypeW(root) != DRIVE_REMOVABLE) continue;
        std::error_code ec;
        if (!exporting() && text_of(app.save_sd).empty() && fs::is_directory(fs::path(root) / "p3p3ds", ec)) SetWindowTextW(app.save_sd, root);
        if (text_of(app.mod_sd).empty() && fs::is_directory(fs::path(root) / "p3p3ds", ec)) SetWindowTextW(app.mod_sd, root);
        wchar_t label[64] = L"";
        GetVolumeInformationW(root, label, 64, nullptr, nullptr, nullptr, nullptr, 0);
        std::wstring item = std::wstring(root, 2) + L"  " + label;
        SendMessageW(app.sd_drive, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(item.c_str()));
    }
    SendMessageW(app.sd_drive, CB_SETCURSEL, 0, 0);
}

void next_fact() {
    constexpr unsigned n = sizeof kFunFacts / sizeof kFunFacts[0];
    SetWindowTextW(app.fact, kFunFacts[app.fact_index++ % n]);
}

std::wstring browse_file(const wchar_t *filter, bool save, const std::wstring &initial) {
    wchar_t buf[MAX_PATH] = L"";
    wcsncpy(buf, initial.c_str(), MAX_PATH - 1);
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof ofn;
    ofn.hwndOwner = app.wnd;
    ofn.lpstrFilter = filter;
    ofn.lpstrFile = buf;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = save ? OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST : OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    if (save) ofn.lpstrDefExt = L"3dsx";
    const BOOL ok = save ? GetSaveFileNameW(&ofn) : GetOpenFileNameW(&ofn);
    return ok ? std::wstring(buf) : std::wstring();
}
std::wstring browse_folder(const wchar_t *title) {
    BROWSEINFOW bi{};
    bi.hwndOwner = app.wnd;
    bi.lpszTitle = title;
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&bi);
    if (!pidl) return {};
    wchar_t buf[MAX_PATH];
    const bool ok = SHGetPathFromIDListW(pidl, buf);
    CoTaskMemFree(pidl);
    return ok ? std::wstring(buf) : std::wstring();
}

void validate_import() { EnableWindow(app.next, !text_of(app.save).empty() && !text_of(app.save_sd).empty()); }

void validate_mods() {
    const bool sd = !text_of(app.mod_sd).empty() && !app.mod_busy;
    EnableWindow(app.pack_install, sd && !text_of(app.pack).empty());
    EnableWindow(app.mod_install, sd && !text_of(app.mod).empty() && !text_of(app.mod_iso).empty());
}

void show_tab(int tab) {
    if (app.page != Import && app.page != Mods) app.build_page = app.page;
    if (tab == 1) {
        show_page(Import);
        validate_import();
    } else if (tab == 2) {
        if (text_of(app.mod_iso).empty()) SetWindowTextW(app.mod_iso, text_of(app.iso).c_str()); // the ISO of the first tab
        if (text_of(app.mod_sd).empty()) SetWindowTextW(app.mod_sd, text_of(app.save_sd).c_str());
        show_page(Mods);
        validate_mods();
    } else {
        show_page(app.build_page);
        if (app.page == Setup) validate();
    }
}

// The Saves tab in one direction: labels and the button.
void set_save_direction(bool to_psp) {
    SetWindowTextW(app.save_label, to_psp ? L"P3P3DS save, for example SD card\\p3p3ds\\ms0\\PSP\\SAVEDATA\\ULUS10512DATA00:"
                                          : L"Save folder, for example PSP\\SAVEDATA\\ULUS10512DATA00:");
    SetWindowTextW(app.save_sd_label, to_psp ? L"PSP memory stick, or PPSSPP's memstick folder (or its PSP\\SAVEDATA):"
                                             : L"SD card that P3P3DS is installed on:");
    SetWindowTextW(app.save, L"");
    SetWindowTextW(app.save_sd, L"");
    SetWindowTextW(app.next, to_psp ? L"Export" : L"Import");
    validate_import();
}

void start_export() {
    for (bool replace = false;; replace = true) {
        try {
            const auto save = export_save(text_of(app.save), text_of(app.save_sd), replace);
            std::wstring text = L"The save is ready for a PSP or PPSSPP:\n\n" + widen(save.title) + L"\n" + widen(save.detail) +
                                L"\n\nFolder: " + save.folder.wstring();
            if (save.replaced) text += L"\n\nThe old save of this slot is in the folder " + widen(save.slot) + L".old.";
            MessageBoxW(app.wnd, text.c_str(), L"Export a save", MB_OK | MB_ICONINFORMATION);
            return;
        } catch (const SlotOccupied &e) {
            const std::wstring text = widen(e.what()) + L"\n\nReplace it? The old save is kept in a folder ending in .old.";
            if (MessageBoxW(app.wnd, text.c_str(), L"Export a save", MB_YESNO | MB_DEFBUTTON2 | MB_ICONWARNING) != IDYES) return;
        } catch (const std::exception &e) {
            MessageBoxW(app.wnd, widen(e.what()).c_str(), L"Export a save", MB_OK | MB_ICONERROR);
            return;
        }
    }
}

void start_import() {
    if (exporting()) return start_export();
    for (bool replace = false;; replace = true) {
        try {
            const auto save = import_save(text_of(app.save), text_of(app.save_sd), replace);
            std::wstring text = L"The save is on your SD card:\n\n" + widen(save.title) + L"\n" + widen(save.detail);
            if (save.replaced) text += L"\n\nThe old save of this slot is in the folder " + widen(save.slot) + L".old.";
            MessageBoxW(app.wnd, text.c_str(), L"Import a save", MB_OK | MB_ICONINFORMATION);
            return;
        } catch (const SlotOccupied &e) {
            const std::wstring text = widen(e.what()) + L"\n\nReplace it? The old save is kept in a folder ending in .old.";
            if (MessageBoxW(app.wnd, text.c_str(), L"Import a save", MB_YESNO | MB_DEFBUTTON2 | MB_ICONWARNING) != IDYES) return;
        } catch (const std::exception &e) {
            MessageBoxW(app.wnd, widen(e.what()).c_str(), L"Import a save", MB_OK | MB_ICONERROR);
            return;
        }
    }
}

// Runs one Mods tab action on a worker thread; WM_MOD_DONE reports it.
void start_mod_install(bool texture_pack, InstallOptions options) {
    const fs::path tools = app.exe_dir / "tools", work = app.exe_dir / "work" / "mods";
    const fs::path sd = text_of(app.mod_sd), pack = text_of(app.pack), mod = text_of(app.mod), iso = text_of(app.mod_iso);
    if (app.mod_worker.joinable()) app.mod_worker.join();
    app.mod_options = options;
    app.mod_busy = true;
    app.mod_cancel = false;
    validate_mods();
    EnableWindow(app.tabs, FALSE);
    SetWindowTextW(app.cancel, L"Cancel");
    SetWindowTextW(app.mod_status, texture_pack ? L"Converting the texture pack for the 3DS. A large pack takes a few minutes..."
                                                : L"Comparing the mod with your ISO and preparing it...");
    const HWND wnd = app.wnd;
    app.mod_worker = std::thread([=] {
        auto out = std::make_unique<ModOutcome>();
        out->texture_pack = texture_pack;
        try {
            out->result = texture_pack ? install_texture_pack(tools, pack, sd, work, options, app.mod_cancel)
                                       : install_mod(tools, mod, iso, sd, work, options, app.mod_cancel);
        } catch (const NoP3P3DSFolder &e) {
            out->no_folder = true;
            out->error = e.what();
        } catch (const TargetOccupied &e) {
            out->occupied = true;
            out->error = e.what();
        } catch (const std::exception &e) {
            out->error = e.what();
        }
        post_owned(wnd, WM_MOD_DONE, std::move(out), Delivery::UntilWindowGone);
    });
}

void mod_done(std::unique_ptr<ModOutcome> o, InstallOptions options) {
    if (app.mod_worker.joinable()) app.mod_worker.join();
    app.mod_busy = false;
    EnableWindow(app.tabs, TRUE);
    SetWindowTextW(app.cancel, L"Exit");
    EnableWindow(app.cancel, TRUE);
    SetWindowTextW(app.mod_status, L"");
    validate_mods();
    const wchar_t *caption = o->texture_pack ? L"Install a texture pack" : L"Install a mod";
    if (o->no_folder) {
        const std::wstring text = widen(o->error) +
            L"\n\nIs this the right place? Create the p3p3ds folder here and install into it? "
            L"If this is not your 3DS SD card, copy the p3p3ds folder to the root of the card afterwards.";
        options.create_folder = true;
        if (MessageBoxW(app.wnd, text.c_str(), caption, MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION) == IDYES)
            start_mod_install(o->texture_pack, options);
        return;
    }
    if (o->occupied) {
        const std::wstring text = widen(o->error) + L"\n\nReplace it? The old one is kept in a folder ending in .old.";
        options.replace = true;
        if (MessageBoxW(app.wnd, text.c_str(), caption, MB_YESNO | MB_DEFBUTTON2 | MB_ICONWARNING) == IDYES)
            start_mod_install(o->texture_pack, options);
        return;
    }
    if (!o->error.empty()) {
        MessageBoxW(app.wnd, widen(o->error).c_str(), caption, MB_OK | MB_ICONERROR);
        return;
    }
    std::wstring text = std::wstring(o->texture_pack ? L"The texture pack is installed in\n" : L"The mod is installed in\n") +
                        o->result.target.wstring() + L"\n\n" + widen(o->result.summary);
    const std::wstring root = o->result.target.root_path().wstring();
    if (GetDriveTypeW(root.c_str()) != DRIVE_REMOVABLE)
        text += L"\n\n" + root + L" is not a removable drive: copy the p3p3ds folder from there to the root of your 3DS SD card.";
    if (o->result.replaced) text += L"\n\nThe previous one is in " + o->result.target.filename().wstring() + L".old.";
    if (!o->result.notes.empty()) {
        text += o->texture_pack ? L"\n\nTextures left out:" : L"\n\nFiles that could not be put in (the game keeps its own):";
        for (std::size_t i = 0; i < o->result.notes.size() && i < 8; ++i) text += L"\n" + widen(o->result.notes[i]);
        if (o->result.notes.size() > 8) text += L"\n... " + std::to_wstring(o->result.notes.size() - 8) + L" more";
    }
    MessageBoxW(app.wnd, text.c_str(), caption, MB_OK | (o->result.notes.empty() ? MB_ICONINFORMATION : MB_ICONWARNING));
}

void start_build() {
    Settings s;
    s.iso = fs::path(text_of(app.iso));
    s.devkitpro = fs::path(text_of(app.dkp));
    s.output = fs::path(text_of(app.out));
    s.sdk = app.exe_dir / "sdk";
    s.work = app.exe_dir / "work";
    std::wstring sd;
    if (SendMessageW(app.sd_check, BM_GETCHECK, 0, 0) == BST_CHECKED) sd = text_of(app.sd_drive).substr(0, 2);
    const HWND wnd = app.wnd;
    app.pipeline = std::make_unique<Pipeline>(
        s,
        [wnd](const Progress &p) { post_owned(wnd, WM_BUILD_PROGRESS, std::make_unique<Progress>(p)); },
        [wnd](const std::string &line) { post_owned(wnd, WM_BUILD_LOG, std::make_unique<std::string>(line)); });
    app.building = true;
    app.started = std::chrono::steady_clock::now();
    show_page(Build);
    next_fact();
    SetTimer(app.wnd, kFactTimer, 15000, nullptr);
    app.worker = std::thread([s, sd, wnd] {
        auto result = std::make_unique<std::string>();
        try {
            app.pipeline->run();
            if (!sd.empty()) {
                const fs::path root = fs::path(sd + L"\\");
                post_owned(wnd, WM_BUILD_PROGRESS, std::make_unique<Progress>(Progress{"Copying to the SD card", 1.0}));
                fs::create_directories(root / "3ds");
                fs::create_directories(root / "p3p3ds");
                fs::copy_file(s.output, root / "3ds" / "p3p3ds.3dsx", fs::copy_options::overwrite_existing);
                const fs::path iso_target = root / "p3p3ds" / s.iso.filename();
                std::error_code ec;
                if (!fs::exists(iso_target) || fs::file_size(iso_target, ec) != fs::file_size(s.iso, ec)) {
                    post_owned(wnd, WM_BUILD_PROGRESS,
                               std::make_unique<Progress>(Progress{"Copying the game image to the SD card (1.3 GB)", 1.0}));
                    fs::copy_file(s.iso, iso_target, fs::copy_options::overwrite_existing);
                }
            }
        } catch (const std::exception &e) {
            *result = e.what();
        }
        post_owned(wnd, WM_BUILD_DONE, std::move(result), Delivery::UntilWindowGone);
    });
}

std::wstring minutes(double seconds) {
    const int s = static_cast<int>(seconds + 0.5);
    wchar_t buf[32];
    swprintf(buf, 32, L"%d:%02d", s / 60, s % 60);
    return buf;
}

void create_controls() {
    const int left = 24, width = kWidth - 48;
    int y = kTop + 20;
    app.tabs = CreateWindowExW(0, WC_TABCONTROLW, L"", WS_CHILD | WS_VISIBLE, 8, kHeader + 6, kWidth - 16, 24, app.wnd,
                               reinterpret_cast<HMENU>(IdTabs), app.inst, nullptr);
    SendMessageW(app.tabs, WM_SETFONT, reinterpret_cast<WPARAM>(app.font), TRUE);
    int tab = 0;
    for (const wchar_t *name : {L"Build the game", L"Saves", L"Mods"}) {
        TCITEMW item{};
        item.mask = TCIF_TEXT;
        item.pszText = const_cast<wchar_t *>(name);
        SendMessageW(app.tabs, TCM_INSERTITEMW, static_cast<WPARAM>(tab++), reinterpret_cast<LPARAM>(&item));
    }
    // Welcome
    add(Welcome, L"STATIC", L"Welcome to the P3P3DS Builder", SS_LEFT, left, y, width, 28, 0, app.title);
    add(Welcome, L"STATIC",
        L"This wizard builds P3P3DS - Persona 3 Portable running natively on the New Nintendo 3DS - "
        L"from your own copy of the game (ULUS-10512).\n\n"
        L"It reads the game's executable from your ISO, translates it to native 3DS code and packages "
        L"p3p3ds.3dsx for the Homebrew Launcher. Nothing is downloaded; the Builder only asks GitHub whether a newer "
        L"version exists (start it with --no-update-check to turn that off).\n\n"
        L"You need: your Persona 3 Portable ISO, and devkitPro with the 3DS development tools installed. "
        L"The build takes about 5-15 minutes depending on your CPU.\n\n"
        L"The result contains code made from your game: it is for you only. Please do not share it.\n\n"
        L"P3P3DS (C) 2026-2027 enderlit (aka endercodezz) and contributors. Free software under the GNU GPL v3 or later, "
        L"WITHOUT ANY WARRANTY; LICENSE.txt has the terms, github.com/endercodezz/P3P3DS the source.\n"
        L"Persona 3 Portable © ATLUS. This project is not affiliated with ATLUS or SEGA.",
        SS_LEFT, left, y + 40, width, 290);
    // Import
    add(Import, L"STATIC",
        L"Continue on the New 3DS where you stopped on a PSP or in PPSSPP, or the other way round. Saves of the North "
        L"American version (ULUS-10512) work. Your original save is not changed.",
        SS_LEFT, left, y, width, 40);
    add(Import, L"BUTTON", L"From a PSP or PPSSPP to P3P3DS", BS_AUTORADIOBUTTON | WS_GROUP, left, y + 44, width / 2, 22, IdSaveImport);
    app.save_export = add(Import, L"BUTTON", L"From P3P3DS to a PSP or PPSSPP", BS_AUTORADIOBUTTON, left + width / 2, y + 44, width / 2, 22,
                          IdSaveExport);
    CheckRadioButton(app.wnd, IdSaveImport, IdSaveExport, IdSaveImport);
    app.save_label = add(Import, L"STATIC", L"Save folder, for example PSP\\SAVEDATA\\ULUS10512DATA00:", SS_LEFT, left, y + 80, width, 18);
    app.save = add(Import, L"EDIT", L"", WS_BORDER | ES_AUTOHSCROLL, left, y + 100, width - 100, 24, IdSave);
    add(Import, L"BUTTON", L"Browse...", BS_PUSHBUTTON, left + width - 92, y + 99, 92, 26, IdSaveBrowse);
    app.save_sd_label = add(Import, L"STATIC", L"SD card that P3P3DS is installed on:", SS_LEFT, left, y + 140, width, 18);
    app.save_sd = add(Import, L"EDIT", L"", WS_BORDER | ES_AUTOHSCROLL, left, y + 160, width - 100, 24, IdSaveSd);
    add(Import, L"BUTTON", L"Browse...", BS_PUSHBUTTON, left + width - 92, y + 159, 92, 26, IdSaveSdBrowse);
    // Mods (#125): front ends for tools\p3p-texpack.exe and tools\p3p-cpk.exe (mod_tools.hpp)
    add(Mods, L"STATIC",
        L"Install a texture pack or a mod for P3P3DS. It goes into the p3p3ds folder of your 3DS SD card, "
        L"or of any folder that you copy to the card later.",
        SS_LEFT, left, y, width, 34);
    add(Mods, L"STATIC", L"Install to (your 3DS SD card, or any folder):", SS_LEFT, left, y + 40, width, 18);
    app.mod_sd = add(Mods, L"EDIT", L"", WS_BORDER | ES_AUTOHSCROLL, left, y + 58, width - 100, 24, IdModSd);
    add(Mods, L"BUTTON", L"Browse...", BS_PUSHBUTTON, left + width - 92, y + 57, 92, 26, IdModSdBrowse);
    add(Mods, L"STATIC", L"Texture pack for PPSSPP (the folder with textures.ini):", SS_LEFT, left, y + 94, width, 18);
    app.pack = add(Mods, L"EDIT", L"", WS_BORDER | ES_AUTOHSCROLL, left, y + 112, width - 100, 24, IdPack);
    add(Mods, L"BUTTON", L"Browse...", BS_PUSHBUTTON, left + width - 92, y + 111, 92, 26, IdPackBrowse);
    app.pack_install = add(Mods, L"BUTTON", L"Install texture pack", BS_PUSHBUTTON, left + width - 170, y + 142, 170, 26, IdPackInstall);
    add(Mods, L"STATIC", L"Mod: its folder (the one with data inside), or its .cpk file:", SS_LEFT, left, y + 176, width, 18);
    app.mod = add(Mods, L"EDIT", L"", WS_BORDER | ES_AUTOHSCROLL, left, y + 194, width - 196, 24, IdMod);
    add(Mods, L"BUTTON", L"Folder...", BS_PUSHBUTTON, left + width - 188, y + 193, 92, 26, IdModFolder);
    add(Mods, L"BUTTON", L".cpk...", BS_PUSHBUTTON, left + width - 92, y + 193, 92, 26, IdModCpk);
    add(Mods, L"STATIC", L"Your Persona 3 Portable ISO (needed to install a mod):", SS_LEFT, left, y + 226, width, 18);
    app.mod_iso = add(Mods, L"EDIT", L"", WS_BORDER | ES_AUTOHSCROLL, left, y + 244, width - 100, 24, IdModIso);
    add(Mods, L"BUTTON", L"Browse...", BS_PUSHBUTTON, left + width - 92, y + 243, 92, 26, IdModIsoBrowse);
    add(Mods, L"BUTTON", L"Open tools folder", BS_PUSHBUTTON, left, y + 278, 150, 26, IdOpenTools);
    app.mod_status = add(Mods, L"STATIC", L"", SS_LEFT, left + 160, y + 274, width - 340, 34, IdModStatus);
    app.mod_install = add(Mods, L"BUTTON", L"Install mod", BS_PUSHBUTTON, left + width - 170, y + 278, 170, 26, IdModInstall);
    // Setup
    add(Setup, L"STATIC", L"Persona 3 Portable image (ULUS-10512, .iso):", SS_LEFT, left, y, width, 18);
    app.iso = add(Setup, L"EDIT", L"", WS_BORDER | ES_AUTOHSCROLL, left, y + 20, width - 100, 24, IdIso);
    add(Setup, L"BUTTON", L"Browse...", BS_PUSHBUTTON, left + width - 92, y + 19, 92, 26, IdIsoBrowse);
    app.iso_status = add(Setup, L"STATIC", L"", SS_LEFT, left, y + 48, width, 18, IdIsoStatus);
    y += 78;
    add(Setup, L"STATIC", L"devkitPro folder (with the 3DS development tools):", SS_LEFT, left, y, width, 18);
    app.dkp = add(Setup, L"EDIT", L"", WS_BORDER | ES_AUTOHSCROLL, left, y + 20, width - 100, 24, IdDkp);
    add(Setup, L"BUTTON", L"Browse...", BS_PUSHBUTTON, left + width - 92, y + 19, 92, 26, IdDkpBrowse);
    app.dkp_status = add(Setup, L"STATIC", L"", SS_LEFT, left, y + 48, width - 150, 18, IdDkpStatus);
    add(Setup, L"BUTTON", L"Get devkitPro...", BS_PUSHBUTTON, left + width - 140, y + 46, 140, 24, IdDkpLink);
    y += 82;
    add(Setup, L"STATIC", L"Save p3p3ds.3dsx to:", SS_LEFT, left, y, width, 18);
    app.out = add(Setup, L"EDIT", L"", WS_BORDER | ES_AUTOHSCROLL, left, y + 20, width - 100, 24, IdOut);
    add(Setup, L"BUTTON", L"Browse...", BS_PUSHBUTTON, left + width - 92, y + 19, 92, 26, IdOutBrowse);
    y += 60;
    app.sd_check = add(Setup, L"BUTTON", L"Also copy P3P3DS and the ISO to my SD card:", BS_AUTOCHECKBOX, left, y, 300, 22, IdSdCheck);
    app.sd_drive = add(Setup, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, left + 310, y, 160, 200, IdSdDrive);
    y += 30;
    wchar_t jobs[96];
    swprintf(jobs, 96, L"The build will use %u parallel compiler jobs on this PC.", Pipeline::automatic_jobs());
    add(Setup, L"STATIC", jobs, SS_LEFT, left, y, width, 18);
    // Build
    y = kTop + 20;
    app.step = add(Build, L"STATIC", L"Preparing", SS_LEFT, left, y, width, 20, IdStep, app.bold);
    app.bar = add(Build, PROGRESS_CLASSW, L"", 0, left, y + 26, width, 22, IdBar);
    SendMessageW(app.bar, PBM_SETRANGE32, 0, 1000);
    app.time = add(Build, L"STATIC", L"", SS_LEFT, left, y + 54, width, 18, IdTime);
    add(Build, L"BUTTON", L"Did you know?", BS_GROUPBOX, left, y + 84, width, 130);
    app.fact = add(Build, L"STATIC", L"", SS_LEFT, left + 14, y + 106, width - 28, 76, IdFact);
    add(Build, L"BUTTON", L"Another fact", BS_PUSHBUTTON, left + width - 124, y + 182, 110, 24, IdNextFact);
    app.log = add(Build, L"EDIT", L"", WS_BORDER | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL, left, y + 226, width, 80, IdLog);
    // Finish
    app.finish_text = add(Finish, L"STATIC", L"", SS_LEFT, left, y, width, 260);
    app.open_folder = add(Finish, L"BUTTON", L"Open output folder", BS_PUSHBUTTON, left, y + 270, 170, 28, IdOpenFolder);

    app.back = CreateWindowExW(0, L"BUTTON", L"< Back", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON, kWidth - 300, kHeight - 44, 86, 28, app.wnd,
                               reinterpret_cast<HMENU>(IdBack), app.inst, nullptr);
    app.next = CreateWindowExW(0, L"BUTTON", L"Next >", WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON, kWidth - 208, kHeight - 44, 86, 28, app.wnd,
                               reinterpret_cast<HMENU>(IdNext), app.inst, nullptr);
    app.cancel = CreateWindowExW(0, L"BUTTON", L"Exit", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON, kWidth - 108, kHeight - 44, 86, 28, app.wnd,
                                 reinterpret_cast<HMENU>(IdCancel), app.inst, nullptr);
    // Update banner (#67), hidden until a newer release is found.
    app.update = CreateWindowExW(0, L"BUTTON", L"", WS_CHILD | BS_PUSHBUTTON, left, kHeight - 44, 230, 28, app.wnd,
                                 reinterpret_cast<HMENU>(IdUpdate), app.inst, nullptr);
    app.update_close = CreateWindowExW(0, L"BUTTON", L"x", WS_CHILD | BS_PUSHBUTTON, left + 234, kHeight - 44, 28, 28, app.wnd,
                                       reinterpret_cast<HMENU>(IdUpdateClose), app.inst, nullptr);
    for (HWND b : {app.back, app.next, app.cancel, app.update, app.update_close})
        SendMessageW(b, WM_SETFONT, reinterpret_cast<WPARAM>(app.font), TRUE);

    // Defaults: the single ISO next to the builder, devkitPro guess, output folder next to the builder.
    for (const auto &e : fs::directory_iterator(app.exe_dir))
        if (e.path().extension() == ".iso") { SetWindowTextW(app.iso, e.path().wstring().c_str()); break; }
    SetWindowTextW(app.dkp, Pipeline::find_devkitpro().wstring().c_str());
    SetWindowTextW(app.out, (app.exe_dir / "output" / "p3p3ds.3dsx").wstring().c_str());
    fill_drives();
}

void paint_header(HDC dc) {
    RECT r{0, 0, kWidth, kHeader};
    HBRUSH white = CreateSolidBrush(RGB(255, 255, 255));
    FillRect(dc, &r, white);
    DeleteObject(white);
    RECT band{0, 0, 8, kHeader};
    HBRUSH blue = CreateSolidBrush(RGB(30, 70, 160));
    FillRect(dc, &band, blue);
    DeleteObject(blue);
    SetBkMode(dc, TRANSPARENT);
    SelectObject(dc, app.bold);
    SetTextColor(dc, RGB(20, 20, 20));
    static const wchar_t *titles[] = {L"P3P3DS Builder", L"Your game and tools", L"Building P3P3DS", L"Finished", L"Saves", L"Mods"};
    static const wchar_t *subtitles[] = {L"Persona 3 Portable for New Nintendo 3DS", L"Choose the ISO, devkitPro and where to save the result",
                                         L"Translating and compiling the game code for the 3DS", L"Your build",
                                         L"Move your progress between a PSP or PPSSPP and P3P3DS", L"Texture packs and mods for P3P3DS"};
    TextOutW(dc, 24, 14, titles[app.page], static_cast<int>(wcslen(titles[app.page])));
    SelectObject(dc, app.font);
    SetTextColor(dc, RGB(80, 80, 80));
    TextOutW(dc, 36, 36, subtitles[app.page], static_cast<int>(wcslen(subtitles[app.page])));
    HPEN pen = CreatePen(PS_SOLID, 1, RGB(200, 200, 200));
    SelectObject(dc, pen);
    MoveToEx(dc, 0, kHeader, nullptr);
    LineTo(dc, kWidth, kHeader);
    MoveToEx(dc, 0, kHeight - 58, nullptr);
    LineTo(dc, kWidth, kHeight - 58);
    DeleteObject(pen);
}

LRESULT CALLBACK wnd_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        paint_header(dc);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_CTLCOLORSTATIC: {
        HDC dc = reinterpret_cast<HDC>(wp);
        SetBkMode(dc, TRANSPARENT);
        const HWND c = reinterpret_cast<HWND>(lp);
        const std::wstring t = (c == app.iso_status || c == app.dkp_status) ? text_of(c) : std::wstring();
        if (!t.empty()) SetTextColor(dc, t[0] == L'✔' ? RGB(0, 120, 40) : RGB(180, 30, 30));
        return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_BTNFACE));
    }
    case WM_NOTIFY: {
        const auto *n = reinterpret_cast<const NMHDR *>(lp);
        if (n->idFrom == IdTabs && n->code == TCN_SELCHANGE) show_tab(static_cast<int>(SendMessageW(app.tabs, TCM_GETCURSEL, 0, 0)));
        return 0;
    }
    case WM_COMMAND: {
        const int id = LOWORD(wp);
        if (id == IdNext) {
            if (app.page == Welcome) { show_page(Setup); validate(); }
            else if (app.page == Setup) start_build();
            else if (app.page == Finish) DestroyWindow(h);
            else if (app.page == Import) start_import();
        } else if (id == IdBack && app.page == Setup) {
            show_page(Welcome);
        } else if (id == IdCancel) {
            if (app.building) { app.pipeline->cancel(); EnableWindow(app.cancel, FALSE); }
            else if (app.mod_busy) { app.mod_cancel = true; EnableWindow(app.cancel, FALSE); }
            else DestroyWindow(h);
        } else if (id == IdModSdBrowse) {
            const auto f = browse_folder(L"Choose your 3DS SD card, or a folder to copy to it later");
            if (!f.empty()) SetWindowTextW(app.mod_sd, f.c_str());
        } else if (id == IdPackBrowse) {
            const auto f = browse_folder(L"Choose the texture pack's folder (it contains textures.ini)");
            if (!f.empty()) SetWindowTextW(app.pack, f.c_str());
        } else if (id == IdModFolder) {
            const auto f = browse_folder(L"Choose the mod's folder (the one with data inside)");
            if (!f.empty()) SetWindowTextW(app.mod, f.c_str());
        } else if (id == IdModCpk) {
            const auto f = browse_file(L"CPK archive (*.cpk)\0*.cpk\0All files\0*.*\0", false, text_of(app.mod));
            if (!f.empty()) SetWindowTextW(app.mod, f.c_str());
        } else if (id == IdModIsoBrowse) {
            const auto f = browse_file(L"PSP disc image (*.iso)\0*.iso\0All files\0*.*\0", false, text_of(app.mod_iso));
            if (!f.empty()) SetWindowTextW(app.mod_iso, f.c_str());
        } else if ((id == IdPackInstall || id == IdModInstall) && !app.mod_busy) {
            start_mod_install(id == IdPackInstall, InstallOptions{});
        } else if (id == IdOpenTools) {
            ShellExecuteW(h, L"open", (app.exe_dir / "tools").wstring().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        } else if ((id == IdModSd || id == IdPack || id == IdMod || id == IdModIso) && HIWORD(wp) == EN_CHANGE && app.page == Mods) {
            validate_mods();
        } else if ((id == IdSaveImport || id == IdSaveExport) && HIWORD(wp) == BN_CLICKED) {
            set_save_direction(id == IdSaveExport);
        } else if (id == IdSaveBrowse) {
            const auto f = browse_folder(exporting() ? L"Choose the save's folder on the SD card: p3p3ds\\ms0\\PSP\\SAVEDATA\\ULUS10512DATA.."
                                                     : L"Choose the save's folder, for example ULUS10512DATA00");
            if (!f.empty()) SetWindowTextW(app.save, f.c_str());
        } else if (id == IdSaveSdBrowse) {
            const auto f = browse_folder(exporting() ? L"Choose the PSP memory stick, or PPSSPP's memstick folder"
                                                     : L"Choose the SD card that P3P3DS is installed on");
            if (!f.empty()) SetWindowTextW(app.save_sd, f.c_str());
        } else if ((id == IdSave || id == IdSaveSd) && HIWORD(wp) == EN_CHANGE && app.page == Import) {
            validate_import();
        } else if (id == IdIsoBrowse) {
            const auto f = browse_file(L"PSP disc image (*.iso)\0*.iso\0All files\0*.*\0", false, text_of(app.iso));
            if (!f.empty()) SetWindowTextW(app.iso, f.c_str());
        } else if (id == IdDkpBrowse) {
            const auto f = browse_folder(L"Choose the devkitPro folder (contains devkitARM, libctru, tools)");
            if (!f.empty()) SetWindowTextW(app.dkp, f.c_str());
        } else if (id == IdOutBrowse) {
            const auto f = browse_file(L"3DS homebrew (*.3dsx)\0*.3dsx\0", true, text_of(app.out));
            if (!f.empty()) SetWindowTextW(app.out, f.c_str());
        } else if (id == IdDkpLink) {
            ShellExecuteW(h, L"open", L"https://devkitpro.org/wiki/Getting_Started", nullptr, nullptr, SW_SHOWNORMAL);
        } else if (id == IdUpdate) {
            ShellExecuteW(h, L"open", app.update_page.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        } else if (id == IdUpdateClose) {
            ShowWindow(app.update, SW_HIDE);
            ShowWindow(app.update_close, SW_HIDE);
        } else if (id == IdNextFact) {
            next_fact();
        } else if (id == IdOpenFolder) {
            const auto dir = fs::path(text_of(app.out)).parent_path();
            ShellExecuteW(h, L"open", dir.wstring().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        } else if ((id == IdIso || id == IdDkp || id == IdOut) && HIWORD(wp) == EN_CHANGE && app.page == Setup) {
            validate();
        }
        return 0;
    }
    case WM_TIMER:
        if (wp == kFactTimer) next_fact();
        return 0;
    case WM_BUILD_PROGRESS: {
        std::unique_ptr<Progress> p(reinterpret_cast<Progress *>(lp));
        std::wstring step = widen(p->step);
        if (p->units_total) step += L"  (" + std::to_wstring(p->units_done) + L" / " + std::to_wstring(p->units_total) + L" files)";
        SetWindowTextW(app.step, step.c_str());
        SendMessageW(app.bar, PBM_SETPOS, static_cast<WPARAM>(p->fraction * 1000), 0);
        const double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - app.started).count();
        std::wstring t = L"Elapsed " + minutes(elapsed);
        if (p->eta_seconds >= 0) t += L"   ·   about " + minutes(p->eta_seconds) + L" left for compiling";
        SetWindowTextW(app.time, t.c_str());
        return 0;
    }
    case WM_BUILD_LOG: {
        std::unique_ptr<std::string> line(reinterpret_cast<std::string *>(lp));
        const std::wstring w = widen(*line) + L"\r\n";
        const int n = GetWindowTextLengthW(app.log);
        SendMessageW(app.log, EM_SETSEL, n, n);
        SendMessageW(app.log, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(w.c_str()));
        return 0;
    }
    case WM_UPDATE_FOUND: {
        std::unique_ptr<Update> update(reinterpret_cast<Update *>(lp));
        app.update_page = widen(update->page);
        const std::wstring label = L"Update: Builder " + widen(version_string(update->version)) + L" is available";
        SetWindowTextW(app.update, label.c_str());
        ShowWindow(app.update, SW_SHOW);
        ShowWindow(app.update_close, SW_SHOW);
        return 0;
    }
    case WM_MOD_DONE:
        mod_done(std::unique_ptr<ModOutcome>(reinterpret_cast<ModOutcome *>(lp)), app.mod_options);
        return 0;
    case WM_BUILD_DONE: {
        std::unique_ptr<std::string> err(reinterpret_cast<std::string *>(lp));
        if (app.worker.joinable()) app.worker.join();
        KillTimer(h, kFactTimer);
        app.building = false;
        const double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - app.started).count();
        std::wstring text;
        if (err->empty()) {
            text = L"P3P3DS is ready (built in " + minutes(elapsed) + L").\n\n" + text_of(app.out) +
                   L"\n\nTo play on your New 3DS, put on the SD card:\n"
                   L"    \\3ds\\p3p3ds.3dsx\n"
                   L"    \\p3p3ds\\<your game>.iso\n"
                   L"and start P3P3DS from the Homebrew Launcher.\n\n"
                   L"Keep this file to yourself: it contains code made from your copy of the game.";
            ShowWindow(app.open_folder, SW_SHOW);
        } else {
            text = L"The build stopped.\n\n" + widen(*err) + L"\n\nDetails are in the work folder next to the builder.";
        }
        show_page(Finish);
        SetWindowTextW(app.finish_text, text.c_str());
        if (!err->empty()) ShowWindow(app.open_folder, SW_HIDE);
        return 0;
    }
    case WM_CLOSE:
        if (app.building) { app.pipeline->cancel(); return 0; }
        if (app.mod_busy) { app.mod_cancel = true; return 0; }
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    default:
        return DefWindowProcW(h, msg, wp, lp);
    }
}

// GET `url` with WinHTTP (system DLL; the Builder stays statically linked
// against system DLLs only). Empty on any failure; 5 s timeouts; at most 1 MiB.
std::string http_get(const std::wstring &url) {
    wchar_t host[256], path[2048];
    URL_COMPONENTS parts{};
    parts.dwStructSize = sizeof parts;
    parts.lpszHostName = host;
    parts.dwHostNameLength = 256;
    parts.lpszUrlPath = path;
    parts.dwUrlPathLength = 2048;
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &parts)) return {};
    const std::wstring agent = L"P3P3DS-Builder/" + widen(version_string(builder_version()));
    std::string body;
    HINTERNET session = WinHttpOpen(agent.c_str(), WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    HINTERNET connection = session ? WinHttpConnect(session, host, parts.nPort, 0) : nullptr;
    HINTERNET request = connection ? WinHttpOpenRequest(connection, L"GET", path, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                                        parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0)
                                   : nullptr;
    if (session) WinHttpSetTimeouts(session, 5000, 5000, 5000, 5000);
    DWORD status = 0, size = sizeof status;
    if (request && WinHttpSendRequest(request, L"Accept: application/vnd.github+json\r\n", static_cast<DWORD>(-1), WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(request, nullptr) &&
        WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &size,
                            WINHTTP_NO_HEADER_INDEX) &&
        status == 200) {
        char buffer[8192];
        DWORD read = 0;
        while (body.size() < (1u << 20) && WinHttpReadData(request, buffer, sizeof buffer, &read) && read > 0) body.append(buffer, read);
    }
    if (request) WinHttpCloseHandle(request);
    if (connection) WinHttpCloseHandle(connection);
    if (session) WinHttpCloseHandle(session);
    return body;
}

bool update_check_enabled(int argc, wchar_t **argv) {
    for (int i = 1; i < argc; ++i)
        if (std::wstring(argv[i]) == L"--no-update-check") return false;
    return !update_check_disabled_by(std::getenv(kNoUpdateCheckEnv));
}

// Asks GitHub for the latest release on a detached thread (a slow network
// must not hold up closing the window) and posts WM_UPDATE_FOUND if it is newer.
void start_update_check(HWND wnd) {
    const char *override_url = std::getenv(kUpdateUrlEnv);
    const std::wstring url = widen(override_url && override_url[0] ? override_url : kLatestReleaseUrl);
    std::thread([wnd, url] {
        const std::string body = http_get(url);
        if (auto update = newer_release(body, builder_version())) {
            post_owned(wnd, WM_UPDATE_FOUND, std::make_unique<Update>(std::move(*update)));
        }
    }).detach();
}

int run_cli(int argc, wchar_t **argv) {
    // Keep a redirected stdout/stderr (file/pipe); otherwise write to the parent
    // console (stderr carries the human text with --progress-json).
    auto redirected = [](DWORD which) {
        const HANDLE h = GetStdHandle(which);
        return h != nullptr && h != INVALID_HANDLE_VALUE && GetFileType(h) != FILE_TYPE_UNKNOWN;
    };
    const bool out_redirected = redirected(STD_OUTPUT_HANDLE), err_redirected = redirected(STD_ERROR_HANDLE);
    if (!out_redirected) {
        if (!AttachConsole(ATTACH_PARENT_PROCESS)) AllocConsole();
        std::freopen("CONOUT$", "w", stdout);
        if (!err_redirected) std::freopen("CONOUT$", "w", stderr);
    } else if (!err_redirected && AttachConsole(ATTACH_PARENT_PROCESS)) { // never a new window here
        std::freopen("CONOUT$", "w", stderr);
    }
    fs::path save, sd, exported, to;
    bool import = false, replace = false, mods = false, export_ = false;
    ModRequest mod;
    std::string arrange;
    bool arranging = false, listing = false;
    for (int i = 1; i < argc; ++i) {
        const std::wstring a = argv[i];
        if (a == L"--list-mods") listing = true;
        if (a == L"--arrange-mods") {
            arranging = true;
            if (i + 1 < argc) arrange = utf8(fs::path(argv[++i]));
            continue;
        }
        if (a == L"--progress-json") con.set_json(true);
        if (a == L"--import-save") import = true;
        if (a == L"--export-save") export_ = true;
        if (a == L"--install-texture-pack" || a == L"--install-mod") mods = true;
        if (a == L"--replace") replace = true;
        else if (a == L"--import-save" && i + 1 < argc) save = argv[++i];
        else if (a == L"--export-save" && i + 1 < argc) exported = argv[++i];
        else if (a == L"--to" && i + 1 < argc) to = argv[++i];
        else if (a == L"--sd" && i + 1 < argc) sd = argv[++i];
        else if (a == L"--install-texture-pack" && i + 1 < argc) mod.texture_pack = argv[++i];
        else if (a == L"--install-mod" && i + 1 < argc) mod.mod = argv[++i];
        else if (a == L"--iso" && i + 1 < argc) mod.iso = argv[++i];
        else if (a == L"--work" && i + 1 < argc) mod.work = argv[++i];
        else if (a == L"--max-size" && i + 1 < argc) mod.max_size = static_cast<unsigned>(_wtoi(argv[++i]));
    }
    for (int i = 1; i < argc; ++i)
        if (std::wstring(argv[i]) == L"--check-update") { // the wizard's check, printed
            const char *override_url = std::getenv(kUpdateUrlEnv);
            const std::string body = http_get(widen(override_url && override_url[0] ? override_url : kLatestReleaseUrl));
            return run_mode("check-update", [&] { return run_check_update(body); });
        }
    for (int i = 1; i < argc; ++i)
        if (std::wstring(argv[i]) == L"--list-translations") return run_mode("list-translations", run_list_translations);
    mod.sd = sd;
    if (listing) return run_mode("list-mods", [&] { return run_mod_list(sd); });
    if (arranging) return run_mode("arrange-mods", [&] { return run_mod_arrange(app.exe_dir, arrange, mod); });
    if (mods) {
        mod.replace = replace;
        return run_mode(mod.mod.empty() ? "install-texture-pack" : "install-mod", [&] { return run_mod_install(app.exe_dir, mod); });
    }
    if (import) return run_mode("import-save", [&] { return run_import(save, sd, replace); });
    if (export_) return run_mode("export-save", [&] { return run_export(exported, to, replace); });
    Settings s = default_settings(app.exe_dir);
    for (int i = 1; i + 1 < argc; ++i) {
        const std::wstring a = argv[i];
        if (a == L"--iso") s.iso = argv[++i];
        else if (a == L"--devkitpro") s.devkitpro = argv[++i];
        else if (a == L"--out") s.output = argv[++i];
        else if (a == L"--jobs") s.jobs = static_cast<unsigned>(_wtoi(argv[++i]));
        else if (a == L"--work") s.work = argv[++i];
        else if (a == L"--translation") s.translation = utf8(fs::path(argv[++i]));
        else if (a == L"--translation-package") s.translation_package = argv[++i];
    }
    s.sd = sd;
    s.replace = replace;
    return run_mode("build", [&] { return run_console(s); });
}

} // namespace

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int show) {
    app.inst = inst;
    wchar_t self[MAX_PATH];
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    app.exe_dir = fs::path(self).parent_path();
    int argc = 0;
    wchar_t **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    for (int i = 1; i < argc; ++i)
        for (const wchar_t *console : {L"--cli", L"--import-save", L"--export-save", L"--install-texture-pack", L"--install-mod",
                                       L"--list-mods", L"--arrange-mods", L"--check-update", L"--list-translations", L"--progress-json"})
            if (std::wstring(argv[i]) == console) return run_cli(argc, argv);
    for (int i = 1; i < argc; ++i)
        if (std::wstring(argv[i]) == L"--version") {
            const std::wstring text = L"P3P3DS Builder " + widen(version_string(builder_version()));
            MessageBoxW(nullptr, text.c_str(), L"P3P3DS Builder", MB_OK | MB_ICONINFORMATION);
            return 0;
        }

    SetProcessDPIAware();
    INITCOMMONCONTROLSEX icc{sizeof icc, ICC_PROGRESS_CLASS | ICC_STANDARD_CLASSES | ICC_TAB_CLASSES};
    InitCommonControlsEx(&icc);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    NONCLIENTMETRICSW ncm{};
    ncm.cbSize = sizeof ncm;
    SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof ncm, &ncm, 0);
    app.font = CreateFontIndirectW(&ncm.lfMessageFont);
    LOGFONTW lf = ncm.lfMessageFont;
    lf.lfWeight = FW_BOLD;
    app.bold = CreateFontIndirectW(&lf);
    lf.lfHeight = lf.lfHeight * 3 / 2;
    app.title = CreateFontIndirectW(&lf);

    WNDCLASSEXW wc{sizeof wc};
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = GetSysColorBrush(COLOR_BTNFACE);
    wc.lpszClassName = L"P3P3DSBuilder";
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    RegisterClassExW(&wc);
    RECT r{0, 0, kWidth, kHeight};
    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    AdjustWindowRect(&r, style, FALSE);
    app.wnd = CreateWindowExW(0, wc.lpszClassName, L"P3P3DS Builder", style, CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top,
                              nullptr, nullptr, inst, nullptr);
    create_controls();
    show_page(Welcome);
    ShowWindow(app.wnd, show);
    if (update_check_enabled(argc, argv)) start_update_check(app.wnd);
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        if (!IsDialogMessageW(app.wnd, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    if (app.worker.joinable()) { app.pipeline->cancel(); app.worker.join(); }
    if (app.mod_worker.joinable()) { app.mod_cancel = true; app.mod_worker.join(); }
    return 0;
}

#else // POSIX: console only

namespace {

// The latest release through the system's curl (#171): the Linux Builder is a
// static musl binary without a TLS library. Started without a shell; any
// failure (no curl, offline, an HTTP error, a 5 s timeout) gives "".
std::string curl_get(const std::string &url) {
    // Close-on-exec, so tools the Builder starts meanwhile do not keep the
    // pipe open; dup2 onto curl's stdout clears the flag there.
    int out[2];
#ifdef __APPLE__ // no pipe2
    if (pipe(out) != 0) return {};
    fcntl(out[0], F_SETFD, FD_CLOEXEC);
    fcntl(out[1], F_SETFD, FD_CLOEXEC);
#else
    if (pipe2(out, O_CLOEXEC) != 0) return {};
#endif
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_adddup2(&actions, out[1], STDOUT_FILENO);
    posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0);
    const std::string agent = "P3P3DS-Builder/" + version_string(builder_version());
    // https for GitHub; file for the CTest fixtures (P3P3DS_UPDATE_URL).
    const char *args[] = {"curl", "--silent", "--fail", "--location", "--max-time", "5", "--proto", "=https,file",
                          "--user-agent", agent.c_str(), "--header", "Accept: application/vnd.github+json",
                          "--url", url.c_str(), nullptr};
    pid_t pid = -1;
    const int spawned = posix_spawnp(&pid, "curl", &actions, nullptr, const_cast<char *const *>(args), environ);
    posix_spawn_file_actions_destroy(&actions);
    close(out[1]);
    std::string body;
    if (spawned == 0) {
        char buf[4096];
        ssize_t n;
        while (body.size() < (1u << 20) && ((n = read(out[0], buf, sizeof buf)) > 0 || (n < 0 && errno == EINTR)))
            if (n > 0) body.append(buf, static_cast<std::size_t>(n));
    }
    close(out[0]);
    int status = 0;
    if (spawned != 0 || waitpid(pid, &status, 0) != pid || !WIFEXITED(status) || WEXITSTATUS(status) != 0) return {};
    return body;
}

std::string update_url() {
    const char *override_url = std::getenv(kUpdateUrlEnv);
    return override_url && override_url[0] ? override_url : kLatestReleaseUrl;
}

// Asked on a detached thread while the Builder works; printed at the end of
// the run, and only if the answer is already there (never waits for it).
class UpdateNotice {
public:
    void start() {
        std::thread([state = state_, url = update_url()] {
            auto update = newer_release(curl_get(url), builder_version());
            std::lock_guard lock(state->mutex);
            state->update = std::move(update);
            state->done = true;
        }).detach();
    }
    void print_if_ready() const {
        std::lock_guard lock(state_->mutex);
        if (!state_->done || !state_->update) return;
        if (con.json()) con.update(*state_->update);
        else std::fprintf(stderr, "\n%s\n", update_notice(*state_->update).c_str());
    }
private:
    struct State { std::mutex mutex; bool done{}; std::optional<Update> update; };
    std::shared_ptr<State> state_ = std::make_shared<State>();
};

} // namespace

int main(int argc, char **argv) {
    // The Builder's own path, symlinks resolved: sdk/ and tools/ are next to it.
    std::error_code ec;
#ifdef __APPLE__
    fs::path self;
    std::uint32_t size = 0;
    _NSGetExecutablePath(nullptr, &size); // reports the size needed
    std::string exe(size, '\0');
    if (_NSGetExecutablePath(exe.data(), &size) == 0) self = fs::canonical(exe.c_str(), ec);
    else ec = std::make_error_code(std::errc::filename_too_long);
#else
    fs::path self = fs::read_symlink("/proc/self/exe", ec); // Linux; elsewhere fall back to argv[0]
#endif
    if (ec || self.empty()) self = fs::absolute(argv[0]);
    Settings s = default_settings(self.parent_path());
    fs::path save, sd, exported, to;
    bool import = false, replace = false, export_ = false;
    ModRequest mod;
    std::string arrange;
    bool listing = false;
    bool check_updates = !update_check_disabled_by(std::getenv(kNoUpdateCheckEnv));
    for (int i = 1; i < argc; ++i)
        if (std::string(argv[i]) == "--progress-json") con.set_json(true);
    // An option error with --progress-json still gives the launcher start and done.
    auto usage_error = [](const std::string &message) {
        std::fprintf(stderr, "%s\n", message.c_str());
        con.start("none");
        done({2, message, "usage", {}});
        return 2;
    };
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        const bool has_value = i + 1 < argc;
        if (a == "--cli" || a == "--progress-json") continue;
        if (a == "--no-update-check") { check_updates = false; continue; }
        if (a == "--check-update") { // the check alone, printed at once
            const std::string body = curl_get(update_url());
            return run_mode("check-update", [&] { return run_check_update(body); });
        }
        if (a == "--list-translations") return run_mode("list-translations", run_list_translations);
        if (a == "--replace") { replace = true; continue; }
        if (a == "--list-mods") { listing = true; continue; }
        if (a == "--version") {
            std::printf("P3P3DS Builder %s\n", version_string(builder_version()).c_str());
            return 0;
        }
        if (a == "--help" || a == "-h") {
            std::printf("usage: %s --iso <ULUS-10512.iso> [--devkitpro <dir>] [--out <file.3dsx>] [--jobs <n>] [--work <dir>]\n"
                        "           [--translation <id> --translation-package <unpacked folder> [--sd <SD card or folder>] [--replace]]\n"
                        "       %s --list-translations\n"
                        "       %s --import-save <save folder> --sd <SD card> [--replace]\n"
                        "       %s --export-save <P3P3DS save folder> --to <memory stick or SAVEDATA folder> [--replace]\n"
                        "       %s --install-texture-pack <pack folder> --sd <SD card or folder> [--max-size <n>] [--replace]\n"
                        "       %s --install-mod <mod folder|mod.cpk> --iso <ULUS-10512.iso> --sd <SD card or folder> [--replace]\n"
                        "       %s --list-mods --sd <SD card or folder>\n"
                        "       %s --arrange-mods <id,id,...|none> --iso <ULUS-10512.iso> --sd <SD card or folder>\n"
                        "       %s --check-update\n"
                        "--progress-json: JSON Lines events on stdout for a launcher, human text on stderr.\n"
                        "Mods go to <SD card or folder>/p3p3ds/; the tools themselves are in tools/ (p3p-texpack, p3p-cpk).\n"
                        "--list-mods prints the installed mods, the lowest first; of two that change one file the higher wins.\n"
                        "--arrange-mods keeps exactly the named ones in that order.\n"
                        "A newer Builder release is reported at the end of a run (needs curl); --no-update-check\n"
                        "or P3P3DS_NO_UPDATE_CHECK=1 turns that off.\n",
                        argv[0], argv[0], argv[0], argv[0], argv[0], argv[0], argv[0], argv[0], argv[0]);
            return 0;
        }
        if (!has_value || (a != "--iso" && a != "--devkitpro" && a != "--out" && a != "--jobs" && a != "--work" &&
                           a != "--import-save" && a != "--export-save" && a != "--to" && a != "--sd" && a != "--install-texture-pack" && a != "--install-mod" &&
                           a != "--arrange-mods" &&
                           a != "--max-size" && a != "--translation" && a != "--translation-package")) {
            return usage_error("unknown or incomplete option: " + a + " (see --help)");
        }
        const char *v = argv[++i];
        if (a == "--iso") s.iso = v;
        else if (a == "--devkitpro") s.devkitpro = v;
        else if (a == "--out") s.output = v;
        else if (a == "--work") s.work = v;
        else if (a == "--translation") s.translation = v;
        else if (a == "--translation-package") s.translation_package = v;
        else if (a == "--import-save") { save = v; import = true; }
        else if (a == "--export-save") { exported = v; export_ = true; }
        else if (a == "--to") to = v;
        else if (a == "--sd") sd = v;
        else if (a == "--install-texture-pack") mod.texture_pack = v;
        else if (a == "--install-mod") mod.mod = v;
        else if (a == "--arrange-mods") arrange = v;
        else if (a == "--max-size") mod.max_size = static_cast<unsigned>(std::strtoul(v, nullptr, 10));
        else s.jobs = static_cast<unsigned>(std::strtoul(v, nullptr, 10));
    }
    if (!mod.any() && !import && !export_ && !listing && arrange.empty() && s.iso.empty()) {
        return usage_error("--iso is required (see --help)");
    }
    UpdateNotice notice;
    if (check_updates) notice.start();
    const auto print_notice = [&] { if (check_updates) notice.print_if_ready(); };
    if (listing) return run_mode("list-mods", [&] { return run_mod_list(sd); }, print_notice);
    mod.iso = s.iso;
    mod.work = s.work;
    mod.sd = sd;
    if (!arrange.empty())
        return run_mode("arrange-mods", [&] { return run_mod_arrange(self.parent_path(), arrange, mod); }, print_notice);
    if (mod.any()) {
        mod.replace = replace;
        return run_mode(mod.mod.empty() ? "install-texture-pack" : "install-mod",
                        [&] { return run_mod_install(self.parent_path(), mod); }, print_notice);
    }
    if (import) return run_mode("import-save", [&] { return run_import(save, sd, replace); }, print_notice);
    if (export_) return run_mode("export-save", [&] { return run_export(exported, to, replace); }, print_notice);
    s.sd = sd;
    s.replace = replace;
    return run_mode("build", [&] { return run_console(s); }, print_notice);
}

#endif
