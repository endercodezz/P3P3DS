// Fuzz target for the input path of psp_recomp: an ELF/PRX goes through
// Elf32Image::from_bytes, relocation_sites, load_and_relocate, find_module_info,
// scan_imports and analyze_program (which decodes every reached instruction).
// With FUZZ_DEFLATE the target is inflate_raw_deflate instead.
//
// Rejected input must end in psprecomp::Error; any other exception, a crash or
// a sanitizer report is a finding.
//
// Built two ways:
//  * PSPRECOMP_LIBFUZZER: libFuzzer supplies main. From recomp/PSPRecomp, with
//    clang 18 (Linux or WSL), add -DFUZZ_DEFLATE for the deflate target:
//      clang++-18 -std=c++20 -g -O1 -I include -DPSPRECOMP_LIBFUZZER \
//        -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=undefined \
//        src/*.cpp tests/fuzz_elf.cpp -o fuzz_elf
//      ./fuzz_elf -max_len=65536 corpus/
//  * otherwise: a deterministic driver for CTest that mutates synthetic seeds
//    with a fixed seed and replays any files given as arguments (a corpus or a
//    crash file from libFuzzer).
#include "psprecomp/common.hpp"
#include "psprecomp/decoder.hpp"
#include "psprecomp/deflate.hpp"
#include "psprecomp/elf32.hpp"
#include "psprecomp/guest_memory.hpp"
#include "psprecomp/program_analysis.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace {

constexpr std::uint32_t kLoadBase = psprecomp::kDefaultPspUserLoadBase;
// Bounds the work per input; psp_recomp itself allows 131072 per function.
constexpr std::size_t kMaxInstructionsPerFunction = 4096u;

void fuzz_elf(const std::uint8_t *data, std::size_t size) {
    // The decoder takes every 32-bit word; a few thousand straight from the input.
    for (std::size_t offset = 0; offset + 4u <= size && offset < 16384u; offset += 4u) {
        const std::uint32_t word = static_cast<std::uint32_t>(data[offset]) |
                                   (static_cast<std::uint32_t>(data[offset + 1u]) << 8u) |
                                   (static_cast<std::uint32_t>(data[offset + 2u]) << 16u) |
                                   (static_cast<std::uint32_t>(data[offset + 3u]) << 24u);
        const auto instruction = psprecomp::decode_allegrex(word);
        (void)instruction.is_control_flow();
        (void)instruction.has_delay_slot();
    }
    try {
        const auto elf = psprecomp::Elf32Image::from_bytes(std::vector<std::uint8_t>(data, data + size), "fuzz");
        (void)elf.relocation_sites(kLoadBase);
        (void)psprecomp::executable_ranges(elf, kLoadBase);
        psprecomp::GuestMemory memory;
        (void)elf.load_and_relocate(memory, kLoadBase);
        if (const auto module = elf.find_module_info(memory, kLoadBase)) (void)elf.scan_imports(memory, *module);
        (void)psprecomp::analyze_program(elf, memory, kLoadBase, kMaxInstructionsPerFunction);
    } catch (const psprecomp::Error &) {
        // Rejected input: the expected outcome for most mutations.
    }
}

void fuzz_deflate(const std::uint8_t *data, std::size_t size) {
    if (size < 2u) return;
    constexpr std::uint32_t kInput = 0x08900000u;
    constexpr std::uint32_t kOutput = 0x08A00000u;
    // The first two bytes pick the output capacity, so overflow is reached too.
    const std::uint32_t capacity = (static_cast<std::uint32_t>(data[0]) | (static_cast<std::uint32_t>(data[1]) << 8u)) * 16u;
    data += 2u;
    size -= 2u;
    if (size > 0x00100000u) size = 0x00100000u;
    psprecomp::GuestMemory memory;
    for (std::size_t i = 0; i < size; ++i) memory.store8(kInput + static_cast<std::uint32_t>(i), data[i]);
    try {
        (void)psprecomp::inflate_raw_deflate(memory, kOutput, capacity, kInput);
    } catch (const psprecomp::Error &) {
    }
}

