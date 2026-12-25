// SPDX-License-Identifier: GPL-3.0-or-later
// Which objects Pipeline::compile keeps and which it compiles again (#275): a wrong reuse would
// link stale code into the game without an error. The compiler is a copy of this program, which
// records every call. Arguments: <scratch folder>. Everything is synthetic.
#include "pipeline.hpp"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <set>
#include <string>
#include <thread>
#include <tuple>

namespace fs = std::filesystem;
using namespace p3p3ds::builder;

namespace {

int failures = 0;
void check(bool ok, const std::string &what) {
    if (!ok) { std::printf("FAIL: %s\n", what.c_str()); ++failures; }
}

void write(const fs::path &p, const std::string &text) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << text;
}

std::string read(const fs::path &p) {
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// ---- The compiler: "-c <source> -o <object>" -------------------------------
// The object names its source and flags; <object>.called marks the call. A source that says
// "@wait" leaves half an object and waits to be killed; one that says "@fail" fails.
int compiler(int argc, char **argv) {
    fs::path source, object;
    std::string flags;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "-c" && i + 1 < argc) source = argv[++i];
        else if (a == "-o" && i + 1 < argc) object = argv[++i];
        else if (a.rfind("-I", 0) != 0) flags += a + " ";
    }
    const std::string text = read(source);
    write(fs::path(object).concat(".called"), "");
    if (text.find("@fail") != std::string::npos) return 1;
    if (text.find("@wait") != std::string::npos) {
        write(object, "half");
        std::this_thread::sleep_for(std::chrono::seconds(60));
        return 1;
    }
    write(object, text + "|" + flags);
    return 0;
}

} // namespace

namespace p3p3ds::builder {
struct PipelineTest {
    fs::path work, sdk, dkp;
    std::string extra_flag, extra_opt; // added to the flags of every unit / of unit 1

    fs::path gen() const { return work / "generated"; }
    fs::path cxx() const {
#ifdef _WIN32
        return dkp / "devkitARM/bin/arm-none-eabi-g++.exe";
#else
        return dkp / "devkitARM/bin/arm-none-eabi-g++";
#endif
    }

    // Runs the compile step alone; the units the compiler was started for, or "!<error>".
    std::set<std::string> compile(bool cancel = false) {
        Settings s;
        s.work = work;
        s.sdk = sdk;
        s.devkitpro = dkp;
        s.jobs = 2;
        Pipeline p(s, {}, {});
        p.gen_ = gen();
        p.compile_flags_ += extra_flag;
        const auto opt = p.opt_flags_;
        p.opt_flags_ = [&](const fs::path &source) {
            return opt(source) + (source.stem() == "generated_unit_0001" ? extra_opt : "");
        };
        std::set<std::string> called;
        std::thread stop;
        if (cancel)
            stop = std::thread([&] {
                // Once the hanging compiler has overwritten its object.
                for (int i = 0; i < 1200 && read(work / "obj/generated_unit_0001.o") != "half"; ++i)
                    std::this_thread::sleep_for(std::chrono::milliseconds(25));
                p.cancel();
            });
        try {
            p.compile();
        } catch (const std::exception &e) {
            called.insert("!" + std::string(e.what()).substr(0, 9));
        }
        if (stop.joinable()) stop.join();
        for (const auto &e : fs::directory_iterator(work / "obj"))
            if (e.path().extension() == ".called") called.insert(e.path().stem().stem().string());
        for (const auto &unit : called) {
            std::error_code ec;
            fs::remove(work / "obj" / (unit + ".o.called"), ec);
        }
        return called;
    }
};
} // namespace p3p3ds::builder

int main(int argc, char **argv) {
    if (fs::path(argv[0]).stem() == "arm-none-eabi-g++") return compiler(argc, argv);
    if (argc != 2) return 2;
    // The memory limit of the job count: 574 MiB for one compiler and 5,022 for twelve must fit (#47).
    for (const auto &[avail, cores, jobs] : {std::tuple{1000LL, 12u, 1u}, {2300LL, 12u, 1u}, {5120LL, 12u, 7u}, {8192LL, 12u, 12u}, {32768LL, 16u, 16u}, {8192LL, 0u, 1u}})
        check(Pipeline::jobs_for(avail, cores) == jobs, std::to_string(avail) + " MiB and " + std::to_string(cores) + " cores give " + std::to_string(jobs) + " jobs");
    const fs::path root = argv[1];
    std::error_code ec;
    fs::remove_all(root, ec);
    PipelineTest t{root / "work", root / "sdk", root / "dkp", {}, {}};
    const auto unit = [&](int n) { return t.gen() / ("generated_unit_000" + std::to_string(n) + ".cpp"); };
    for (int n = 0; n < 3; ++n) write(unit(n), "unit " + std::to_string(n));
    write(t.gen() / "generated_units.hpp", "units");
    write(t.sdk / "include/psprecomp/runtime.hpp", "runtime");
    fs::create_directories(t.cxx().parent_path());
#ifdef _WIN32
    const fs::path self = fs::absolute(fs::path(argv[0]).replace_extension(".exe"));
#else
    const fs::path self = fs::absolute(argv[0]);
#endif
    fs::copy_file(self, t.cxx());

    using Units = std::set<std::string>;
    const Units none, all{"generated_unit_0000", "generated_unit_0001", "generated_unit_0002"}, second{"generated_unit_0001"};
    const fs::path object = t.work / "obj/generated_unit_0001.o";

    check(t.compile() == all, "the first build compiles every unit");
    check(t.compile() == none, "nothing changed: nothing is compiled");

    write(unit(1), "unit 1, changed");
    check(t.compile() == second, "a changed source: that unit alone");
    check(read(object).rfind("unit 1, changed|", 0) == 0, "its object is the new one");
    write(unit(1), "unit 1");
    check(t.compile() == second, "the old source again: compiled again");
    fs::remove(object);
    check(t.compile() == second, "a missing object is compiled");

    write(t.gen() / "generated_units.hpp", "units, changed");
    check(t.compile() == all, "a changed generated header: every unit");
    write(t.sdk / "include/psprecomp/runtime.hpp", "runtime, changed");
    check(t.compile() == all, "a changed runtime header: every unit");
    write(t.sdk / "include/psprecomp/new.hpp", "");
    check(t.compile() == all, "a new runtime header: every unit");
    t.extra_flag = " -DCHANGED";
    check(t.compile() == all, "a changed flag: every unit");
    check(read(object).find("-DCHANGED") != std::string::npos, "the flag reaches the compiler");
    t.extra_opt = " -O3";
    check(t.compile() == second, "a changed optimisation flag of one unit: that unit");
    std::ofstream(t.cxx(), std::ios::binary | std::ios::app) << "another version";
    check(t.compile() == all, "another compiler: every unit");
    check(t.compile() == none, "and then nothing");

    write(unit(1), "@wait");
    check(t.compile(true) == Units{"!Cancelled", "generated_unit_0001"}, "a build can be cancelled while a unit compiles");
    check(read(object) == "half", "the cancelled compiler left half an object");
    write(unit(1), "unit 1");
    check(t.compile() == second, "the half object is not reused, although its source is the old one");
    check(read(object).rfind("unit 1|", 0) == 0, "its object is whole again");

    write(unit(1), "@fail");
    check(t.compile() == Units{"!Compiling", "generated_unit_0001"}, "a failed unit stops the build");
    write(unit(1), "unit 1");
    check(t.compile() == second, "and is compiled again");

    if (failures == 0) std::printf("pipeline compile tests passed\n");
    return failures ? 1 : 0;
}
