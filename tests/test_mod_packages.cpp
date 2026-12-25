// SPDX-License-Identifier: GPL-3.0-or-later
// Several mods in one bind/ (#274): their order, removing one of them, replacing, and a
// bind/ that packages.txt does not describe. A copy of the files stands in for p3p-cpk;
// tests/test_builder_mod_tools.py runs the real one, with containers.
// Arguments: <scratch folder>. Everything is synthetic.
#include "mod_tools.hpp"

#include <cstdio>
#include <fstream>
#include <iterator>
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

std::string read(const fs::path &p) {
    std::ifstream in(p, std::ios::binary);
    return in ? std::string(std::istreambuf_iterator<char>(in), {}) : "missing";
}

// Like p3p-cpk bind: files at the top are the mod manager's.
bool broken = false;
std::vector<std::string> copy_tool(const fs::path &out, const fs::path &source) {
    if (broken) throw std::runtime_error("the tool failed");
    int files = 0;
    if (fs::is_directory(source)) {
        for (const auto &e : fs::recursive_directory_iterator(source)) {
            const auto path = e.path().lexically_relative(source);
            if (!e.is_regular_file() || !path.has_parent_path()) continue;
            fs::create_directories((out / path).parent_path());
            fs::copy_file(e.path(), out / path, fs::copy_options::overwrite_existing);
            ++files;
        }
    } else {
        write(out / "data/cpk.bin", read(source));
        ++files;
    }
    return {"ignored " + source.filename().string(), "bind files=" + std::to_string(files) + " containers=0 unresolved=0 added=0 ignored=1"};
}

} // namespace

