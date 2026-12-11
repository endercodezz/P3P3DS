// Native memcpy / memset (profiles/p3p/config/p3p_native_libc.hpp) against
// the game's own routines run by the interpreter: memory and every GPR, for
// random sizes, alignments, overlaps and VRAM destinations, both the bulk and
// the per-access paths. Needs the decrypted EBOOT (argv[1]); exit 77 without.
#include "p3p3ds/interpreter.hpp"
#include "p3p_native_libc.hpp"
#include "p3p_particle_vertices.hpp"
#include "p3p_native_trig.hpp"
#include "p3p_keyframe_channels.hpp"
#include "p3p_native_matrix.hpp"
#include "p3p_native_record_scan.hpp"
#include "p3p_model_names.hpp"
#include "psprecomp/elf32.hpp"

#include <cstring>
#include <filesystem>
#include <iostream>
#include <random>
#include <vector>

namespace {
constexpr std::uint32_t kArena = 0x09000000u, kVram = 0x04000000u, kSize = 0x10000u, kReturn = 0x08A00000u;

struct Snapshot { std::vector<std::uint8_t> ram, vram; };
Snapshot snapshot(psprecomp::Runtime &rt) {
    Snapshot s{std::vector<std::uint8_t>(kSize), std::vector<std::uint8_t>(kSize)};
    rt.memory().copy_out(kArena, s.ram);
    rt.memory().copy_out(kVram, s.vram);
    return s;
}
void restore(psprecomp::Runtime &rt, const Snapshot &s) {
    rt.memory().copy_in(kArena, s.ram);
    rt.memory().copy_in(kVram, s.vram);
}

bool test_keyframe_channels(psprecomp::Runtime &rt) {
    constexpr unsigned input = kArena + 128, output = kArena + 4096;
    for (unsigned trial = 0; trial < 68; ++trial) {
        psprecomp::AllegrexContext start{};
        auto &r = start.gpr;
        start.pc = 0x08B57CB4u;
        r[16] = trial < 64 ? 1024 : 7;
        r[17] = input;
        r[18] = trial < 64 ? 2 : (trial % 4) * 2;
        r[21] = trial == 67 ? ((input + 2) | 0x40000000u) : output;
        for (unsigned i = 0; i < r[16]; ++i)
            rt.memory().store16(input + i * r[18], static_cast<std::uint16_t>(1024 * trial + i));

        std::array<std::uint8_t, 8192> initial{}, expected{}, actual{};
        rt.memory().copy_out(kArena, initial);
        p3p3ds::Interpreter interpreter;
        interpreter.stop_pcs = {0x08B57CD0u};
        auto guest = start;
        interpreter.run(rt, guest, 40000, false);
        rt.memory().copy_out(kArena, expected);
        rt.memory().copy_in(kArena, initial);
        auto native = start;
        psprecomp::decode_keyframe_channels(rt, native);
        if (trial < 64 && native.gpr[16] != 1) return false;
        interpreter.run(rt, native, 40000, false);
        rt.memory().copy_out(kArena, actual);
        if (guest.pc != 0x08B57CD0u || native.pc != guest.pc ||
            native.gpr != guest.gpr || expected != actual ||
            std::memcmp(native.fpr.data(), guest.fpr.data(), sizeof native.fpr)) {
            std::cerr << "Keyframe channel mismatch on trial " << trial << "\n";
            return false;
        }
    }
    return true;
}

bool test_animation_trig(psprecomp::Runtime &rt, std::mt19937 &rng) {
    constexpr std::uint32_t edge[] = {0, 0x80000000, 1, 0x3fc90fdb, 0x7fc12345,
                                      0x7f800000, 0xff800000, 0x7f7fffff};
    for (unsigned trial = 0; trial < 4096; ++trial) {
        const bool cosine = trial & 1;
        psprecomp::AllegrexContext start{};
        start.pc = cosine ? 0x08B67DE4u : 0x08B67FACu;
        start.gpr[29] = kArena + 32;
        start.gpr[31] = kReturn;
        start.vfpu_ctrl[0] = rng();
        start.vfpu_ctrl[1] = rng();
        start.vfpu_ctrl[2] = (trial % 7 == 0) ? rng() : 0;
        start.set_vfpu_scalar_bits_ct<32>(rng());
        const std::uint32_t arg = trial % 5 ? edge[(trial / 2) % std::size(edge)] : rng();
        start.fpr[12] = std::bit_cast<float>(arg);
        auto guest = start;
        p3p3ds::Interpreter interpreter;
        interpreter.stop_pcs = {kReturn};
        interpreter.run(rt, guest, 16, false);
        std::array<std::uint8_t, 8> expected{}, actual{};
        rt.memory().copy_out(kArena + 16, expected);
        rt.memory().copy_in(kArena + 16, actual);
        auto native = start;
        auto view = rt.memory().aot_fast_view();
        if (cosine) psprecomp::p3p_native_trig<true>(rt, native, view);
        else psprecomp::p3p_native_trig<false>(rt, native, view);
        rt.memory().copy_out(kArena + 16, actual);
        if (guest.pc != kReturn || native.gpr != guest.gpr || expected != actual ||
            native.vfpu_ctrl != guest.vfpu_ctrl ||
            std::memcmp(native.fpr.data(), guest.fpr.data(), sizeof native.fpr) ||
            std::memcmp(native.vfpu.data(), guest.vfpu.data(), sizeof native.vfpu)) {
            std::cerr << "Animation trig mismatch on trial " << trial << "\n";
            return false;
        }
    }
    return true;
}

bool test_particle_vertices(psprecomp::Runtime &rt, std::mt19937 &rng) {
    auto &memory = rt.memory();
    for (unsigned trial = 0; trial < 120; ++trial) {
        std::array<std::uint8_t, 4096> original, expected, observed;
        for (auto &byte : original) byte = static_cast<std::uint8_t>(rng());
        memory.copy_in(kArena, original);
        psprecomp::AllegrexContext start{};
        auto &r = start.gpr;
        for (unsigned i = 1; i < 32; ++i) r[i] = rng();
        r[17] = kArena;
        r[6] = kArena + 1024;
        r[7] = kArena + 128;
        r[8] = kArena + 512;
        r[9] = kArena + 704;
        if (trial % 5 == 0) r[7] = (r[6] + 12) | 0x40000000u;
        r[10] = rng() % 8;
        memory.store32(r[17] + 4, trial % 2 ? 4 : 0);
        memory.store32(r[17] + 8, r[10] + 1 + trial % 26);
        memory.copy_out(kArena, original);
        start.pc = 0x08ADB9F4u;
        p3p3ds::Interpreter interpreter;
        interpreter.stop_pcs = {0x08ADBA74u};
        auto guest = start;
        interpreter.run(rt, guest, 2048, false);
        memory.copy_out(kArena, expected);
        memory.copy_in(kArena, original);
        auto native = start;
        psprecomp::pack_particle_vertices(rt, native);
        if (trial % 5 && trial % 26 && native.gpr[10] == start.gpr[10]) return false;
        interpreter.run(rt, native, 2048, false);
        memory.copy_out(kArena, observed);
        if (guest.pc != 0x08ADBA74u || native.pc != guest.pc ||
            native.gpr != guest.gpr || expected != observed ||
            std::memcmp(native.fpr.data(), guest.fpr.data(), sizeof native.fpr)) {
            std::cerr << "Particle vertex mismatch on trial " << trial << "\n";
            return false;
        }
    }
    return true;
}

bool test_matrix_mul(psprecomp::Runtime &rt, std::mt19937 &rng) {
    constexpr std::uint32_t entry = 0x08B57284u;
    for (unsigned trial = 0; trial < 256; ++trial) {
        std::array<std::uint8_t, 256> input{}, expected{}, actual{};
        for (unsigned i = 0; i < input.size(); i += sizeof(float)) {
            const float value = static_cast<float>(static_cast<int32_t>(rng())) / 65536.0f;
            std::memcpy(input.data() + i, &value, sizeof value);
        }
        rt.memory().copy_in(kArena, input);
        psprecomp::AllegrexContext start{};
        start.pc = entry;
        for (auto &v : start.fpr) v = std::bit_cast<float>(static_cast<std::uint32_t>(rng()));
        for (auto &v : start.vfpu) v = static_cast<float>(rng());
        for (auto &v : start.vfpu_ctrl) v = rng();
        start.gpr[4] = kArena + 16 * (trial % 9);
        start.gpr[5] = kArena;
        start.gpr[6] = kArena + 16 * (trial % 5);
        start.gpr[31] = kReturn;
        auto guest = start;
        p3p3ds::Interpreter interpreter;
        interpreter.stop_pcs = {kReturn};
        interpreter.run(rt, guest, 32, false);
        rt.memory().copy_out(kArena, expected);
        rt.memory().copy_in(kArena, input);
        auto native = start;
        psprecomp::p3p_native_matrix_mul(rt, native, rt.memory().aot_fast_view());
        native.pc = native.gpr[31]; // generated leaf caller handles jr ra
        rt.memory().copy_out(kArena, actual);
        if (actual != expected || native.pc != guest.pc || native.gpr != guest.gpr ||
            std::memcmp(native.fpr.data(), guest.fpr.data(), sizeof native.fpr) ||
            native.vfpu_ctrl != guest.vfpu_ctrl ||
            std::memcmp(native.vfpu.data(), guest.vfpu.data(), sizeof native.vfpu) != 0) {
            std::cerr << "Matrix multiply differs at trial " << trial << "\n";
            return false;
        }
    }
    // Stress payload preservation against the AOT reference, including
    // infinities, distinct NaNs, signed zero and subnormal inputs.
    psprecomp::matrix_check_enabled = true;
    for (unsigned trial = 0; trial < 128; ++trial) {
        const std::uint32_t special[] = {0u, 0x80000000u, 1u, 0x7f800000u,
                                         0x7fc12345u, 0xffc54321u};
        for (unsigned i = 0; i < 32; ++i)
            rt.memory().store32(kArena + 4 * i, special[rng() % std::size(special)]);
        psprecomp::AllegrexContext ctx{};
        ctx.gpr[4] = kArena + (trial % 8) * 16;
        ctx.gpr[5] = kArena;
        ctx.gpr[6] = kArena + 64;
        psprecomp::p3p_native_matrix_mul(rt, ctx, rt.memory().aot_fast_view());
    }
    psprecomp::matrix_check_enabled = false;
    return psprecomp::matrix_checked == 128 && psprecomp::matrix_mismatches == 0;
}

bool test_record_scans(psprecomp::Runtime &rt, std::mt19937 &rng) {
    auto &mem = rt.memory();
    const auto header = [&mem](std::uint32_t base, std::uint16_t tag, std::uint32_t end, std::uint32_t first) {
        mem.store16(base, tag);
        mem.store32(base + 4u, end);
        mem.store32(base + 8u, first);
    };
    const auto record = [&mem](std::uint32_t address, std::uint16_t tag, std::uint32_t stride) {
        mem.store16(address, tag);
        mem.store32(address + 4u, stride);
    };

    const std::uint32_t records = kArena + 1u;
    header(records, 0x1234u, 58u, 16u);
    record(records + 16u, 0x8003u, 13u);
    record(records + 29u, 4u, 19u);
    record(records + 48u, 3u, 10u);

    const std::uint32_t short_tail = kArena + 64u;
    header(short_tail, 0u, 23u, 12u);
    record(short_tail + 12u, 3u, 8u);
    record(short_tail + 20u, 4u, 100u);

    const std::uint32_t backwards = kArena + 128u;
    header(backwards, 0u, 64u, 32u);
    record(backwards + 32u, 3u, 0xFFFFFFF0u);
    record(backwards + 16u, 3u, 48u);

    const std::uint32_t mirrored = kVram + psprecomp::GuestMemory::kVramSize - 18u;
    header(mirrored, 0u, 32u, 12u);
    record(mirrored + 12u, 3u, 8u);
    record(mirrored + 20u, 0x8004u, 12u);

    const std::uint32_t empty = kArena + 256u;
    header(empty, 7u, 12u, 12u);
    const std::uint32_t negative_tag = kArena + 272u;
    header(negative_tag, 0x8003u, 64u, 20u);

    struct Case { std::uint32_t base, filter, index; };
    const Case cases[] = {
        {0u, 3u, 0u}, {empty, 3u, 0u}, {negative_tag, 3u, 0u},
        {records, 0u, 0u}, {records, 0u, 2u}, {records, 3u, 0u},
        {records, 3u, 1u}, {records, 3u, 2u}, {records, 3u, 0xFFFFFFFFu},
        {records, 0x8003u, 0u}, {records, 4u, 0u}, {records | 0x40000000u, 0u, 1u},
        {short_tail, 0u, 1u}, {short_tail, 4u, 0u}, {short_tail, 5u, 0u},
        {backwards, 3u, 1u}, {backwards, 3u, 2u},
        {mirrored, 4u, 0u}, {mirrored, 0u, 1u},
    };

    for (const auto &test : cases) {
        for (const bool find : {false, true}) {
            psprecomp::AllegrexContext start;
            for (std::size_t reg = 1; reg < start.gpr.size(); ++reg) start.gpr[reg] = rng();
            start.gpr[4] = test.base;
            start.gpr[5] = test.filter;
            start.gpr[6] = test.index;
            start.gpr[31] = kReturn;

            auto guest = start;
            guest.pc = find ? 0x08B4F890u : 0x08B4F824u;
            p3p3ds::Interpreter interpreter;
            interpreter.stop_pcs = {kReturn};
            interpreter.run(rt, guest, 2000u, false);

            auto native = start;
            const auto view = mem.aot_fast_view();
            if (find) psprecomp::p3p_native_record_find(rt, native, view);
            else psprecomp::p3p_native_record_count(rt, native, view);

            if (guest.pc != kReturn || guest.gpr != native.gpr) {
                std::cerr << "record " << (find ? "find" : "count") << " base=" << std::hex << test.base
                          << " filter=" << test.filter << " index=" << test.index << std::dec << '\n';
                for (std::size_t reg = 0; reg < native.gpr.size(); ++reg) {
                    if (native.gpr[reg] != guest.gpr[reg])
                        std::cerr << "reg " << reg << ' ' << std::hex << native.gpr[reg] << " != "
                                  << guest.gpr[reg] << std::dec << '\n';
                }
                return false;
            }
        }
    }
    return true;
}
// Compare through the first instruction after the full name loop. Short names
// after longer ones also check the untouched tail of the guest stack buffer.
bool test_model_names(psprecomp::Runtime &rt, std::mt19937 &rng) {
    auto &mem = rt.memory();
    constexpr auto base = kArena + 256u, stack = kArena + 8192u;
    for (unsigned trial = 0; trial < 120; ++trial) {
        const bool wall = trial % 2 == 0;
        const unsigned tag = wall ? 4 : 5, records = 1 + rng() % 16;
        mem.store16(base, 1);
        mem.store32(base + 4, 12 + records * 96);
        mem.store32(base + 8, 12);
        for (unsigned i = 0; i < records; ++i) {
            const auto child = base + 12 + 96 * i;
            mem.store16(child, i == 0 || rng() % 3 ? tag : 33);
            mem.store32(child + 4, 96);
            std::string name = rng() % 2 ? "kabe_special" : "atari_0other";
            if (rng() % 3 == 0) name.resize(rng() % name.size());
            if (trial % 5 == 0 && i + 1 == records) {
                mem.store16(child, tag);
                name.assign(70, 'x'); // fallback after earlier matches
            }
            mem.copy_in(child + 16, {reinterpret_cast<const std::uint8_t *>(name.c_str()), name.size() + 1});
        }
        psprecomp::AllegrexContext start{};
        for (unsigned reg = 1; reg < 32; ++reg) start.gpr[reg] = rng();
        start.gpr[17] = 0;
        start.gpr[18] = base;
        start.gpr[29] = stack;
        start.gpr[19] = wall ? 'k' : 'a';
        start.gpr[21] = wall ? 'a' : 't';
        start.gpr[22] = wall ? 'b' : 'r';
        start.gpr[23] = wall ? 'e' : 'i';
        start.gpr[30] = '_';
        start.pc = wall ? 0x08ABCA54u : 0x08ABC950u;
        const auto exit = wall ? 0x08ABC75Cu : 0x08ABC9F8u;
        p3p3ds::Interpreter interpreter;
        interpreter.stop_pcs = {exit};
        std::array<std::uint8_t, 96> original{}, expected{}, observed{};
        for (auto &byte : original) byte = static_cast<std::uint8_t>(rng());
        mem.copy_in(stack + 354, original);
        auto guest = start;
        interpreter.run(rt, guest, 1000000, false);
        mem.copy_out(stack + 354, expected);
        mem.copy_in(stack + 354, original);
        auto native = start;
        if (wall) psprecomp::scan_model_names<4>(rt, native);
        else psprecomp::scan_model_names<5>(rt, native);
        if ((native.gpr[17] == 0) != (trial % 5 == 0)) return false;
        interpreter.run(rt, native, 1000000, false);
        mem.copy_out(stack + 354, observed);
        if (native.pc != exit || guest.pc != exit || native.gpr != guest.gpr || expected != observed) return false;
    }
    return true;
}
} // namespace

