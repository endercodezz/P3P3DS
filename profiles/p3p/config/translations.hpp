#pragma once
// SPDX-License-Identifier: GPL-3.0-or-later
// Fan translations of ULUS-10512 the Builder can apply (#180). A translation is
// an entry here, not Builder code. All are treated equally; none is shipped or
// downloaded: the user gets the package from its team's page and unpacks it.
// Add an entry only for a package that was examined: its hashes are the check
// that the user has that very version.

namespace p3p3ds::profile {

struct Translation {
    const char *id;       // command line and marker file; never reuse one
    const char *language; // name in the language itself, UTF-8
    const char *team;
    const char *version;
    const char *page; // where the team publishes it
    // Paths inside the unpacked package.
    const char *mod;               // folder laid out like the game's archives (p3p-cpk bind)
    const char *eboot_patch;       // xdelta for the decrypted EBOOT; "" when there is none
    const char *eboot_patch_sha256;
    const char *patched_elf_sha256; // the decrypted EBOOT after the patch
};

inline constexpr Translation kTranslations[] = {
    // [VERIFIED] docs/CURRENT_STATE.md (#80, #87, #180). The patch changes menu
    // text and two .text immediates, so the code is generated from its result.
    {"ru-kotone-0.8.3", "Русский", "Kotone Team", "0.8.3", "https://gamebanana.com/mods/449730",
     "AEM Package/P3P Russian Translation", "UMDGen Package/rus_eboot_patch_v0.8.2.xdelta",
     "2283c8687c78e0eaa22dc150d537a575c6ff1c5c15dae862d60f11228e72d8d1",
     "4b93309f0fef7388f71f010efb52dbf71a74411ec266f80b066f09a48653722f"},
};

// A translation published as a complete image (#321). The user selects it as the game's ISO:
// its archives hold the translated files, so there is no package and nothing to install.
struct TranslatedImage {
    const char *language; // name in the language itself, UTF-8
    const char *team;
    const char *version;
    const char *page;
    const char *elf_sha256; // its executable, decrypted
};

inline constexpr TranslatedImage kTranslatedImages[] = {
    // [VERIFIED] docs/CURRENT_STATE.md (#321). Both executables differ from the original in
    // .rodata and .data only, so the generated code is the original's.
    {"Español", "HxCannon", "1.4 DUB", "https://p3pespanol.wordpress.com/",
     "32f972c7c4fa4ba73846e1cbe5168f51f824ad8121b5cb33c76a92977f9abf7f"},
    {"Español", "HxCannon", "UNDUB", "https://p3pespanol.wordpress.com/",
     "456be11281e2fb11b3a4f047a28a51ef0c270dceb252fc8b5032e2cb40756160"},
};

} // namespace p3p3ds::profile
