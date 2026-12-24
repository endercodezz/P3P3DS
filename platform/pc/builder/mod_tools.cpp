// See mod_tools.hpp.
#include "mod_tools.hpp"
#include "mod_paths.hpp"
#include "pipeline.hpp"
#include "psp_eboot.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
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

// Both inside bind/, so they go wherever the folder goes and cannot describe another one.
constexpr const char *kTranslationMarker = "translation.txt"; // for the launcher
constexpr const char *kRecord = "packages.txt";
constexpr const char *kRecordHeader = "P3P3DS mod packages 1";

std::string utf8(const fs::path &p) {
    const auto s = p.generic_u8string();
    return {s.begin(), s.end()};
}

// One line of the record: no tabs or line breaks.
std::string printable(std::string name) {
    for (char &c : name)
        if (static_cast<unsigned char>(c) < 32) c = ' ';
    return name;
}

std::string mod_name(const fs::path &mod) { return printable(utf8(mod.has_filename() ? mod.filename() : mod.parent_path().filename())); }

// The names and sizes of all files, without the record and the files macOS adds.
std::string fingerprint(const fs::path &folder) {
    std::vector<std::string> files;
    for (const auto &e : fs::recursive_directory_iterator(folder)) {
        const std::string name = utf8(e.path().filename());
        if (!e.is_regular_file() || name.front() == '.') continue;
        const std::string path = utf8(e.path().lexically_relative(folder));
        if (path != kRecord) files.push_back(path + "\t" + std::to_string(e.file_size()) + "\n");
    }
    std::sort(files.begin(), files.end());
    std::vector<std::uint8_t> bytes;
    for (const auto &f : files) bytes.insert(bytes.end(), f.begin(), f.end());
    return sha256_hex(bytes);
}

struct Record {
    std::string files;
    std::vector<ModPackage> packages;
};

// Empty packages: no record, or a damaged one. The ids become paths, so they are checked.
Record read_record(const fs::path &bind) {
    const auto lines = read_lines(bind / kRecord);
    if (lines.size() < 3 || lines[0] != kRecordHeader) return {};
    Record record{lines[1], {}};
    for (std::size_t i = 2; i < lines.size(); ++i) {
        const auto first = lines[i].find('\t'), second = first == std::string::npos ? first : lines[i].find('\t', first + 1);
        if (second == std::string::npos) return {};
        ModPackage p{lines[i].substr(0, first), lines[i].substr(second + 1), lines[i].substr(first + 1, second - first - 1)};
        if (p.id.empty() || p.id.find_first_not_of("0123456789abcdef") != std::string::npos) return {};
        record.packages.push_back(std::move(p));
    }
    return record;
}

// The package's own files on the card: a folder, or its .cpk.
fs::path stored(const fs::path &mods, const ModPackage &p) {
    std::error_code ec;
    const fs::path files = mods / "packages" / p.id / "files";
    return fs::is_directory(files, ec) ? files : mods / "packages" / p.id / "mod.cpk";
}

// What bind/ holds. One package without an id: bind/ itself, because nothing describes
// it (an older Builder, files copied by hand) or it is not what the record says.
std::vector<ModPackage> read_packages(const fs::path &mods) {
    const fs::path bind = mods / "bind";
    if (!occupied(bind)) return {};
    const Record record = read_record(bind);
    const auto &known = record.packages;
    const bool as_recorded = !known.empty() && fingerprint(bind) == record.files;
    if (as_recorded && std::all_of(known.begin(), known.end(), [&](const auto &p) { return fs::exists(stored(mods, p)); })) return known;
    ModPackage whole;
    for (const auto &p : known) whole.name += (whole.name.empty() ? "" : " + ") + p.name;
    // Refreshing a translation drops the package, so it must hold nothing else.
    if (known.empty() || (known.size() == 1 && as_recorded)) {
        const auto marker = read_lines(bind / kTranslationMarker);
        if (!marker.empty()) whole.translation = marker.front();
    }
    if (whole.name.empty()) {
        const auto label = read_lines(mods / "bind.name"); // written by launchers up to 0.6
        whole.name = label.empty() ? "mods/bind" : printable(label.front());
    }
    return {whole};
}

