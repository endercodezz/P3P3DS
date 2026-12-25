// SPDX-License-Identifier: GPL-3.0-or-later
// vrcp, vnrcp, vrsq, vsqrt and vasin (PSPRecomp vfpu_arith.hpp, #264) against the bits of a PSP.
// The rows are the special values and every ninth other row of pspautotests
// cpu/vfpu/exact.expected; with the transcript as the argument all its rows are compared.
// Zero, infinity and invalid results must be equal. The others may miss by the tolerance below;
// the number of equal ones may not fall.
#include "psprecomp/allegrex_context.hpp"

#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <string>

namespace {
int failures = 0;
std::map<std::string, int> equal;

void check(const std::string &name, std::uint32_t input, std::uint32_t want) {
    const float x = std::bit_cast<float>(input);
    const float got = name == "rcp" ? psprecomp::vfpu_rcp(x) : name == "nrcp" ? psprecomp::vfpu_nrcp(x) : name == "rsq" ? psprecomp::vfpu_rsq(x)
                    : name == "sqrt" ? psprecomp::vfpu_sqrt(x) : psprecomp::vfpu_asin(x);
    const auto bits = std::bit_cast<std::uint32_t>(got);
    if (bits == want) { ++equal[name]; return; }
    const std::uint32_t size = want & 0x7FFFFFFFu;
    if (size != 0u && size < 0x7F800000u) {
        const double psp = std::bit_cast<float>(want), off = std::fabs(got - psp);
        // One step of 22 bits; vasin: near 1 the PSP itself is up to 2.2e-4 off.
        if (name == "asin" ? off <= (std::fabs(x) > 0.99f ? 3e-4 : 4.0 / 8388608.0) : ((bits > want ? bits - want : want - bits) == 4u)) return;
    }
    ++failures;
    std::cerr << std::hex << name << "(" << input << ") = " << bits << ", PSP " << want << std::dec << "\n";
}

struct Row { std::uint32_t input, rcp, rsq, sqrt, asin, nrcp; };
constexpr Row kRows[] = {
    {0x00000000u, 0x7F800000u, 0x7F800000u, 0x00000000u, 0x00000000u, 0xFF800000u},
    {0x80000000u, 0xFF800000u, 0xFF800000u, 0x00000000u, 0x80000000u, 0x7F800000u},
    {0x7F800000u, 0x00000000u, 0x00000000u, 0x7F800000u, 0x7F800001u, 0x80000000u},
    {0xFF800000u, 0x80000000u, 0xFF800001u, 0x7F800001u, 0xFF800001u, 0x00000000u},
    {0x7FC00000u, 0x7F800001u, 0x7F800001u, 0x7F800001u, 0x7F800001u, 0xFF800001u},
    {0xFFC00000u, 0xFF800001u, 0xFF800001u, 0x7F800001u, 0xFF800001u, 0x7F800001u},
    {0x7F800001u, 0x7F800001u, 0x7F800001u, 0x7F800001u, 0x7F800001u, 0xFF800001u},
    {0xFF800001u, 0xFF800001u, 0xFF800001u, 0x7F800001u, 0xFF800001u, 0x7F800001u},
    {0x7FFFFFFFu, 0x7F800001u, 0x7F800001u, 0x7F800001u, 0x7F800001u, 0xFF800001u},
    {0x7FC12345u, 0x7F800001u, 0x7F800001u, 0x7F800001u, 0x7F800001u, 0xFF800001u},
    {0x00000001u, 0x7F800000u, 0x7F800000u, 0x00000000u, 0x00000000u, 0xFF800000u},
    {0x80000001u, 0xFF800000u, 0xFF800000u, 0x00000000u, 0x80000000u, 0x7F800000u},
    {0x007FFFFFu, 0x7F800000u, 0x7F800000u, 0x00000000u, 0x00000000u, 0xFF800000u},
    {0x807FFFFFu, 0xFF800000u, 0xFF800000u, 0x00000000u, 0x80000000u, 0x7F800000u},
    {0x00400000u, 0x7F800000u, 0x7F800000u, 0x00000000u, 0x00000000u, 0xFF800000u},
    {0x00800000u, 0x7E800000u, 0x5F000000u, 0x20000000u, 0x00000000u, 0xFE800000u},
    {0x7F7FFFFFu, 0x00000000u, 0x1F800000u, 0x5F7FFFFCu, 0x7F800001u, 0x80000000u},
    {0xFF7FFFFFu, 0x80000000u, 0xFF800001u, 0x7F800001u, 0xFF800001u, 0x00000000u},
    {0x3F800000u, 0x3F800000u, 0x3F800000u, 0x3F800000u, 0x3F800000u, 0xBF800000u},
    {0xBF800000u, 0xBF800000u, 0xFF800001u, 0x7F800001u, 0xBF800000u, 0x3F800000u},
    {0x40000000u, 0x3F000000u, 0x3F3504F0u, 0x3FB504F0u, 0x7F800001u, 0xBF000000u},
    {0x3F000000u, 0x40000000u, 0x3FB504F0u, 0x3F3504F0u, 0x3EAAAAA8u, 0xC0000000u},
    {0x40490FDBu, 0x3EA2F980u, 0x3F106EB8u, 0x3FE2DFC0u, 0x7F800001u, 0xBEA2F980u},
    {0x3FC90FDBu, 0x3F22F980u, 0x3F4C4228u, 0x3FA06C98u, 0x7F800001u, 0xBF22F980u},
    {0x3EAAAAABu, 0x403FFFFCu, 0x3FDDB3D8u, 0x3F13CD38u, 0x3E5D8A08u, 0xC03FFFFCu},
    {0x00DA5A5Au, 0x7E1611A4u, 0x5EC40114u, 0x20272E18u, 0x00000000u, 0xFE1611A4u},
    {0x1FC00000u, 0x5F2AAAA8u, 0x4F5105ECu, 0x2F9CC470u, 0x00000000u, 0xDF2AAAA8u},
    {0x30DA5A5Au, 0x4E1611A4u, 0x46C40114u, 0x38272E18u, 0x00000000u, 0xCE1611A4u},
    {0x37C00000u, 0x472AAAA8u, 0x435105ECu, 0x3B9CC470u, 0x37747400u, 0xC72AAAA8u},
    {0x3BDA5A5Au, 0x431611A4u, 0x41440114u, 0x3DA72E18u, 0x3B8B0222u, 0xC31611A4u},
    {0x3E400000u, 0x40AAAAA8u, 0x4013CD38u, 0x3EDDB3D4u, 0x3DF5EAE0u, 0xC0AAAAA8u},
    {0x3EDA5A5Au, 0x401611A4u, 0x3FC40114u, 0x3F272E18u, 0x3E8F9BE8u, 0xC01611A4u},
    {0x3FC00000u, 0x3F2AAAA8u, 0x3F5105ECu, 0x3F9CC470u, 0x7F800001u, 0xBF2AAAA8u},
    {0x405A5A5Au, 0x3E9611A4u, 0x3F0A988Cu, 0x3FEC6DA4u, 0x7F800001u, 0xBE9611A4u},
    {0x41400000u, 0x3DAAAAA8u, 0x3E93CD38u, 0x405DB3D4u, 0x7F800001u, 0xBDAAAAA8u},
    {0x41DA5A5Au, 0x3D1611A4u, 0x3E440114u, 0x40A72E18u, 0x7F800001u, 0xBD1611A4u},
    {0x47C00000u, 0x372AAAA8u, 0x3B5105ECu, 0x439CC470u, 0x7F800001u, 0xB72AAAA8u},
    {0x4BDA5A5Au, 0x331611A4u, 0x39440114u, 0x45A72E18u, 0x7F800001u, 0xB31611A4u},
    {0x5FC00000u, 0x1F2AAAA8u, 0x2F5105ECu, 0x4F9CC470u, 0x7F800001u, 0x9F2AAAA8u},
    {0x71DA5A5Au, 0x0D1611A4u, 0x26440114u, 0x58A72E18u, 0x7F800001u, 0x8D1611A4u},
    {0x80C00000u, 0xFE2AAAA8u, 0xFF800001u, 0x7F800001u, 0x80000000u, 0x7E2AAAA8u},
    {0x8DDA5A5Au, 0xF11611A4u, 0xFF800001u, 0x7F800001u, 0x80000000u, 0x711611A4u},
    {0xB0C00000u, 0xCE2AAAA8u, 0xFF800001u, 0x7F800001u, 0x80000000u, 0x4E2AAAA8u},
    {0xB3DA5A5Au, 0xCB1611A4u, 0xFF800001u, 0x7F800001u, 0x80000000u, 0x4B1611A4u},
    {0xBBC00000u, 0xC32AAAA8u, 0xFF800001u, 0x7F800001u, 0xBB7476E8u, 0x432AAAA8u},
    {0xBDDA5A5Au, 0xC11611A4u, 0xFF800001u, 0x7F800001u, 0xBD8B45BCu, 0x411611A4u},
    {0xBEC00000u, 0xC02AAAA8u, 0xFF800001u, 0x7F800001u, 0xBE7A9674u, 0x402AAAA8u},
    {0xBF5A5A5Au, 0xBF9611A4u, 0xFF800001u, 0x7F800001u, 0xBF267E70u, 0x3F9611A4u},
    {0xC0400000u, 0xBEAAAAA8u, 0xFF800001u, 0x7F800001u, 0xFF800001u, 0x3EAAAAA8u},
    {0xC0DA5A5Au, 0xBE1611A4u, 0xFF800001u, 0x7F800001u, 0xFF800001u, 0x3E1611A4u},
    {0xC1C00000u, 0xBD2AAAA8u, 0xFF800001u, 0x7F800001u, 0xFF800001u, 0x3D2AAAA8u},
    {0xC3DA5A5Au, 0xBB1611A4u, 0xFF800001u, 0x7F800001u, 0xFF800001u, 0x3B1611A4u},
    {0xCBC00000u, 0xB32AAAA8u, 0xFF800001u, 0x7F800001u, 0xFF800001u, 0x332AAAA8u},
    {0xCEDA5A5Au, 0xB01611A4u, 0xFF800001u, 0x7F800001u, 0xFF800001u, 0x301611A4u},
    {0xF1C00000u, 0x8D2AAAA8u, 0xFF800001u, 0x7F800001u, 0xFF800001u, 0x0D2AAAA8u},
    {0xFF5A5A5Au, 0x80000000u, 0xFF800001u, 0x7F800001u, 0xFF800001u, 0x00000000u},
    {0xBD3075FFu, 0xC1B9B20Cu, 0xFF800001u, 0x7F800001u, 0xBCE0BEF8u, 0x41B9B20Cu},
    {0xBAFC553Au, 0xC401DC34u, 0xFF800001u, 0x7F800001u, 0xBAA0A380u, 0x4401DC34u},
    {0xBCDD2D19u, 0xC2142744u, 0xFF800001u, 0x7F800001u, 0xBC8CD26Cu, 0x42142744u},
    {0x441707CCu, 0x3AD8F67Cu, 0x3D26A5A4u, 0x41C4A190u, 0x7F800001u, 0xBAD8F67Cu},
    {0xBB4217C3u, 0xC3A8D390u, 0xFF800001u, 0x7F800001u, 0xBAF71ED0u, 0x43A8D390u},
    {0x413782AEu, 0x3DB28FE0u, 0x3E972E88u, 0x4058BEE0u, 0x7F800001u, 0xBDB28FE0u},
    {0x3B03907Du, 0x43F91074u, 0x41B28CE4u, 0x3D3785BCu, 0x3AA78320u, 0xC3F91074u},
};
} // namespace