int main(int argc, char **argv) {
    if (argc != 2) return 2;
    const fs::path scratch = argv[1];
    fs::remove_all(scratch);
    const fs::path sd = scratch / "sd", mods = sd / "p3p3ds/mods", bind = mods / "bind", work = scratch / "work";
    const fs::path one = scratch / "One", two = scratch / "Two", text = scratch / "text";
    write(one / "data/shared.bin", "one");
    write(one / "data/only1.bin", "1");
    write(two / "data/shared.bin", "two");
    write(two / "data/only2.bin", "2");
    write(text / "data/shared.bin", "text");
    write(text / "data/text.bin", "t");
    fs::create_directories(sd);

    const auto add = [&](const fs::path &mod, bool replace = false, const char *translation = "", const char *name = "") {
        InstallOptions options;
        options.replace = replace;
        options.translation = translation;
        options.name = name;
        return add_package(mod, mods, work, options, copy_tool);
    };
    const auto occupied = [&](const fs::path &mod, const char *translation = "") {
        try { add(mod, false, translation); } catch (const TargetOccupied &) { return true; }
        return false;
    };
    const auto names = [&] {
        std::string s;
        for (const auto &p : installed_mods(sd)) s += (s.empty() ? "" : ",") + p.name;
        return s;
    };
    const auto ids = [&] {
        std::vector<std::string> v;
        for (const auto &p : installed_mods(sd)) v.push_back(p.id);
        return v;
    };
    const auto stored = [&] { return std::distance(fs::directory_iterator(mods / "packages"), fs::directory_iterator()); };
    const auto shared = [&] { return read(bind / "data/shared.bin"); };

    // The later one is on top; the order decides the shared file; removing one restores the other's.
    check(add(one).notes == std::vector<std::string>{"ignored One"} && names() == "One" && shared() == "one", "the first mod");
    check(!add(two).replaced && names() == "One,Two" && shared() == "two", "the second mod goes on top");
    check(read(bind / "data/only1.bin") == "1" && read(bind / "data/only2.bin") == "2" && stored() == 2, "both mods are there");
    check(occupied(one) && names() == "One,Two", "the same mod is not replaced without asking");
    auto order = ids();
    arrange_packages({order[1], order[0]}, mods, work, copy_tool);
    check(names() == "Two,One" && shared() == "one", "the order is changed");
    check(ids() == std::vector<std::string>{order[1], order[0]} && stored() == 2, "a package keeps its id");
    arrange_packages({order[1]}, mods, work, copy_tool);
    check(names() == "Two" && shared() == "two" && !fs::exists(bind / "data/only1.bin") && stored() == 1, "a mod is removed without the other");
    for (const std::vector<std::string> &bad : {std::vector<std::string>{"0"}, {""}, {order[1], order[1]}, {"../bind"}}) {
        bool refused = false;
        try { arrange_packages(bad, mods, work, copy_tool); } catch (const std::runtime_error &) { refused = true; }
        check(refused && names() == "Two", "unknown and repeated ids are refused");
    }

    // A replaced package keeps its place, the old folder is kept.
    add(one);
    write(two / "data/only2.bin", "22");
    check(add(two, true).replaced && names() == "Two,One" && shared() == "one" && read(bind / "data/only2.bin") == "22", "a mod is replaced in its place");
    check(read(mods / "bind.old/data/only2.bin") == "2" && stored() == 2, "the replaced one is in bind.old");

    // A translation is refreshed without asking, next to the mods; another one is not.
    check(!add(text, false, "xx", "Text 1").replaced && names() == "Two,One,Text 1" && shared() == "text", "a translation is added");
    check(read(bind / "translation.txt") == "xx\n", "the marker for the launcher");
    write(text / "data/text.bin", "tt");
    check(!add(text, false, "xx", "Text 2").replaced && names() == "Two,One,Text 2" && read(bind / "data/text.bin") == "tt", "it is refreshed");
    check(read(mods / "bind.old/data/only2.bin") == "2" && !fs::exists(mods / "bind.previous") && !fs::exists(mods / "bind.new"), "bind.old is kept");
    check(occupied(text, "yy"), "another translation is not replaced without asking");
    order = ids();
    arrange_packages({order[0], order[1]}, mods, work, copy_tool);
    check(names() == "Two,One" && shared() == "one" && !fs::exists(bind / "translation.txt"), "the translation is removed, the mods stay");

    // A failure changes nothing.
    broken = true;
    bool failed = false;
    try { add(text, false, "xx"); } catch (const std::runtime_error &) { failed = true; }
    broken = false;
    check(failed && names() == "Two,One" && shared() == "one" && stored() == 2, "a failed install changes nothing");
    fs::create_directories(scratch / "Empty");
    failed = false;
    try { add(scratch / "Empty"); } catch (const std::runtime_error &) { failed = true; }
    check(failed && names() == "Two,One", "a mod without changes is refused");

    // Files copied into bind/ by hand: all of it becomes one package, nothing is lost.
    write(bind / "data/mine.bin", "mine");
    check(names() == "Two + One" && ids().front().empty(), "a changed folder is one package");
    add(text, false, "xx", "Text");
    check(names() == "Two + One,Text" && read(bind / "data/mine.bin") == "mine" && read(bind / "data/only1.bin") == "1" && stored() == 2,
          "files added by hand are kept");
    // The card without mods/packages, as a console gets it over FTP.
    fs::remove_all(mods / "packages");
    add(one);
    check(names() == "Two + One + Text,One" && read(bind / "data/mine.bin") == "mine" && read(bind / "data/text.bin") == "tt", "missing packages");

    // bind/ of an older Builder.
    arrange_packages({}, mods, work, {});
    check(names().empty() && !fs::exists(bind) && !fs::exists(mods / "packages"), "all mods are removed");
    write(bind / "data/shared.bin", "old");
    write(bind / "data/old.bin", "o");
    write(mods / "bind.name", "Old mod");
    check(names() == "Old mod", "the launcher's label is the name");
    write(two.parent_path() / "Three.cpk", "three");
    add(scratch / "Three.cpk");
    check(names() == "Old mod,Three.cpk" && shared() == "old" && read(bind / "data/cpk.bin") == "three" && !fs::exists(mods / "bind.name"),
          "it goes together with a new mod");
    arrange_packages({ids()[1]}, mods, work, copy_tool);
    check(names() == "Three.cpk" && shared() == "missing", "and is removed alone");
    arrange_packages({}, mods, work, {});
    write(bind / "data/shared.bin", "old text");
    write(bind / "translation.txt", "xx\n");
    add(text, false, "xx", "Text");
    check(names() == "Text" && shared() == "text", "an older Builder's translation is refreshed");

    fs::remove_all(scratch);
    std::printf(failures ? "%d failures\n" : "mod packages: ok\n", failures);
    return failures != 0;
}