int main(int argc, char **argv) {
    if (argc < 2 || !std::filesystem::exists(argv[1])) {
        std::cout << "test_native_libc: no EBOOT, skipped\n";
        return 77;
    }
    psprecomp::Runtime rt;
    psprecomp::Elf32Image::from_file(argv[1]).load_and_relocate(rt.memory());
    std::mt19937 rng(7u);
    if (!test_keyframe_channels(rt) || !test_animation_trig(rt, rng) || !test_particle_vertices(rt, rng) || !test_matrix_mul(rt, rng) || !test_record_scans(rt, rng) || !test_model_names(rt, rng)) return 1;
    rng.seed(7u);
    int failures = 0;
    for (int iteration = 0; iteration < 6000 && failures < 5; ++iteration) {
        const bool set = (iteration % 3) == 2;
        const std::uint32_t n = rng() % (iteration % 50 == 0 ? 9000u : 200u);
        const bool vram = (iteration % 17) == 0;
        std::uint32_t dst = (vram ? kVram : kArena) + 0x100u + rng() % 512u;
        std::uint32_t src = kArena + 0x100u + rng() % 512u;
        if (iteration % 4 == 0) { src = kArena + 0x4000u + rng() % 64u; dst = (vram ? kVram : kArena) + 0x8000u + rng() % 64u; }
        if (iteration % 5 == 0) { dst &= ~3u; src &= ~3u; }
        if (iteration % 7 == 0 && !vram) dst = src + (rng() % 40u) - 20u; // overlaps
        if (iteration % 13 == 0) src = kVram + 0x2000u + rng() % 256u; // video memory sources
        std::vector<std::uint8_t> noise(kSize);
        for (auto &b : noise) b = static_cast<std::uint8_t>(rng());
        rt.memory().copy_in(kArena, noise);
        rt.memory().copy_in(kVram, noise);

        psprecomp::AllegrexContext start;
        for (int i = 1; i < 32; ++i) start.gpr[i] = rng();
        start.gpr[4] = dst;
        start.gpr[5] = set ? ((iteration % 9 == 2) ? 0u : rng()) : src;
        start.gpr[6] = n;
        start.gpr[31] = kReturn;
        const std::uint32_t entry = set ? 0x08B73CF0u : 0x08B73910u;
        const Snapshot before = snapshot(rt);

        psprecomp::AllegrexContext guest = start;
        guest.pc = entry;
        p3p3ds::Interpreter interpreter;
        interpreter.stop_pcs = {kReturn};
        interpreter.run(rt, guest, 10'000'000u, false);
        if (guest.pc != kReturn) { std::cerr << "interpreter did not return\n"; return 1; }
        const Snapshot expected = snapshot(rt);

        for (const bool bulk : {false, true}) {
            restore(rt, before);
            psprecomp::AllegrexContext native = start;
            const auto view = rt.memory().aot_fast_view();
            if (set) bulk ? psprecomp::p3p_native_memset_impl<true>(rt, native, view)
                          : psprecomp::p3p_native_memset_impl<false>(rt, native, view);
            else bulk ? psprecomp::p3p_native_memcpy_impl<true>(rt, native, view)
                      : psprecomp::p3p_native_memcpy_impl<false>(rt, native, view);
            const Snapshot got = snapshot(rt);
            bool same = got.ram == expected.ram && got.vram == expected.vram;
            for (int i = 1; i < 32; ++i)
                if (native.gpr[i] != guest.gpr[i]) {
                    same = false;
                    std::cerr << "reg " << i << " " << std::hex << native.gpr[i] << " != " << guest.gpr[i] << std::dec << "\n";
                }
            if (!same) {
                std::cerr << (set ? "memset" : "memcpy") << " n=" << n << " dst=" << std::hex << dst << " src=" << src
                          << std::dec << " bulk=" << bulk << " iteration " << iteration << "\n";
                ++failures;
                break;
            }
        }
    }
    std::cout << "test_native_libc: " << (failures == 0 ? "all checks passed" : "FAILED") << "\n";
    return failures == 0 ? 0 : 1;
}
