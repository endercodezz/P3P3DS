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
    std::filesystem::path target;   // the folder on the SD card
    std::string summary;            // the tool's last output line
    std::vector<std::string> notes; // lines the user should see (e.g. unresolved files)
    bool replaced = false;          // the old folder is now <target>.old
};

// The SD card already has a texture pack / a bind folder and `replace` was not
// set. Nothing was changed.
struct TargetOccupied : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// tools_dir / name with the host executable suffix.
std::filesystem::path mod_tool(const std::filesystem::path &tools_dir, const char *name);

// `pack`: a PPSSPP texture pack folder (textures.ini). `sd`: the SD card, or any
// folder that holds p3p3ds/. Result: <sd>/p3p3ds/textures/{index.bin,textures.bin}.
// Throws std::runtime_error with a user-facing message.
InstalledMod install_texture_pack(const std::filesystem::path &tools_dir, const std::filesystem::path &pack,
                                  const std::filesystem::path &sd, const std::filesystem::path &work, bool replace,
                                  const std::atomic<bool> &cancel, unsigned max_size = 512);

// `mod`: a folder laid out like bind/ (data/...), or a .cpk. `iso`: the user's
// ULUS-10512 image (the mod is compared with its archives). Result: <sd>/p3p3ds/mods/bind/.
// Files p3p-cpk cannot place are listed in notes; the rest is still installed.
InstalledMod install_mod(const std::filesystem::path &tools_dir, const std::filesystem::path &mod,
                         const std::filesystem::path &iso, const std::filesystem::path &sd,
                         const std::filesystem::path &work, bool replace, const std::atomic<bool> &cancel);

} // namespace p3p3ds::builder
