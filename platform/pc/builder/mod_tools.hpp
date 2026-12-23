#pragma once
// The mod tools of the release package (#125), run by the Builder's Mods tab and
// its --install-texture-pack / --install-mod options. They live in tools/ next to
// the Builder:
//   p3p-texpack  PPSSPP texture pack (textures.ini + PNG) -> New 3DS pack
//   p3p-cpk      CPK archives: list, extract, diff, bind, patch
// Both install steps build into the work folder first and touch the SD card only
// when the tool succeeded.
#include <atomic>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>

namespace p3p3ds::builder {

struct InstalledMod {
    std::filesystem::path target;   // e.g. <destination>/p3p3ds/textures
    std::string summary;            // the tool's last output line
    std::vector<std::string> notes; // lines the user should see (e.g. unresolved files)
    bool replaced = false;          // the old folder is now <target>.old
    bool created_folder = false;    // <destination>/p3p3ds was made for it
};

struct InstallOptions {
    bool replace = false;       // replace an installed pack / mod (the old one becomes .old)
    bool create_folder = false; // make <destination>/p3p3ds when it is missing
    unsigned max_size = 512;    // texture packs: largest side in texels
    std::string translation;    // mods: catalog id written into bind/; the same one is replaced without asking
};

// The destination already has a texture pack / a mod and `replace` was not set.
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
// <destination>/p3p3ds/mods/bind/. Files p3p-cpk cannot place are listed in
// notes; the rest is still installed.
InstalledMod install_mod(const std::filesystem::path &tools_dir, const std::filesystem::path &mod,
                         const std::filesystem::path &iso, const std::filesystem::path &destination,
                         const std::filesystem::path &work, const InstallOptions &options, const std::atomic<bool> &cancel);

// The checks of install_mod on the destination alone, for a build that installs at
// its end: throws what install_mod would throw. Changes nothing.
void check_mod_target(const std::filesystem::path &destination, const InstallOptions &options);

// The last step of install_mod: puts the prepared files `out` at `target` (bind/).
// The mod that was there goes to bind.old and true is returned; the same translation
// is refreshed instead, and bind.old keeps the mod that the user replaced with it.
bool place_mod(const std::filesystem::path &out, const std::filesystem::path &target, const InstallOptions &options);

} // namespace p3p3ds::builder