// The package that this one takes the place of: the same translation, another one (the
// executable is built for one), or a mod of the same name.
std::size_t find_place(const std::vector<ModPackage> &packages, const std::string &name, const std::string &translation) {
    std::size_t i = 0;
    while (i < packages.size() && !(translation.empty() ? packages[i].translation.empty() && packages[i].name == name
                                                        : !packages[i].translation.empty()))
        ++i;
    return i;
}

// Throws TargetOccupied when that package may not be replaced without asking.
void require_free(const std::vector<ModPackage> &packages, std::size_t place, const fs::path &mods, const InstallOptions &options) {
    if (place == packages.size() || options.replace) return;
    const auto &there = packages[place];
    if (there.translation.empty() || there.translation != options.translation)
        throw TargetOccupied("There is already a mod " + there.name + " in " + (mods / "bind").string() + ".");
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

struct Layer {
    ModPackage package;
    fs::path source;
};

// Makes bind/ of `layers` (the lowest first) and stores the files of those that are not
// on the card yet. Until bind/ is renamed into place the installed mods stay as they are.
bool install_layers(std::vector<Layer> layers, const fs::path &mods, const fs::path &work, bool keep_old, const BindTool &bind,
                    const std::function<void(const Layer &, const std::vector<std::string> &)> &report) {
    fs::create_directories(work);
    const fs::path out = fresh(work / "bind"), packages = mods / "packages";
    fs::create_directories(out);
    for (const auto &l : layers) report(l, bind(out, l.source));

    std::vector<fs::path> added;
    std::error_code ec;
    try {
        // Never used before, also not by the packages of a bind.old that may come back.
        auto stamp = static_cast<unsigned long long>(
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count());
        for (auto &l : layers) {
            if (!l.package.id.empty()) continue;
            do {
                char id[24];
                std::snprintf(id, sizeof id, "%llx", stamp++);
                l.package.id = id;
            } while (fs::exists(packages / l.package.id));
            const fs::path folder = packages / l.package.id;
            added.push_back(folder);
            fs::create_directories(folder);
            if (fs::is_directory(l.source)) {
                fs::copy(l.source, folder / "files", fs::copy_options::recursive);
                if (l.source == mods / "bind")
                    for (const char *own : {kTranslationMarker, kRecord}) fs::remove(folder / "files" / own);
            } else {
                fs::copy_file(l.source, folder / "mod.cpk");
            }
        }
        for (const auto &l : layers)
            if (!l.package.translation.empty())
                std::ofstream(out / kTranslationMarker, std::ios::binary) << l.package.translation << "\n";
        const std::string files = fingerprint(out);
        std::ofstream record(out / kRecord, std::ios::binary);
        record << kRecordHeader << "\n" << files << "\n";
        for (const auto &l : layers) record << l.package.id << "\t" << l.package.translation << "\t" << l.package.name << "\n";
        record.close();
        if (!record) throw std::runtime_error("Cannot write " + (out / kRecord).string() + ".");
        keep_old = put_in_place(out, mods / "bind", keep_old);
    } catch (...) {
        for (const auto &folder : added) fs::remove_all(folder, ec);
        throw;
    }
    // The new bind/ is there: what is left are packages it is not made of.
    fs::remove(mods / "bind.name", ec);
    std::vector<fs::path> unused;
    for (fs::directory_iterator it(packages, ec), end; !ec && it != end; it.increment(ec))
        if (std::none_of(layers.begin(), layers.end(), [&](const Layer &l) { return it->path().filename() == l.package.id; }))
            unused.push_back(it->path());
    for (const auto &p : unused) fs::remove_all(p, ec);
    return keep_old;
}

std::vector<Layer> layers_of(const std::vector<ModPackage> &packages, const fs::path &mods) {
    std::vector<Layer> layers;
    for (const auto &p : packages) layers.push_back({p, p.id.empty() ? mods / "bind" : stored(mods, p)});
    return layers;
}

BindTool cpk_bind(const fs::path &tools_dir, const fs::path &iso, const fs::path &work, const std::atomic<bool> &cancel) {
    return [exe = require_tool(tools_dir, "p3p-cpk"), iso, log = work / "bind.log", &cancel](const fs::path &out, const fs::path &source) {
        std::vector<fs::path> argv{exe, "bind", out, source, iso};
        for (const char *archive : profile::kBaseArchives) argv.emplace_back(archive);
        const int code = run_program(argv, log, cancel);
        const auto lines = read_lines(log);
        if (code != 0 && code != 1) throw std::runtime_error("p3p-cpk could not prepare the mod:\n" + tail(lines));
        return lines;
    };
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
    const fs::path mods = p3p3ds_folder(destination, options, unused) / "mods";
    const auto packages = read_packages(mods);
    require_free(packages, find_place(packages, options.name, options.translation), mods, options);
}

std::vector<ModPackage> installed_mods(const fs::path &destination) { return read_packages(destination / "p3p3ds" / "mods"); }

InstalledMod add_package(const fs::path &mod, const fs::path &mods, const fs::path &work, const InstallOptions &options, const BindTool &bind) {
    InstalledMod result;
    result.target = mods / "bind";
    const ModPackage package{{}, options.name.empty() ? mod_name(mod) : printable(options.name), options.translation};
    auto packages = read_packages(mods);
    const std::size_t place = find_place(packages, package.name, package.translation);
    require_free(packages, place, mods, options);
    auto layers = layers_of(packages, mods);
    const bool replaces = place < layers.size();
    // A refreshed translation leaves bind.old to the mod that the user replaced.
    const bool keep_old = replaces && (package.translation.empty() || packages[place].translation != package.translation);
    if (replaces) layers[place] = {package, mod};
    else layers.push_back({package, mod});
    std::size_t index = 0;
    result.replaced = install_layers(std::move(layers), mods, work, keep_old, bind, [&](const Layer &, const std::vector<std::string> &lines) {
        if (index++ != place) return;
        for (const auto &l : lines)
            if (l.rfind("unresolved", 0) == 0 || l.rfind("ignored", 0) == 0) result.notes.push_back(l);
        if (!lines.empty()) result.summary = lines.back();
        if (result.summary.rfind("bind files=0 containers=0 ", 0) == 0 && result.summary.find(" added=0 ") != std::string::npos)
            throw std::runtime_error("The mod changes nothing in the game's archives:\n" + tail(lines));
    });
    return result;
}

void arrange_packages(const std::vector<std::string> &ids, const fs::path &mods, const fs::path &work, const BindTool &bind) {
    const auto packages = read_packages(mods);
    std::vector<ModPackage> wanted;
    for (const auto &id : ids) {
        const auto same = [&](const ModPackage &p) { return p.id == id; };
        const auto found = std::find_if(packages.begin(), packages.end(), same);
        if (id.empty() || found == packages.end()) throw std::runtime_error("There is no installed mod with the id " + id + ".");
        if (std::any_of(wanted.begin(), wanted.end(), same)) throw std::runtime_error("The id " + id + " is given twice.");
        wanted.push_back(*found);
    }
    if (wanted.empty()) {
        for (const char *part : {"bind", "bind.name", "packages"}) fs::remove_all(mods / part);
        return;
    }
    install_layers(layers_of(wanted, mods), mods, work, false, bind, [](const Layer &, const std::vector<std::string> &) {});
}

InstalledMod arrange_mods(const fs::path &tools_dir, const std::vector<std::string> &ids, const fs::path &iso, const fs::path &destination,
                          const fs::path &work, const std::atomic<bool> &cancel) {
    InstalledMod result;
    const fs::path mods = p3p3ds_folder(destination, {}, result) / "mods";
    result.target = mods / "bind";
    if (!ids.empty())
        if (const auto problem = Pipeline::check_iso(iso); !problem.empty()) throw std::runtime_error(problem);
    arrange_packages(ids, mods, work, ids.empty() ? BindTool{} : cpk_bind(tools_dir, iso, work, cancel));
    result.summary = "mods=" + std::to_string(ids.size());
    return result;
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
    const fs::path mods = p3p3ds_folder(destination, options, result) / "mods";
    const bool created = result.created_folder;
    result = add_package(mod, mods, work, options, cpk_bind(tools_dir, iso, work, cancel));
    result.created_folder = created;
    return result;
}

} // namespace p3p3ds::builder
