#pragma once
// P3P3DS Builder pipeline: user's ULUS-10512 ISO -> p3p3ds.3dsx.
//
//   1. read EBOOT.BIN and PARAM.SFO from the ISO, check the disc ID
//   2. decrypt EBOOT.BIN (psp_eboot.cpp), check the reference SHA-256
//   3. generate the AOT C++ units (bundled psp_recomp)
//   4. compile them with the user's devkitARM, one job per core
//   5. link with the prebuilt runtime objects shipped in sdk/lib
//   6. smdhtool + 3dsxtool (romfs: the decrypted EBOOT)
//
// Everything the game is not involved in (runtime, HLE, GPU renderer) is
// prebuilt in the release package; only code derived from the user's own
// executable is generated and compiled on the user's machine. Steps 3-4 are
// cached in the work directory, so an interrupted build resumes.
//
// Runs on Windows (CreateProcessW, job object) and on POSIX hosts
// (posix_spawn); tool names get the host executable suffix.
#include "translation.hpp"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <stdexcept>
#include <string>
#include <vector>

namespace p3p3ds::builder {

struct Settings {
    std::filesystem::path iso, devkitpro, sdk, work, output; // output: the .3dsx file
    unsigned jobs{};                                          // 0: automatic
    // A translation (translation.hpp): its EBOOT patch goes into the build, its game
    // files to <sd>/p3p3ds/mods/bind once the .3dsx is ready (nothing when sd is empty).
    std::string translation;                       // catalog id; "": the original
    std::filesystem::path translation_package, sd, tools; // tools: p3p-cpk
    bool replace{};                                // another mod in bind/ becomes bind.old
};

// devkitPro is missing or incomplete: the user has to install it.
struct NoDevkitPro : std::runtime_error {
    using std::runtime_error::runtime_error;
};

struct Progress {
    std::string step;        // short user-facing description
    double fraction{};       // 0..1 over the whole build
    double eta_seconds{-1};  // < 0: unknown
    unsigned units_done{}, units_total{};
};

// Runs a program (argv[0]: its full path) with stdout and stderr in log_file and
// returns its exit code. Kills it and throws "Cancelled." once `cancel` is set.
// `job`: a Windows job object to put the child in (nullptr: none; unused on POSIX).
int run_program(const std::vector<std::filesystem::path> &argv, const std::filesystem::path &log_file,
                const std::atomic<bool> &cancel, void *job = nullptr);

class Pipeline {
public:
    using Report = std::function<void(const Progress &)>;
    using Log = std::function<void(const std::string &)>;
    Pipeline(Settings settings, Report report, Log log);
    // Runs the whole build; throws std::runtime_error with a user-facing message.
    void run();
    void cancel() { cancelled_ = true; }

    // Validation helpers for the wizard.
    static std::string check_iso(const std::filesystem::path &iso);           // "" when it is ULUS-10512
    static std::string check_devkitpro(const std::filesystem::path &root);    // "" when usable
    static std::filesystem::path find_devkitpro();                            // best guess, may be empty
    static unsigned automatic_jobs();
    static unsigned jobs_for(long long avail_mib, unsigned cores);            // memory limit of the above

private:
    friend struct PipelineTest; // tests/test_pipeline_compile.cpp
    Settings s_;
    Report report_;
    Log log_;
    std::atomic<bool> cancelled_{false};
    std::filesystem::path elf_, gen_, obj_;
    std::string elf_sha_;
    const profile::Translation *translation_{};
    TranslationFiles translation_files_;
    // Compiler flags of every unit, and those of one unit (hot units differ).
    std::string compile_flags_;
    std::function<std::string(const std::filesystem::path &)> opt_flags_;
    void *job_{}; // Windows job object: child tools die with the builder (unused on POSIX)

    void check_translation();
    void decrypt();
    void generate();
    void compile();
    void link_and_package();
    void install_translation();
    void progress(const std::string &step, double fraction, double eta = -1, unsigned done = 0, unsigned total = 0);
    // argv[0] is the tool's full path; stdout and stderr go to log_file.
    int run_tool(const std::vector<std::filesystem::path> &argv, const std::filesystem::path &log_file);
};

} // namespace p3p3ds::builder
