// See mod_tools.hpp.
#include "mod_tools.hpp"
#include "mod_paths.hpp"
#include "pipeline.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iterator>

namespace fs = std::filesystem;

namespace p3p3ds::builder {
namespace {

std::vector<std::string> read_lines(const fs::path &p) {
    std::ifstream in(p, std::ios::binary);
    std::vector<std::string> lines;
    for (std::string line; std::getline(in, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!line.empty()) lines.push_back(line);
    }
    return lines;
}

std::string tail(const std::vector<std::string> &lines, std::size_t n = 12) {
    std::string s;
    for (std::size_t i = lines.size() > n ? lines.size() - n : 0; i < lines.size(); ++i) s += lines[i] + "\n";
    return s;
}

// <destination>/p3p3ds; it is made only when the tool succeeded (put_in_place).
fs::path p3p3ds_folder(const fs::path &destination, const InstallOptions &options, InstalledMod &result) {
    std::error_code ec;
    if (destination.empty() || !fs::is_directory(destination, ec))
        throw std::runtime_error("The folder " + destination.string() + " does not exist.");
    const fs::path folder = destination / "p3p3ds";
    if (!fs::is_directory(folder, ec)) {
        if (!options.create_folder)
            throw NoP3P3DSFolder("There is no p3p3ds folder in " + destination.string() +
                                 ". P3P3DS makes it on the SD card when it first starts.");
        result.created_folder = true;
    }
    return folder;
}

bool occupied(const fs::path &target) {
    std::error_code ec;
    return fs::exists(target, ec) && !(fs::is_directory(target, ec) && fs::is_empty(target, ec));
}

// Inside bind/, so it goes wherever the folder goes and cannot describe another mod.
constexpr const char *kTranslationMarker = "translation.txt";

// `target` holds the translation that is being installed.
bool same_translation(const fs::path &target, const InstallOptions &options) {
    if (options.translation.empty()) return false;
    const auto marker = read_lines(target / kTranslationMarker);
    return !marker.empty() && marker.front() == options.translation;
}

// <destination>/p3p3ds/mods/bind; throws TargetOccupied when another mod is there.
void require_free(const fs::path &target, const InstallOptions &options) {
    if (occupied(target) && !options.replace && !same_translation(target, options))
        throw TargetOccupied("There is already a mod in " + target.string() + ".");
}

// Copies `from` (a folder) to <target>.new, then swaps it in; an occupied target
// becomes <target>.old (an older .old is deleted), or is deleted when `keep_old` is
// false: then <target>.old stays what it was. Returns whether <target>.old is the
// replaced folder. A full card or a Builder killed during the copy (the launcher's
// Cancel, #241) leaves the installed folder as it was.
bool put_in_place(const fs::path &from, const fs::path &target, bool keep_old = true) {
    const bool was_occupied = occupied(target);
    std::error_code ec;
    fs::path old = target, next = target;
    old += keep_old ? ".old" : ".previous";
    next += ".new";
    fs::remove_all(next);
    if (was_occupied) fs::remove_all(old, ec);
    fs::create_directories(target.parent_path());
    try {
        fs::copy(from, next, fs::copy_options::recursive);
    } catch (...) {
        fs::remove_all(next, ec);
        throw;
    }
    if (was_occupied)
        fs::rename(target, old);
    else
        fs::remove_all(target, ec); // an empty folder
    fs::rename(next, target, ec);
    if (ec) {
        const auto error = ec;
        if (was_occupied) fs::rename(old, target, ec);
        throw fs::filesystem_error("Cannot put the new folder in place", next, target, error);
    }
    if (was_occupied && !keep_old) fs::remove_all(old, ec);
    return was_occupied && keep_old;
}

fs::path fresh(const fs::path &dir) {
    fs::remove_all(dir);
    fs::create_directories(dir.parent_path());
    return dir;
}

} // namespace

fs::path mod_tool(const fs::path &tools_dir, const char *name) {
#ifdef _WIN32
    return tools_dir / (std::string(name) + ".exe");
#else
    return tools_dir / name;
#endif
}

fs::path require_tool(const fs::path &tools_dir, const char *name) {
    const fs::path exe = mod_tool(tools_dir, name);
    std::error_code ec;
    if (!fs::is_regular_file(exe, ec))
        throw std::runtime_error("The builder's tools folder has no " + exe.filename().string() + ": reinstall the builder.");
    return exe;
}

void check_mod_target(const fs::path &destination, const InstallOptions &options) {
    InstalledMod unused;
    require_free(p3p3ds_folder(destination, options, unused) / "mods" / "bind", options);
}

bool place_mod(const fs::path &out, const fs::path &target, const InstallOptions &options) {
    require_free(target, options);
    if (!options.translation.empty()) std::ofstream(out / kTranslationMarker, std::ios::binary) << options.translation << "\n";
    return put_in_place(out, target, !same_translation(target, options));
}

InstalledMod install_texture_pack(const fs::path &tools_dir, const fs::path &pack, const fs::path &destination, const fs::path &work,
                                  const InstallOptions &options, const std::atomic<bool> &cancel) {
    std::error_code ec;
    if (!fs::is_regular_file(pack / "textures.ini", ec))
        throw std::runtime_error("This folder has no textures.ini: choose the folder of a texture pack made for PPSSPP.");
    InstalledMod result;
    result.target = p3p3ds_folder(destination, options, result) / "textures";
    if (occupied(result.target) && !options.replace) throw TargetOccupied("There is already a texture pack in " + result.target.string() + ".");
    const fs::path exe = require_tool(tools_dir, "p3p-texpack");

    fs::create_directories(work);
    const fs::path out = fresh(work / "texpack");
    const fs::path log = work / "texpack.log";
    const int code = run_program({exe, "build", pack, out, "--max-size", std::to_string(options.max_size)}, log, cancel);
    const auto lines = read_lines(log);
    if (code != 0) throw std::runtime_error("p3p-texpack could not convert the pack:\n" + tail(lines));
    for (const auto &l : lines)
        if (l.rfind("skipped", 0) == 0) result.notes.push_back(l);
    if (!lines.empty()) result.summary = lines.back();
    result.replaced = put_in_place(out, result.target);
    return result;
}

InstalledMod install_mod(const fs::path &tools_dir, const fs::path &mod, const fs::path &iso, const fs::path &destination,
                         const fs::path &work, const InstallOptions &options, const std::atomic<bool> &cancel) {
    std::error_code ec;
    std::string ext = mod.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (!fs::is_directory(mod, ec) && !(fs::is_regular_file(mod, ec) && ext == ".cpk"))
        throw std::runtime_error("Choose the mod's folder (the one with data inside) or the mod's .cpk file.");
    if (const auto problem = Pipeline::check_iso(iso); !problem.empty()) throw std::runtime_error(problem);
    InstalledMod result;
    result.target = p3p3ds_folder(destination, options, result) / "mods" / "bind";
    require_free(result.target, options);
    const fs::path exe = require_tool(tools_dir, "p3p-cpk");

    fs::create_directories(work);
    const fs::path out = fresh(work / "bind");
    const fs::path log = work / "bind.log";
    std::vector<fs::path> argv{exe, "bind", out, mod, iso};
    for (const char *archive : profile::kBaseArchives) argv.emplace_back(archive);
    const int code = run_program(argv, log, cancel);
    const auto lines = read_lines(log);
    if (code != 0 && code != 1) throw std::runtime_error("p3p-cpk could not prepare the mod:\n" + tail(lines));
    for (const auto &l : lines)
        if (l.rfind("unresolved", 0) == 0 || l.rfind("ignored", 0) == 0) result.notes.push_back(l);
    if (!lines.empty()) result.summary = lines.back();
    if (!fs::is_directory(out, ec) || fs::is_empty(out, ec))
        throw std::runtime_error("The mod changes nothing in the game's archives:\n" + tail(lines));
    result.replaced = place_mod(out, result.target, options);
    return result;
}

} // namespace p3p3ds::builder