void fuzz_one(const std::uint8_t *data, std::size_t size) {
#ifdef FUZZ_DEFLATE
    fuzz_deflate(data, size);
#else
    fuzz_elf(data, size);
#endif
}

} // namespace

#ifdef PSPRECOMP_LIBFUZZER

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t *data, std::size_t size) {
    fuzz_one(data, size);
    return 0;
}

#else

namespace {

void put16(std::vector<std::uint8_t> &bytes, std::size_t offset, std::uint16_t value) {
    bytes[offset] = static_cast<std::uint8_t>(value);
    bytes[offset + 1u] = static_cast<std::uint8_t>(value >> 8u);
}

void put32(std::vector<std::uint8_t> &bytes, std::size_t offset, std::uint32_t value) {
    for (std::size_t i = 0; i < 4u; ++i) bytes[offset + i] = static_cast<std::uint8_t>(value >> (8u * i));
}

void elf_header(std::vector<std::uint8_t> &bytes, std::uint16_t type, std::uint32_t entry) {
    bytes[0] = 0x7Fu; bytes[1] = 'E'; bytes[2] = 'L'; bytes[3] = 'F';
    bytes[4] = 1u; bytes[5] = 1u; bytes[6] = 1u;
    put16(bytes, 16u, type);
    put16(bytes, 18u, 8u); // EM_MIPS
    put32(bytes, 20u, 1u);
    put32(bytes, 24u, entry);
    put32(bytes, 28u, 52u);
    put16(bytes, 40u, 52u);
    put16(bytes, 42u, 32u);
    put16(bytes, 44u, 1u);
    put16(bytes, 46u, 40u);
}

void load_segment(std::vector<std::uint8_t> &bytes, std::uint32_t offset, std::uint32_t address, std::uint32_t size) {
    put32(bytes, 52u, 1u); // PT_LOAD
    put32(bytes, 56u, offset);
    put32(bytes, 60u, address);
    put32(bytes, 64u, address);
    put32(bytes, 68u, size);
    put32(bytes, 72u, size);
    put32(bytes, 76u, 5u);
    put32(bytes, 80u, 16u);
}

/// An executable with branches, a call and a return.
std::vector<std::uint8_t> code_elf() {
    std::vector<std::uint8_t> bytes(0xC0u, 0u);
    elf_header(bytes, 2u, kLoadBase);
    load_segment(bytes, 0x80u, kLoadBase, 0x40u);
    const std::uint32_t code[] = {
        0x24080000u, // addiu t0, zero, 0
        0x11000002u, // beq   t0, zero, +2
        0x25080001u, // addiu t0, t0, 1
        0x0E201008u, // jal   0x08804020
        0x00000000u, // nop
        0x03E00008u, // jr    ra
        0x00000000u, // nop
        0x00000000u,
        0x24020002u, // 0x08804020: addiu v0, zero, 2
        0x03E00008u, // jr    ra
        0x00000000u,
    };
    for (std::size_t i = 0; i < std::size(code); ++i) put32(bytes, 0x80u + i * 4u, code[i]);
    return bytes;
}

/// A PRX with section headers and PSP relocation records.
std::vector<std::uint8_t> relocation_prx() {
    std::vector<std::uint8_t> bytes(0x1B8u, 0u);
    elf_header(bytes, psprecomp::kElfTypePspPrx, 0u);
    put32(bytes, 32u, 0x140u);
    put16(bytes, 48u, 3u);
    load_segment(bytes, 0x100u, 0u, 16u);
    put32(bytes, 0x100u, 0x00000020u); // R_MIPS_32
    put32(bytes, 0x104u, 0x0C000000u); // R_MIPS_26
    put32(bytes, 0x108u, 0x3C020000u); // R_MIPS_HI16
    put32(bytes, 0x10Cu, 0x24421234u); // R_MIPS_LO16
    const std::uint32_t types[4] = {2u, 4u, 5u, 6u};
    for (std::uint32_t i = 0; i < 4u; ++i) {
        put32(bytes, 0x110u + i * 8u, i * 4u);
        put32(bytes, 0x114u + i * 8u, types[i]);
    }
    const std::size_t text = 0x140u + 40u;
    put32(bytes, text + 4u, 1u);
    put32(bytes, text + 8u, 6u);
    put32(bytes, text + 16u, 0x100u);
    put32(bytes, text + 20u, 16u);
    put32(bytes, text + 32u, 4u);
    const std::size_t rel = 0x140u + 80u;
    put32(bytes, rel + 4u, psprecomp::kSectionTypePspRel);
    put32(bytes, rel + 16u, 0x110u);
    put32(bytes, rel + 20u, 32u);
    put32(bytes, rel + 28u, 1u);
    put32(bytes, rel + 32u, 4u);
    put32(bytes, rel + 36u, 8u);
    return bytes;
}

/// A stored (uncompressed) raw deflate block, behind the two capacity bytes.
std::vector<std::uint8_t> deflate_stream() {
    return {0x40u, 0x00u, 0x01u, 0x05u, 0x00u, 0xFAu, 0xFFu, 'h', 'e', 'l', 'l', 'o'};
}

struct Random {
    std::uint64_t state;
    std::uint32_t next() {
        state ^= state << 13u;
        state ^= state >> 7u;
        state ^= state << 17u;
        return static_cast<std::uint32_t>(state);
    }
    std::uint32_t below(std::uint32_t bound) { return bound == 0u ? 0u : next() % bound; }
};

/// Bit flips, interesting values in 16/32-bit fields, truncation and growth.
std::vector<std::uint8_t> mutate(std::vector<std::uint8_t> bytes, Random &random) {
    static constexpr std::uint32_t kInteresting[] = {0u, 1u, 0x7Fu, 0x80u, 0xFFu, 0xFFFFu, 0x7FFFFFFFu,
                                                     0x80000000u, 0xFFFFFFFFu, 0x08804000u, 52u, 32u, 40u};
    const std::uint32_t edits = 1u + random.below(4u);
    for (std::uint32_t edit = 0; edit < edits && !bytes.empty(); ++edit) {
        const std::size_t at = random.below(static_cast<std::uint32_t>(bytes.size()));
        switch (random.below(5u)) {
        case 0: bytes[at] ^= static_cast<std::uint8_t>(1u << random.below(8u)); break;
        case 1: bytes[at] = static_cast<std::uint8_t>(random.next()); break;
        case 2:
            if (at + 4u <= bytes.size()) put32(bytes, at & ~std::size_t{3}, kInteresting[random.below(std::size(kInteresting))]);
            break;
        case 3:
            if (at + 2u <= bytes.size()) put16(bytes, at & ~std::size_t{1}, static_cast<std::uint16_t>(kInteresting[random.below(std::size(kInteresting))]));
            break;
        default: bytes.resize(random.below(static_cast<std::uint32_t>(bytes.size() * 2u + 1u))); break;
        }
    }
    return bytes;
}

} // namespace

int main(int argc, char **argv) {
    try {
        // Files given as arguments are replayed as they are (a saved corpus or crash).
        for (int i = 1; i < argc; ++i) {
            std::ifstream in(argv[i], std::ios::binary);
            const std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(in), {}};
            fuzz_one(bytes.data(), bytes.size());
        }
#ifdef FUZZ_DEFLATE
        const std::vector<std::vector<std::uint8_t>> seeds{deflate_stream()};
#else
        const std::vector<std::vector<std::uint8_t>> seeds{code_elf(), relocation_prx()};
#endif
        Random random{0x5053505265636F6Du};
        std::size_t runs = 0;
        for (const auto &seed : seeds) {
            fuzz_one(seed.data(), seed.size());
            for (int round = 0; round < 400; ++round, ++runs) {
                const auto input = mutate(seed, random);
                fuzz_one(input.data(), input.size());
            }
        }
        std::printf("fuzz: %zu mutated inputs, %d files: no crash, every rejection a psprecomp::Error\n", runs, argc - 1);
        return 0;
    } catch (const std::exception &error) {
        std::fprintf(stderr, "fuzz: unexpected %s outside psprecomp::Error\n", error.what());
        return 1;
    }
}

#endif
