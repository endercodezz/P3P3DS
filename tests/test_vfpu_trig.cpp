// VFPU sine and cosine (PSPRecomp vfpu_trig.hpp, #257) against the bits of a PSP:
// vsin, vcos, vnsin and vrot. The rows are the "specials" and "random" parts of
// pspautotests cpu/vfpu/exact.expected; with the transcript as the argument
// every line of it is compared too.
#include "psprecomp/allegrex_context.hpp"

#include <bit>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

namespace {
int failures = 0;
int compared = 0;

void check(const char *what, std::uint32_t input, float got, std::uint32_t want) {
    ++compared;
    const std::uint32_t bits = std::bit_cast<std::uint32_t>(got);
    if (bits == want) return;
    ++failures;
    std::cerr << std::hex << what << "(" << input << ") = " << bits << ", PSP " << want << std::dec << "\n";
}

struct Row { std::uint32_t input, sine, cosine; };
constexpr Row kRows[] = {
    {0x00000000u, 0x00000000u, 0x3F800000u}, {0x80000000u, 0x80000000u, 0x3F800000u},
    {0x7F800000u, 0x7F800001u, 0x7F800001u}, {0xFF800000u, 0xFF800001u, 0x7F800001u},
    {0x7FC00000u, 0x7F800001u, 0x7F800001u}, {0xFFC00000u, 0xFF800001u, 0x7F800001u},
    {0x7F800001u, 0x7F800001u, 0x7F800001u}, {0xFF800001u, 0xFF800001u, 0x7F800001u},
    {0x7FFFFFFFu, 0x7F800001u, 0x7F800001u}, {0x7FC12345u, 0x7F800001u, 0x7F800001u},
    {0x00000001u, 0x00000000u, 0x3F800000u}, {0x80000001u, 0x80000000u, 0x3F800000u},
    {0x007FFFFFu, 0x00000000u, 0x3F800000u}, {0x807FFFFFu, 0x80000000u, 0x3F800000u},
    {0x00400000u, 0x00000000u, 0x3F800000u}, {0x00800000u, 0x00000000u, 0x3F800000u},
    {0x7F7FFFFFu, 0x00000000u, 0x3F800000u}, {0xFF7FFFFFu, 0x80000000u, 0x3F800000u},
    {0x3F800000u, 0x3F800000u, 0x80000000u}, {0xBF800000u, 0xBF800000u, 0x80000000u},
    {0x40000000u, 0x80000000u, 0xBF800000u}, {0x3F000000u, 0x3F3504F0u, 0x3F3504F0u},
    {0x40490FDBu, 0xBF79B1B4u, 0x3E61E0D0u}, {0x3FC90FDBu, 0x3F1FCFE0u, 0xBF47FD80u},
    {0x3EAAAAABu, 0x3EFFFFF8u, 0x3F5DB3D4u}, {0x3E2AAAABu, 0x3E8483E8u, 0x3F7746E8u},
    {0x4B800000u, 0x00000000u, 0x3F800000u}, {0x4B800001u, 0x80000000u, 0xBF800000u},
    {0x3E432777u, 0x3E96FE98u, 0x3F749D40u}, {0xBEB05E6Au, 0xBF03DBD0u, 0x3F5B6DF0u},
    {0x39DBFAC1u, 0x3A2CBD80u, 0x3F7FFFF8u}, {0x39DC952Cu, 0x3A2D3B00u, 0x3F7FFFFCu},
    {0xC15E0E9Bu, 0xBE4224DCu, 0xBF7B5B58u}, {0xBB2A733Eu, 0xBB85DE10u, 0x3F7FFF70u},
    {0xC28F8185u, 0x3EC1BA00u, 0x3F6CF79Cu}, {0xBED08520u, 0xBF18D3ACu, 0x3F4D60A4u},
    {0xBD3075FFu, 0xBD8A7C64u, 0x3F7F69FCu}, {0xBE4F8B52u, 0xBEA043DCu, 0x3F7322A0u},
    {0x40FDB289u, 0xBDE6FD60u, 0x3F7E5DD0u}, {0x3CD49A54u, 0x3D26EE74u, 0x3F7FC98Cu},
    {0x3E6C41A3u, 0x3EB5851Cu, 0x3F6F5F0Cu}, {0x3B803AA6u, 0x3BC96AA0u, 0x3F7FFEC0u},
    {0xBC8611CDu, 0xBCD29290u, 0x3F7FEA58u}, {0x445A88C8u, 0xBE5AFE04u, 0xBF7A13C8u},
    {0x3A0F9587u, 0x3A618240u, 0x3F7FFFF8u}, {0xBAFC553Au, 0xBB462DB0u, 0x3F7FFFB0u},
    {0xBCDE6351u, 0xBD2E9C24u, 0x3F7FC46Cu}, {0x4335447Cu, 0x3F69BA74u, 0xBED0DFB0u},
    {0x3C08D5ABu, 0x3C56EEA8u, 0x3F7FFA58u}, {0x3FB6EF0Eu, 0x3F47FFA4u, 0xBF1FCD34u},
    {0x3BD6AB15u, 0x3C2898B8u, 0x3F7FFC88u}, {0xBD0D0170u, 0xBD5D6200u, 0x3F7FA034u},
    {0xBE1AA60Fu, 0xBE70A638u, 0x3F78D488u}, {0x3EEA5C22u, 0x3F289C7Cu, 0x3F40A138u},
    {0xBCDD2D19u, 0xBD2DA8B4u, 0x3F7FC510u}, {0xBD9333A4u, 0xBDE6BBA0u, 0x3F7E5EBCu},
    {0x3EFFEAB3u, 0x3F34F918u, 0x3F3510C8u}, {0xC2EC3076u, 0x3E17AF2Cu, 0xBF7D2D00u},
    {0xBFC26D5Du, 0xBF2F8C44u, 0xBF3A5480u}, {0xC0768F18u, 0x3E6B2958u, 0x3F792870u},
    {0xBB4FC797u, 0xBBA32F30u, 0x3F7FFF2Cu}, {0x40C1400Au, 0xBD7B3348u, 0xBF7F84A0u},
    {0x3ABD2FE1u, 0x3B149370u, 0x3F7FFFD4u}, {0x441707CCu, 0x3E42C354u, 0x3F7B53ACu},
    {0xBBA1A0BBu, 0xBBFDE088u, 0x3F7FFE08u}, {0xBBF19EDEu, 0xBC3DC2E4u, 0x3F7FFB98u},
    {0xC12E78A5u, 0x3F7D1F48u, 0xBE191BD0u}, {0x3AF9D1C0u, 0x3B4433F0u, 0x3F7FFFB4u},
    {0x44F11A1Fu, 0x3F756A00u, 0x3E91B5F4u}, {0x441CA0F2u, 0xBF392B8Cu, 0xBF30C564u},
    {0xB9A58BA9u, 0xBA01FC00u, 0x3F7FFFFCu}, {0xC5FD60F4u, 0xBE3E853Cu, 0x3F7B87B0u},
    {0xBB4217C3u, 0xBB986F38u, 0x3F7FFF48u}, {0x42CCDA46u, 0xBF1EE730u, 0xBF48B698u},
    {0x4323ECEDu, 0xBDEF2598u, 0x3F7E3FA8u}, {0x41CD6968u, 0x3EF924B4u, 0xBF5FA594u},
    {0x4384BDA7u, 0x3F3A289Cu, 0xBF2FBAD0u}, {0x430C1EDAu, 0x3E40B0BCu, 0x3F7B6D3Cu},
    {0x3AA16071u, 0x3AFD7D20u, 0x3F7FFFE0u}, {0x4296DF1Cu, 0xBF46556Cu, 0x3F21DD04u},
    {0xC3B96FCBu, 0x3F7AF40Cu, 0xBE4A52D0u}, {0x413782AEu, 0xBF3D81B4u, 0x3F2C1D28u},
    {0x44CFEA35u, 0xBF6088A8u, 0x3EF5EE70u}, {0xBC7BF610u, 0xBCC5DED0u, 0x3F7FECE0u},
    {0xC2D4D22Fu, 0x3F19DF80u, 0xBF4C9848u}, {0x449359C2u, 0xBF741370u, 0xBE9A7098u},
    {0xC11FCE39u, 0xBC9C5EDCu, 0xBF7FF40Cu}, {0xC1482244u, 0xBF3761E0u, 0x3F32A000u},
    {0xBEE3C8D3u, 0xBF24B0F4u, 0x3F43FDE4u}, {0x419F3816u, 0xBE1C65C8u, 0x3F7CFF18u},
    {0x3B03907Du, 0x3B4EA880u, 0x3F7FFFACu}, {0x3D6417B8u, 0x3DB2EA34u, 0x3F7F056Cu},
};

// vrot.p C000 with the angle in S100: cosine in lane 0, sine in lane 1 (imm 4), and
// with the negated sine (imm 20). From cpu/vfpu/vrot.expected.
void check_vrot(float angle, std::uint32_t immediate, std::uint32_t cosine, std::uint32_t sine) {
    psprecomp::AllegrexContext ctx{};
    ctx.eat_vfpu_prefixes();
    ctx.set_vfpu_scalar_bits(4u, std::bit_cast<std::uint32_t>(angle));
    ctx.execute_vfpu_vrot(0u, 4u, 2u, immediate);
    float lanes[4]{};
    ctx.read_vfpu_vector(lanes, 0u, 2u);
    check("vrot cos", std::bit_cast<std::uint32_t>(angle), lanes[0], cosine);
    check("vrot sin", std::bit_cast<std::uint32_t>(angle), lanes[1], sine);
}
} // namespace

