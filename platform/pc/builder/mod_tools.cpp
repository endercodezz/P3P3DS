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

fs::path p3p3ds_folder(const fs::path &sd) {
    std::error_code ec;
    if (!fs::is_directory(sd / "p3p3ds", ec))
        throw std::runtime_error("There is no p3p3ds folder here. Choose the SD card that P3P3DS is installed on.");
    return sd / "p3p3ds";
}

bool occupied(const fs::path &target) {
    std::error_code ec;
    return fs::exists(target, ec) && !(fs::is_directory(target, ec) && fs::is_empty(target, ec));
}

fs::path require_tool(const fs::path &tools_dir, const char *name) {
    const fs::path exe = mod_tool(tools_dir, name);
    std::error_code ec;
    if (!fs::is_regular_file(exe, ec))
        throw std::runtime_error("The builder's tools folder has no " + exe.filename().string() + ": reinstall the builder.");
    return exe;
}

// Moves an occupied target to <target>.old (an older .old is deleted), then
// copies `from` (a folder) into a fresh target.
bool put_in_place(const fs::path &from, const fs::path &target, bool was_occupied) {
    std::error_code ec;
    if (was_occupied) {
        fs::path old = target;
        old += ".old";
        fs::remove_all(old, ec);
        fs::rename(target, old);
    } else {
        fs::remove_all(target, ec); // an empty folder
    }
    fs::create_directories(target.parent_path());
    fs::copy(from, target, fs::copy_options::recursive);
    return was_occupied;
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

InstalledMod install_texture_pack(const fs::path &tools_dir, const fs::path &pack, const fs::path &sd, const fs::path &work,
                                  bool replace, const std::atomic<bool> &cancel, unsigned max_size) {
    std::error_code ec;
    if (!fs::is_regular_file(pack / "textures.ini", ec))
        throw std::runtime_error("This folder has no textures.ini: choose the folder of a texture pack made for PPSSPP.");
    InstalledMod result;
    result.target = p3p3ds_folder(sd) / "textures";
    const bool was_occupied = occupied(result.target);
    if (was_occupied && !replace) throw TargetOccupied("The SD card already has a texture pack.");
    const fs::path exe = require_tool(tools_dir, "p3p-texpack");

    fs::create_directories(work);
    const fs::path out = fresh(work / "texpack");
    const fs::path log = work / "texpack.log";
    const int code = run_program({exe, "build", pack, out, "--max-size", std::to_string(max_size)}, log, cancel);
    const auto lines = read_lines(log);
    if (code != 0) throw std::runtime_error("p3p-texpack could not convert the pack:\n" + tail(lines));
    for (const auto &l : lines)
        if (l.rfind("skipped", 0) == 0) result.notes.push_back(l);
    if (!lines.empty()) result.summary = lines.back();
    result.replaced = put_in_place(out, result.target, was_occupied);
    return result;
}

InstalledMod install_mod(const fs::path &tools_dir, const fs::path &mod, const fs::path &iso, const fs::path &sd,
                         const fs::path &work, bool replace, const std::atomic<bool> &cancel) {
    std::error_code ec;
    std::string ext = mod.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (!fs::is_directory(mod, ec) && !(fs::is_regular_file(mod, ec) && ext == ".cpk"))
        throw std::runtime_error("Choose a mod folder (laid out like bind/, with data/...) or a mod's .cpk file.");
    if (const auto problem = Pipeline::check_iso(iso); !problem.empty()) throw std::runtime_error(problem);
    InstalledMod result;
    result.target = p3p3ds_folder(sd) / "mods" / "bind";
    const bool was_occupied = occupied(result.target);
    if (was_occupied && !replace) throw TargetOccupied("The SD card already has a mod in p3p3ds\\mods\\bind.");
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
        if (l.rfind("unresolved", 0) == 0) result.notes.push_back(l);
    if (!lines.empty()) result.summary = lines.back();
    if (!fs::is_directory(out, ec) || fs::is_empty(out, ec))
        throw std::runtime_error("The mod changes nothing in the game's archives:\n" + tail(lines));
    result.replaced = put_in_place(out, result.target, was_occupied);
    return result;
}

} // namespace p3p3ds::builder
