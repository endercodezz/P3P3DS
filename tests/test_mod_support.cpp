// SPDX-License-Identifier: GPL-3.0-or-later
#include "../profiles/p3p/config/mod_support.hpp"
#include <filesystem>
#include <iostream>

using namespace p3p3ds::profile::mods;
namespace {
unsigned calls;
AllegrexContext saved;
#define CHECK(x) do { if (!(x)) { std::cerr << __LINE__ << ": " << #x << "\n"; return 1; } } while (0)
}

namespace psprecomp {
void recomp_unit_0204(Runtime &, AllegrexContext &ctx) {
    ++calls;
    saved = ctx;
}
}

struct Oversized final : p3p3ds::vfs::Source {
    mutable bool read_called{};
    std::uint64_t size() const override { return std::uint64_t{1} << 32; }
    std::size_t read(std::uint64_t, void *, std::size_t) const override {
        read_called = true;
        return 0;
    }
};

int main(int argc, char **argv) {
    CHECK(argc == 2);
    Runtime rt;
    auto &mem = rt.memory();
    mem.store32(base + capacity, 0xabcdef);
    const std::filesystem::path root(argv[1]);
    p3p3ds::vfs::HostFileSystem fs(root);
    auto *scratch = mem.raw_pointer(base, capacity);
    Oversized huge;
    CHECK(!cpk::work_bytes(huge, scratch, capacity) && !huge.read_called);
    for (const auto &item : std::filesystem::directory_iterator(root)) {
        if (!item.is_regular_file()) continue;
        const auto name = item.path().filename().string();
        auto file = fs.open(name);
        CHECK(file);
        const auto bytes = cpk::work_bytes(*file, scratch, capacity);
        if (bool(bytes) != name.starts_with("ok")) {
            std::cerr << name << " work=" << bytes << "\n";
            return 1;
        }
        if (bytes) {
            CHECK(bytes <= capacity && !(bytes % 64));
            CHECK(!cpk::work_bytes(*file, scratch, bytes - 1));
        }
    }

    p3p3ds::KernelState k, empty;
    k.io().alias("ms0:/PSP/P3P", std::make_shared<p3p3ds::vfs::HostFileSystem>(root / "mods", true));
    mem.store32(first_return - 8, 0x0C000000u | (bind_cpk >> 2));
    mem.store32(bind_dir, 0x27BDFFE0u);
    for (auto pc : {bind_cpk, bind_dir, status, delay})
        rt.register_function(pc, psprecomp::recomp_unit_0204, "recomp_unit_0204");
    const auto functions = rt.function_count();
    AllegrexContext original;
    original.pc = bind_cpk;
    original.gpr[31] = first_return;
    original.gpr[4] = 123;
    original.vfpu[3] = 42;
    original.hi = 77;
    for (unsigned trial = 0; trial < 5; ++trial) {
        install(rt, k);
        CHECK(boot.plan.blocks[1] && boot.plan.blocks[2] && !boot.plan.blocks[3]);
        CHECK(boot.plan.sizes[1] > 0xf0000 && boot.plan.sizes[2] < 8192);
        CHECK(boot.plan.blocks[1] + boot.plan.sizes[1] + header == boot.plan.blocks[2]);
        CHECK(boot.plan.size <= capacity && mem.load32(base + capacity) == 0xabcdef);
        auto ctx = original;
        calls = 0;
        intercept(rt, ctx);
        CHECK(ctx.pc == bind_cpk && ctx.gpr[31] == resume);
        if (trial == 0) {
            install(rt, empty);
            CHECK(!rt.has_function(resume) && !boot.owner);
            continue;
        }
        ctx.vfpu[3] = 0;
        ctx.hi = 0;
        ctx.gpr[2] = trial == 1 ? 1 : 0;
        advance(rt, ctx);
        if (trial > 1) {
            for (unsigned i = 0; i < max_polls; ++i) {
                CHECK(ctx.pc == status);
                mem.store32(ctx.gpr[5], trial == 2 ? 2 : trial == 3 ? 4 : i % 2);
                advance(rt, ctx);
                if (ctx.pc != delay) break;
                advance(rt, ctx);
            }
        }
        if (trial != 4) {
            CHECK(!calls && ctx.pc == bind_cpk && ctx.gpr[7] == boot.plan.blocks[2]);
            ctx.gpr[2] = 1;
            advance(rt, ctx);
        }
        CHECK(calls == 1 && !boot.owner && !rt.has_function(resume));
        CHECK(saved.pc == original.pc && saved.gpr == original.gpr && saved.hi == original.hi &&
              saved.vfpu == original.vfpu && rt.function_count() == functions);
    }
    install(rt, k);
    install(rt, empty);
    CHECK(!boot.owner && rt.function_count() == functions);
}