int main(int argc, char **argv) {
    // vector.expected: -0.1 gives -10.
    check("rcp", 0xBDCCCCCDu, 0xC1200000u);
    if (std::bit_cast<std::uint32_t>(psprecomp::vfpu_rcp(0.1f)) != 0x41200000u) { std::cerr << "vrcp(0.1) is not 10\n"; ++failures; }
    for (const Row &row : kRows) {
        check("rcp", row.input, row.rcp);
        check("rsq", row.input, row.rsq);
        check("sqrt", row.input, row.sqrt);
        check("asin", row.input, row.asin);
        check("nrcp", row.input, row.nrcp);
    }
    if (argc > 1) {
        equal.clear();
        std::ifstream transcript(argv[1]);
        int lines = 0;
        for (std::string line; std::getline(transcript, line);) {
            if (line.size() < 10 || line[8] != ':') continue;
            ++lines;
            const auto input = static_cast<std::uint32_t>(std::strtoul(line.c_str(), nullptr, 16));
            std::istringstream fields(line.substr(9));
            for (std::string name, hex; fields >> name >> hex;)
                if (name == "rcp" || name == "nrcp" || name == "rsq" || name == "sqrt" || name == "asin")
                    check(name, input, static_cast<std::uint32_t>(std::strtoul(hex.c_str(), nullptr, 16)));
        }
        std::cout << "transcript lines: " << lines << "\n";
        for (const auto &[name, least] : std::map<std::string, int>{{"rcp", 361}, {"nrcp", 361}, {"rsq", 335}, {"sqrt", 366}, {"asin", 280}})
            if (equal[name] < least) { std::cerr << name << ": fewer equal rows than " << least << "\n"; ++failures; }
    }
    for (const auto &[name, count] : equal) std::cout << name << " equal: " << count << "\n";
    std::cout << "failures: " << failures << "\n";
    return failures ? 1 : 0;
}
