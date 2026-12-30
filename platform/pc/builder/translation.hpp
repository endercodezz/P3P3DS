#pragma once
// Fan translations (#180): the catalog is profiles/p3p/config/translations.hpp.
// A translation has two parts, or is a complete image that the user selects as the ISO (#321). The parts: an EBOOT patch, applied before the AOT code is
// generated (it may change code), and game files, installed like a mod.
#include "translations.hpp"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace p3p3ds::builder {

using profile::Translation;

// nullptr when the catalog has no such id.
const Translation *find_translation(std::string_view id);

// "Language version (team)".
std::string translation_title(const Translation &t);

using profile::TranslatedImage;

// The catalog's image with this executable, nullptr when there is none.
const TranslatedImage *find_translated_image(std::string_view elf_sha256);
std::string translation_title(const TranslatedImage &t);

struct TranslationFiles {
    std::filesystem::path mod;         // the folder for install_mod
    std::filesystem::path eboot_patch; // empty when the translation has none
};

// Finds the parts in the unpacked package: `folder` itself, or the one folder
// inside it (archive tools often add a level). Checks the patch's SHA-256.
// Throws std::runtime_error with a user-facing message.
TranslationFiles locate_translation(const Translation &t, const std::filesystem::path &folder);

// The decrypted EBOOT with the translation's patch applied by p3p-cpk, checked
// against the catalog's hash. Returns `elf` unchanged when there is no patch.
std::vector<std::uint8_t> translate_elf(const Translation &t, const TranslationFiles &files, std::vector<std::uint8_t> elf,
                                        const std::filesystem::path &tools_dir, const std::filesystem::path &work,
                                        const std::atomic<bool> &cancel);

} // namespace p3p3ds::builder
