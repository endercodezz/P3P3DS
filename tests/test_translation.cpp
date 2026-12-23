// SPDX-License-Identifier: GPL-3.0-or-later
// Fan translations in the Builder (#180): the catalog, finding the parts of an unpacked
// package, and the marker that lets a build replace its own game files but no other mod's.
// Arguments: <scratch folder>. Everything is synthetic.
#include "mod_tools.hpp"
#include "psp_eboot.hpp"
#include "translation.hpp"

#include <atomic>
#include <cstdio>
#include <fstream>
#include <functional>
#include <set>
#include <string>

namespace fs = std::filesystem;
using namespace p3p3ds::builder;

namespace {

int failures = 0;
void check(bool ok, const char *what) {
    if (!ok) { std::printf("FAIL: %s\n", what); ++failures; }
}

void write(const fs::path &p, const std::string &text) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << text;
}

// The message of the exception, "" when nothing was thrown.
std::string error(const std::function<void()> &f) {
    try { f(); } catch (const std::exception &e) { return e.what(); }
    return {};
}

} // namespace

int main(int argc, char **argv) {
    if (argc != 2) return 2;
    const fs::path scratch = argv[1];
    fs::remove_all(scratch);

    std::set<std::string> ids;
    for (const auto &t : p3p3ds::profile::kTranslations) {
        check(ids.insert(t.id).second, "translation ids are unique");
        check(find_translation(t.id) == &t, "find_translation");
        check(*t.language && *t.team && *t.version && *t.mod, "a translation is described");
        check(std::string(t.page).rfind("https://", 0) == 0, "the page is https");
        const std::size_t want = *t.eboot_patch ? 64 : 0;
        check(std::string(t.eboot_patch_sha256).size() == want && std::string(t.patched_elf_sha256).size() == want, "hashes");
    }
    check(!find_translation("") && !find_translation("nope"), "unknown translation");

    const std::string patch = "patch";
    const std::string sha = sha256_hex(std::vector<std::uint8_t>(patch.begin(), patch.end()));
    const Translation t{"xx-test", "Test", "Team", "1", "https://example.com/", "Game files/Mod", "eboot/p.xdelta", sha.c_str(), sha.c_str()};
    const Translation files_only{"yy-test", "Test", "Team", "1", "https://example.com/", "Game files/Mod", "", "", ""};
    const fs::path outer = scratch / "outer", package = outer / "Package 1";
    write(package / "Game files/Mod/a.bin", "a");
    check(error([&] { locate_translation(t, package); }).find("not the unpacked translation") != std::string::npos, "no patch in the package");
    check(locate_translation(files_only, package).eboot_patch.empty(), "a translation without a patch");
    write(package / "eboot/p.xdelta", patch);
    for (const auto &folder : {package, outer}) {
        const auto found = locate_translation(t, folder);
        check(found.mod == package / t.mod && found.eboot_patch == package / t.eboot_patch, "the parts are found");
    }
    check(!error([&] { locate_translation(t, scratch); }).empty(), "two levels up is another folder");
    check(!error([&] { locate_translation(t, scratch / "missing"); }).empty(), "a missing folder");
    write(package / "eboot/p.xdelta", "other");
    check(error([&] { locate_translation(t, package); }).find("another version") != std::string::npos, "another patch");

    const std::atomic<bool> cancel{false};
    const std::vector<std::uint8_t> elf{1, 2, 3};
    check(translate_elf(files_only, {}, elf, scratch, scratch, cancel) == elf, "no patch: the executable is kept");
    check(error([&] { translate_elf(t, {{}, package / t.eboot_patch}, elf, scratch, scratch, cancel); }).find("p3p-cpk") != std::string::npos,
          "p3p-cpk is needed for a patch");

    // The destination is checked before a long build, which must not leave anything there.
    const fs::path sd = scratch / "sd", bind = sd / "p3p3ds/mods/bind";
    fs::create_directories(sd);
    InstallOptions options;
    options.create_folder = true;
    options.translation = t.id;
    const auto refused = [&] {
        try { check_mod_target(sd, options); } catch (const TargetOccupied &) { return true; }
        return false;
    };
    check(!refused() && fs::is_empty(sd), "an empty card is accepted and stays empty");
    write(bind / "data/a.bin", "a");
    check(refused(), "another mod is kept");
    write(bind / "translation.txt", "yy-test\n");
    check(refused(), "another translation is kept");
    write(bind / "translation.txt", "xx-test\n");
    check(!refused(), "the same translation is replaced");
    options.translation.clear();
    check(refused(), "a mod does not replace a translation");
    options.replace = true;
    check(!refused(), "unless the user allows it");

    // A mod that a translation replaced stays in bind.old, also when that translation is built again.
    const fs::path out = scratch / "out";
    const auto has = [&](const char *path) { return fs::exists(sd / "p3p3ds/mods" / path); };
    fs::remove_all(bind);
    write(bind / "mod.bin", "mod");
    options.translation = t.id;
    options.replace = false;
    write(out / "first.bin", "1");
    try { place_mod(out, bind, options); check(false, "a mod is not replaced without asking"); } catch (const TargetOccupied &) {}
    check(has("bind/mod.bin") && !has("bind.old"), "a refused install changes nothing");
    options.replace = true;
    check(place_mod(out, bind, options) && has("bind/first.bin") && has("bind.old/mod.bin"), "the replaced mod is kept");
    for (const bool replace : {false, true}) {
        options.replace = replace;
        fs::remove_all(out);
        write(out / "second.bin", "2");
        check(!place_mod(out, bind, options), "refreshing a translation makes no .old");
        check(has("bind/second.bin") && has("bind/translation.txt") && !has("bind/first.bin"), "the translation is refreshed");
        check(has("bind.old/mod.bin") && !has("bind.previous") && !has("bind.new"), "the replaced mod is still kept");
    }

    fs::remove_all(scratch);
    std::printf(failures ? "%d failures\n" : "translation: ok\n", failures);
    return failures != 0;
}
