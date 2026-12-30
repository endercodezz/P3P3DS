// See translation.hpp.
#include "translation.hpp"
#include "mod_tools.hpp"
#include "pipeline.hpp"
#include "psp_eboot.hpp"

#include <fstream>
#include <iterator>
#include <stdexcept>

namespace fs = std::filesystem;

namespace p3p3ds::builder {
namespace {

std::vector<std::uint8_t> read_bytes(const fs::path &p) {
    std::ifstream in(p, std::ios::binary);
    if (!in) throw std::runtime_error("Cannot read " + p.string() + ".");
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// Catalog paths are ASCII with '/'.
bool holds(const Translation &t, const fs::path &root) {
    std::error_code ec;
    return fs::is_directory(root / t.mod, ec) && (!*t.eboot_patch || fs::is_regular_file(root / t.eboot_patch, ec));
}

} // namespace

std::string translation_title(const Translation &t) { return std::string(t.language) + " " + t.version + " (" + t.team + ")"; }

std::string translation_title(const TranslatedImage &t) { return std::string(t.language) + " " + t.version + " (" + t.team + ")"; }

const TranslatedImage *find_translated_image(std::string_view elf_sha256) {
    for (const auto &t : profile::kTranslatedImages)
        if (elf_sha256 == t.elf_sha256) return &t;
    return nullptr;
}

const Translation *find_translation(std::string_view id) {
    for (const auto &t : profile::kTranslations)
        if (id == t.id) return &t;
    return nullptr;
}

TranslationFiles locate_translation(const Translation &t, const fs::path &folder) {
    std::error_code ec;
    fs::path root = folder;
    if (!holds(t, root)) {
        root.clear();
        for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
            std::error_code type;
            if (it->is_directory(type) && holds(t, it->path())) { root = it->path(); break; }
        }
    }
    if (root.empty())
        throw std::runtime_error("This folder is not the unpacked translation " + translation_title(t) + ": it has no \"" + t.mod +
                                 "\". Get the package from " + t.page + " and unpack it.");
    TranslationFiles files{root / t.mod, {}};
    if (*t.eboot_patch) {
        files.eboot_patch = root / t.eboot_patch;
        if (sha256_hex(read_bytes(files.eboot_patch)) != t.eboot_patch_sha256)
            throw std::runtime_error(files.eboot_patch.filename().string() + " is not the one of " + translation_title(t) +
                                     ": the package is another version or damaged.");
    }
    return files;
}

std::vector<std::uint8_t> translate_elf(const Translation &t, const TranslationFiles &files, std::vector<std::uint8_t> elf,
                                        const fs::path &tools_dir, const fs::path &work, const std::atomic<bool> &cancel) {
    if (files.eboot_patch.empty()) return elf;
    const fs::path exe = require_tool(tools_dir, "p3p-cpk");
    const fs::path source = work / "eboot.original.elf", target = work / "eboot.translated.elf", log = work / "translate.log";
    {
        std::ofstream out(source, std::ios::binary);
        out.write(reinterpret_cast<const char *>(elf.data()), static_cast<std::streamsize>(elf.size()));
        if (!out.flush()) throw std::runtime_error("Cannot write " + source.string() + ".");
    }
    std::error_code ec;
    fs::remove(target, ec);
    const int code = run_program({exe, "patch", source, files.eboot_patch, target}, log, cancel);
    if (code != 0) {
        const auto text = read_bytes(log);
        throw std::runtime_error("p3p-cpk could not apply the translation's patch:\n" + std::string(text.begin(), text.end()));
    }
    auto translated = read_bytes(target);
    if (sha256_hex(translated) != t.patched_elf_sha256)
        throw std::runtime_error("The translated executable is not the expected one of " + translation_title(t) + ".");
    fs::remove(source, ec);
    fs::remove(target, ec);
    return translated;
}

} // namespace p3p3ds::builder
