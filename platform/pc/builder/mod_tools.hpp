#pragma once
// The mod tools of the release package (#125), run by the Builder's Mods tab and
// its --install-texture-pack / --install-mod options. They live in tools/ next to
// the Builder:
//   p3p-texpack  PPSSPP texture pack (textures.ini + PNG) -> New 3DS pack
//   p3p-cpk      CPK archives: list, extract, diff, bind, patch
// Both install steps build into the work folder first and touch the SD card only
// when the tool succeeded.
//
// Several mods (#274): the game reads one folder, mods/bind/, so it is made of all
// installed packages, the lowest first, and a file that two of them change comes
// from the higher one. A package's own files stay on the card in
// mods/packages/<id>/, because a container (.pac, .bin) with files of two packages
// can only be rebuilt from both. bind/packages.txt says what bind/ was made of; it
// lies inside bind/, so the two change in one rename. A bind/ without it, or changed
// since, is taken over as one package.
#include <atomic>
#include <filesystem>
#include <functional>
#include <stdexcept>
#include <string>
#include <vector>

namespace p3p3ds::builder {

struct InstalledMod {
    std::filesystem::path target;   // e.g. <destination>/p3p3ds/textures
    std::string summary;            // the tool's last output line
    std::vector<std::string> notes; // lines the user should see (e.g. unresolved files)
    bool replaced = false;          // a pack or package was replaced and the old folder is now <target>.old
    bool created_folder = false;    // <destination>/p3p3ds was made for it
};

struct InstallOptions {
    bool replace = false;       // replace an installed pack / mod (the old one becomes .old)
    bool create_folder = false; // make <destination>/p3p3ds when it is missing
    unsigned max_size = 512;    // texture packs: largest side in texels
    std::string translation;    // mods: catalog id written into bind/; the same one is replaced without asking
    std::string name;           // mods: the package's name; empty: the name of its folder or file
};

struct ModPackage {
    std::string id;          // its folder in mods/packages/; "" when bind/ is not described by packages.txt
    std::string name;        // UTF-8
    std::string translation; // catalog id, or ""
};

// The destination already has a texture pack / this mod / another translation and `replace` was not set.
// Nothing was changed.
struct TargetOccupied : std::runtime_error {
    using std::runtime_error::runtime_error;
};
// The destination has no p3p3ds folder and `create_folder` was not set (the
// Builder asks first: a wrong drive is the likely cause). Nothing was changed.
struct NoP3P3DSFolder : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// tools_dir / name with the host executable suffix.
std::filesystem::path mod_tool(const std::filesystem::path &tools_dir, const char *name);
// The same, or a user-facing std::runtime_error when the file is missing.
std::filesystem::path require_tool(const std::filesystem::path &tools_dir, const char *name);

// `destination`: the 3DS SD card, or any folder to copy to it later; the result
// goes to <destination>/p3p3ds/, where the 3DS build looks (sdmc:/p3p3ds/).
// Throws std::runtime_error with a user-facing message.

// `pack`: a PPSSPP texture pack folder (textures.ini).
// Result: <destination>/p3p3ds/textures/{index.bin,textures.bin}.
InstalledMod install_texture_pack(const std::filesystem::path &tools_dir, const std::filesystem::path &pack,
                                  const std::filesystem::path &destination, const std::filesystem::path &work,
                                  const InstallOptions &options, const std::atomic<bool> &cancel);

// `mod`: a folder laid out like bind/ (data/...), or a .cpk. `iso`: the user's
// ULUS-10512 image (the mod is compared with its archives). Result:
// <destination>/p3p3ds/mods/bind/, on top of the mods that are there; a package of
// the same name keeps its place. Files p3p-cpk cannot place are listed in notes; the
// rest is still installed.
InstalledMod install_mod(const std::filesystem::path &tools_dir, const std::filesystem::path &mod,
                         const std::filesystem::path &iso, const std::filesystem::path &destination,
                         const std::filesystem::path &work, const InstallOptions &options, const std::atomic<bool> &cancel);

// The checks of install_mod on the destination alone, for a build that installs at
// its end: throws what install_mod would throw. Changes nothing.
void check_mod_target(const std::filesystem::path &destination, const InstallOptions &options);

// The installed packages, the lowest first.
std::vector<ModPackage> installed_mods(const std::filesystem::path &destination);

// Makes bind/ of exactly these packages, the lowest first: removes the others and
// changes the order. An empty `ids` removes all mods and needs neither the tool nor `iso`.
InstalledMod arrange_mods(const std::filesystem::path &tools_dir, const std::vector<std::string> &ids,
                          const std::filesystem::path &iso, const std::filesystem::path &destination,
                          const std::filesystem::path &work, const std::atomic<bool> &cancel);

// The parts of install_mod and arrange_mods behind the tool, for the tests.
// Puts the changes of the mod `source` into `out`, which may hold those of lower
// mods, and returns the tool's output lines (p3p-cpk bind).
using BindTool = std::function<std::vector<std::string>(const std::filesystem::path &out, const std::filesystem::path &source)>;
InstalledMod add_package(const std::filesystem::path &mod, const std::filesystem::path &mods, const std::filesystem::path &work,
                         const InstallOptions &options, const BindTool &bind);
void arrange_packages(const std::vector<std::string> &ids, const std::filesystem::path &mods, const std::filesystem::path &work,
                      const BindTool &bind);

} // namespace p3p3ds::builder