int main(int argc, char **argv) {
    for (const Row &row : kRows) {
        const float x = std::bit_cast<float>(row.input);
        check("vsin", row.input, psprecomp::vfpu_sin(x), row.sine);
        check("vcos", row.input, psprecomp::vfpu_cos(x), row.cosine);
        check("vnsin", row.input, psprecomp::vfpu_nsin(x), row.sine ^ 0x80000000u);
    }
    check_vrot(0.3f, 4u, 0x3F641900u, 0x3EE8716Cu);
    check_vrot(0.3f, 20u, 0x3F641900u, 0xBEE8716Cu);
    check_vrot(-1.7f, 4u, 0xBF641900u, 0xBEE8716Cu);

    if (argc > 1) {
        std::ifstream transcript(argv[1]);
        int lines = 0;
        for (std::string line; std::getline(transcript, line);) {
            if (line.size() < 10 || line[8] != ':') continue;
            ++lines;
            const auto input = static_cast<std::uint32_t>(std::strtoul(line.c_str(), nullptr, 16));
            const float x = std::bit_cast<float>(input);
            std::istringstream fields(line.substr(9));
            for (std::string name, hex; fields >> name >> hex;) {
                const auto want = static_cast<std::uint32_t>(std::strtoul(hex.c_str(), nullptr, 16));
                if (name == "sin") check("vsin", input, psprecomp::vfpu_sin(x), want);
                else if (name == "cos") check("vcos", input, psprecomp::vfpu_cos(x), want);
                else if (name == "nsin") check("vnsin", input, psprecomp::vfpu_nsin(x), want);
            }
        }
        if (lines == 0) { std::cerr << argv[1] << ": no transcript lines\n"; ++failures; }
        std::cout << "transcript lines: " << lines << "\n";
    }
    std::cout << "compared: " << compared << " failures: " << failures << "\n";
    return failures ? 1 : 0;
}
